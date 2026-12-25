// SPDX-License-Identifier: GPL-2.0-only
/* Device binding only. The unlocked boot path provides no measured-boot policy. */
#include <crypto/sha2.h>
#include <linux/blk-crypto-profile.h>
#include <linux/blkdev.h>
#include <linux/capability.h>
#include <linux/cred.h>
#include <linux/file.h>
#include <linux/fs.h>
#include <linux/init.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include "uke-luks.h"

static_assert(sizeof(struct uke_luks) == 172);
/* Match the boot selector visible to the initrd. Multiple roots, including
 * duplicate or unsupported values, must never widen the accepted set. */
static bool selected_root(const char *args, const char *name)
{
	bool found = false;

	if (strcmp(name, "userdata") && strcmp(name, "linux"))
		return false;
	while (*args) {
		size_t len;

		args += strspn(args, " \t\n");
		len = strcspn(args, " \t\n");
		if (!strncmp(args, "root=", 5)) {
			static const char prefix[] = "root=PARTLABEL=";

			if (found || len != sizeof(prefix) - 1 + strlen(name) ||
			    strncmp(args, prefix, sizeof(prefix) - 1) ||
			    strncmp(args + sizeof(prefix) - 1, name, strlen(name)))
				return false;
			found = true;
		}
		args += len;
	}
	return found;
}


struct luks_work {
	struct uke_luks req;
	u8 generated[BLK_CRYPTO_MAX_HW_WRAPPED_KEY_SIZE];
	u8 ephemeral[BLK_CRYPTO_MAX_HW_WRAPPED_KEY_SIZE];
	u8 secret[BLK_CRYPTO_SW_SECRET_SIZE];
	u8 prk[SHA256_DIGEST_SIZE];
};

static int derive_slot(struct luks_work *w, struct block_device *bdev, bool create)
{
	struct blk_crypto_profile *profile = bdev_get_queue(bdev)->crypto_profile;
	struct uke_luks *r = &w->req;
	/* RFC 5869 expand for exactly one SHA-256 block, including counter 1. */
	static const u8 info[] = "uke/hwkm/luks2/slot/v1\x01";
	int ret;

	if (!profile || bdev_logical_block_size(bdev) != 4096)
		return -EOPNOTSUPP;
	if (create) {
		if (memchr_inv(r->wrapped, 0, sizeof(r->wrapped)))
			return -EINVAL;
		ret = blk_crypto_generate_key(profile, w->generated);
		if (ret != sizeof(r->wrapped))
			return ret < 0 ? ret : -EOPNOTSUPP;
		memcpy(r->wrapped, w->generated, sizeof(r->wrapped));
	}
	if (!memchr_inv(r->wrapped, 0, sizeof(r->wrapped)))
		return -EINVAL;
	ret = blk_crypto_prepare_key(profile, r->wrapped, sizeof(r->wrapped), w->ephemeral);
	if (ret != sizeof(r->wrapped))
		return ret < 0 ? ret : -EOPNOTSUPP;
	ret = blk_crypto_derive_sw_secret(bdev, w->ephemeral, ret, w->secret);
	if (ret)
		return ret;
	if (!memchr_inv(w->secret, 0, sizeof(w->secret)))
		return -EIO;
	hmac_sha256_usingrawkey(r->uuid, sizeof(r->uuid), w->secret,
				sizeof(w->secret), w->prk);
	hmac_sha256_usingrawkey(w->prk, sizeof(w->prk), info, sizeof(info) - 1,
				r->slot_key);
	return 0;
}

static int process_slot(struct luks_work *w, bool create)
{
	struct fd disk = fdget(w->req.disk_fd);
	struct block_device *bdev;
	int ret = -ENODEV;

	if (fd_empty(disk))
		return -EBADF;
	if (!(fd_file(disk)->f_mode & FMODE_READ) ||
	    !S_ISBLK(file_inode(fd_file(disk))->i_mode))
		goto out;
	bdev = file_bdev(fd_file(disk));
	/* Only the boot-selected partition on the fitted Uke UFS LUN. */
	if (!bdev || !bdev_is_partition(bdev) ||
	    strcmp(bdev->bd_disk->disk_name, "sda") ||
	    !bdev->bd_meta_info ||
	    !selected_root(saved_command_line, bdev->bd_meta_info->volname))
		goto out;
	ret = derive_slot(w, bdev, create);
out:
	fdput(disk);
	return ret;
}

static long uke_luks_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct uke_luks __user *user = (void __user *)arg;
	struct luks_work *w;
	int ret = -EFAULT;
	unsigned int i;

	if (!uid_eq(current_euid(), GLOBAL_ROOT_UID) || !capable(CAP_SYS_ADMIN) ||
	    !file_ns_capable(file, &init_user_ns, CAP_SYS_ADMIN))
		return -EPERM;
	if (cmd != UKE_LUKS_NEW && cmd != UKE_LUKS_OPEN)
		return -ENOTTY;
	w = kzalloc_obj(*w);
	if (!w)
		return -ENOMEM;
	if (copy_from_user(&w->req, user, offsetof(struct uke_luks, slot_key)))
		goto out;
	ret = -EINVAL;
	for (i = 0; i < sizeof(w->req.uuid); i++) {
		u8 c = w->req.uuid[i];

		if (i == 8 || i == 13 || i == 18 || i == 23) {
			if (c != '-')
				goto out;
		} else if (!(c >= '0' && c <= '9') && !(c >= 'a' && c <= 'f')) {
			goto out;
		}
	}
	ret = process_slot(w, cmd == UKE_LUKS_NEW);
	if (!ret && copy_to_user(user, &w->req, sizeof(w->req)))
		ret = -EFAULT;
out:
	kfree_sensitive(w);
	return ret;
}

static const struct file_operations uke_luks_ops = {
	.owner = THIS_MODULE,
	.unlocked_ioctl = uke_luks_ioctl,
};

static struct miscdevice uke_luks_dev = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = "uke-hwkm-luks",
	.fops = &uke_luks_ops,
	.mode = 0600,
};

static int __init uke_luks_init(void)
{
	if (!of_machine_is_compatible("xiaomi,uke") ||
	    !of_machine_is_compatible("qcom,sm7675"))
		return -ENODEV;
	return misc_register(&uke_luks_dev);
}
device_initcall(uke_luks_init);
