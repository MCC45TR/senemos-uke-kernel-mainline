// SPDX-License-Identifier: GPL-2.0-only
/* A fixed-size, device-bound record for Uke Control's local face service. */
#include <crypto/aes-gcm.h>
#include <crypto/sha2.h>
#include <linux/blk-crypto-profile.h>
#include <linux/blkdev.h>
#include <linux/capability.h>
#include <linux/cred.h>
#include <linux/file.h>
#include <linux/fs.h>
#include <linux/magic.h>
#include <linux/miscdevice.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/random.h>
#include <linux/slab.h>
#include <linux/uaccess.h>

struct face_header {
	u8 magic[8];
	__le32 uid;
	u8 wrapped[100]; /* Uke UFS HWKM v2 long-term wrapped key */
	u8 nonce[12];
};

struct face_record {
	struct face_header header;
	u8 data[1576];
	u8 tag[16];
};

struct face_request {
	__s32 directory;
	__u32 uid;
	struct face_record record;
};

static_assert(sizeof(struct face_request) == 1724);
#define FACE_SEAL	_IOWR(0xb9, 0x30, struct face_request)
#define FACE_OPEN	_IOWR(0xb9, 0x31, struct face_request)

struct face_work {
	struct face_request req;
	u8 wrapped[BLK_CRYPTO_MAX_HW_WRAPPED_KEY_SIZE];
	u8 ephemeral[BLK_CRYPTO_MAX_HW_WRAPPED_KEY_SIZE];
	u8 secret[BLK_CRYPTO_SW_SECRET_SIZE];
	u8 raw[SHA256_DIGEST_SIZE];
	struct aes_gcm_key key;
};

static int face_crypt(struct face_work *work, struct block_device *bdev,
		      bool seal)
{
	static const u8 label[] = "uke-face-vault-v1/aes-256-gcm";
	static const u8 magic[] = "UKESEAL1";
	struct blk_crypto_profile *profile = bdev_get_queue(bdev)->crypto_profile;
	struct face_record *record = &work->req.record;
	struct face_header *hdr = &record->header;
	int ret;

	if (seal) {
		ret = blk_crypto_generate_key(profile, work->wrapped);
		if (ret != sizeof(hdr->wrapped))
			return ret < 0 ? ret : -EOPNOTSUPP;
		if (!memchr_inv(work->wrapped, 0, sizeof(hdr->wrapped)))
			return -EIO;
		memcpy(hdr->wrapped, work->wrapped, sizeof(hdr->wrapped));
		memcpy(hdr->magic, magic, sizeof(hdr->magic));
		hdr->uid = cpu_to_le32(work->req.uid);
		ret = get_random_bytes_wait(hdr->nonce, sizeof(hdr->nonce));
		if (ret)
			return ret;
	} else if (memcmp(hdr->magic, magic, sizeof(hdr->magic)) ||
		   le32_to_cpu(hdr->uid) != work->req.uid) {
		return -EBADMSG;
	}

	/* Let UFS manage runtime PM and call the Qualcomm secure monitor.
	 * Never expose ephemeral keys or derived secrets through this ABI.
	 */
	ret = blk_crypto_prepare_key(profile, hdr->wrapped, sizeof(hdr->wrapped),
				     work->ephemeral);
	if (ret != sizeof(hdr->wrapped))
		return ret < 0 ? ret : -EOPNOTSUPP;
	ret = blk_crypto_derive_sw_secret(bdev, work->ephemeral, ret,
					  work->secret);
	if (ret)
		return ret;
	if (!memchr_inv(work->secret, 0, sizeof(work->secret)))
		return -EIO;

	hmac_sha256_usingrawkey(work->secret, sizeof(work->secret),
				label, sizeof(label) - 1, work->raw);
	ret = aes_gcm_preparekey(&work->key, work->raw, sizeof(work->raw),
				 sizeof(record->tag));
	if (ret)
		return ret;
	if (!seal)
		return aes_gcm_decrypt(record->data, record->data,
				       sizeof(record->data), record->tag,
				       (u8 *)hdr, sizeof(*hdr), hdr->nonce,
				       &work->key);

	aes_gcm_encrypt(record->data, record->data, sizeof(record->data),
			record->tag, (u8 *)hdr, sizeof(*hdr), hdr->nonce,
			&work->key);
	return 0;
}

static int face_process(struct face_work *work, bool seal)
{
	struct fd dir = fdget(work->req.directory);
	struct block_device *bdev;
	struct inode *inode;
	int ret = -ENODEV;

	if (fd_empty(dir))
		return -EBADF;
	inode = file_inode(fd_file(dir));
	/* Pin the filesystem for the duration of the operation. No raw I/O. */
	if (!S_ISDIR(inode->i_mode) || !uid_eq(inode->i_uid, GLOBAL_ROOT_UID) ||
	    (inode->i_mode & 0777) != 0700 || inode->i_sb->s_magic != EXT4_SUPER_MAGIC)
		goto out;
	bdev = inode->i_sb->s_bdev;
	if (!bdev || strcmp(bdev->bd_disk->disk_name, "sda"))
		goto out;
	ret = face_crypt(work, bdev, seal);
out:
	fdput(dir);
	return ret;
}

static long face_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	struct face_request __user *user = (void __user *)arg;
	struct face_work *work;
	int ret = -EFAULT;

	if (!uid_eq(current_euid(), GLOBAL_ROOT_UID) || !capable(CAP_SYS_ADMIN) ||
	    !file_ns_capable(file, &init_user_ns, CAP_SYS_ADMIN))
		return -EPERM;
	if (cmd != FACE_SEAL && cmd != FACE_OPEN)
		return -ENOTTY;
	work = kzalloc_obj(*work);
	if (!work)
		return -ENOMEM;
	if (copy_from_user(&work->req, user, sizeof(work->req)))
		goto out;
	ret = -EINVAL;
	if (work->req.uid < 1000 || work->req.uid == 65534 ||
	    work->req.uid == U32_MAX)
		goto out;
	ret = face_process(work, cmd == FACE_SEAL);
	if (!ret && copy_to_user(&user->record, &work->req.record,
				 sizeof(work->req.record)))
		ret = -EFAULT;
out:
	kfree_sensitive(work);
	return ret;
}

static const struct file_operations face_ops = {
	.owner = THIS_MODULE,
	.unlocked_ioctl = face_ioctl,
};

static struct miscdevice face_vault = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = "uke-face-vault",
	.fops = &face_ops,
	.mode = 0600,
};

static int __init face_vault_init(void)
{
	if (!of_machine_is_compatible("xiaomi,uke") ||
	    !of_machine_is_compatible("qcom,sm7675"))
		return -ENODEV;
	return misc_register(&face_vault);
}
device_initcall(face_vault_init);
