// SPDX-License-Identifier: GPL-2.0-only
/* Only for PID 1 in the PC's isolated ARM64 storage guest. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/fscrypt.h>
#include <linux/fs.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/random.h>
#include <sys/reboot.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/utsname.h>
#include <unistd.h>

#include "../oss/pc-guest.h"

static _Noreturn void finish(void)
{
	sync();
	reboot(RB_POWER_OFF);
	for (;;)
		pause();
}

_Noreturn void guest_fail(const char *file, int line, const char *expr, int saved)
{
	dprintf(2, "UKE_FAIL %s line=%d %s errno=%d\n", file, line, expr, saved);
	finish();
}

static void check_sysfs(const char *file, const char *expected)
{
	char buf[64] = {};
	int fd = open(file, O_RDONLY);

	VERIFY(fd >= 0);
	VERIFY(read(fd, buf, sizeof(buf) - 1) > 0);
	VERIFY(close(fd) == 0);
	buf[strcspn(buf, "\n")] = 0;
	VERIFY(strcmp(expected, buf) == 0);
}

static struct fscrypt_key_specifier add_key(int fd, const uint8_t *key)
{
	struct fscrypt_add_key_arg *a = calloc(1, sizeof(*a) + 64);
	struct fscrypt_key_specifier spec;

	VERIFY(a);
	a->key_spec.type = FSCRYPT_KEY_SPEC_TYPE_IDENTIFIER;
	a->raw_size = 64;
	memcpy(a->raw, key, 64);
	VERIFY(ioctl(fd, FS_IOC_ADD_ENCRYPTION_KEY, a) == 0);
	spec = a->key_spec;
	explicit_bzero(a, sizeof(*a) + 64);
	free(a);
	return spec;
}

static unsigned int status(int fd, struct fscrypt_key_specifier spec)
{
	struct fscrypt_get_key_status_arg s = { .key_spec = spec };

	VERIFY(ioctl(fd, FS_IOC_GET_ENCRYPTION_KEY_STATUS, &s) == 0);
	return s.status;
}

static void remove_key(int fd, struct fscrypt_key_specifier spec,
		       unsigned int expected)
{
	struct fscrypt_remove_key_arg rm = { .key_spec = spec };

	VERIFY(ioctl(fd, FS_IOC_REMOVE_ENCRYPTION_KEY, &rm) == 0);
	VERIFY(rm.removal_status_flags == expected);
}

static void test_files(const char *options)
{
	static const char name[] = "/mnt/data/uke-private-name-7152c314";
	struct fscrypt_policy_v2 policy = {
		.version = FSCRYPT_POLICY_V2,
		.contents_encryption_mode = FSCRYPT_MODE_AES_256_XTS,
		.filenames_encryption_mode = FSCRYPT_MODE_AES_256_CTS,
		.flags = FSCRYPT_POLICY_FLAGS_PAD_16,
	};
	struct fscrypt_get_policy_ex_arg active = { .policy_size = sizeof(active.policy) };
	struct fscrypt_key_specifier spec, other;
	uint8_t key[64], wrong[64], block[4096], actual[4096];
	int root, dir, fd;

	VERIFY(getrandom(key, sizeof(key), 0) == sizeof(key));
	VERIFY(getrandom(wrong, sizeof(wrong), 0) == sizeof(wrong));
	VERIFY(getrandom(block, sizeof(block), 0) == sizeof(block));
	memcpy(block, "uke-private-data-96c1e3ce", sizeof("uke-private-data-96c1e3ce"));
	VERIFY(mount("/dev/vda2", "/mnt", "ext4", MS_NODEV | MS_NOSUID | MS_NOEXEC, options) == 0);
	root = open("/mnt", O_RDONLY|O_DIRECTORY);
	VERIFY(root >= 0);
	spec = add_key(root, key);
	VERIFY(status(root, spec) == FSCRYPT_KEY_STATUS_PRESENT);
	memcpy(policy.master_key_identifier, spec.u.identifier, FSCRYPT_KEY_IDENTIFIER_SIZE);
	VERIFY(mkdir("/mnt/data", 0700) == 0);
	dir = open("/mnt/data", O_RDONLY|O_DIRECTORY);
	VERIFY(dir >= 0);
	VERIFY(ioctl(dir, FS_IOC_SET_ENCRYPTION_POLICY, &policy) == 0);
	VERIFY(ioctl(dir, FS_IOC_GET_ENCRYPTION_POLICY_EX, &active) == 0);
	VERIFY(active.policy_size == sizeof(policy));
	VERIFY(!memcmp(&policy, &active.policy.v2, sizeof(policy)));
	VERIFY(close(dir) == 0);
	fd = open(name, O_RDWR|O_CREAT|O_EXCL, 0600);
	VERIFY(fd >= 0);
	VERIFY(write(fd, block, sizeof(block)) == sizeof(block));
	VERIFY(fsync(fd) == 0);
	remove_key(root, spec, FSCRYPT_KEY_REMOVAL_STATUS_FLAG_FILES_BUSY);
	VERIFY(status(root, spec) == FSCRYPT_KEY_STATUS_INCOMPLETELY_REMOVED);
	VERIFY(close(fd) == 0);
	VERIFY(close(root) == 0);
	VERIFY(umount("/mnt") == 0);
	VERIFY(mount("/dev/vda2", "/mnt", "ext4", MS_NODEV | MS_NOSUID | MS_NOEXEC, options) == 0);
	root = open("/mnt", O_RDONLY|O_DIRECTORY);
	VERIFY(root >= 0 && status(root, spec) == FSCRYPT_KEY_STATUS_ABSENT);
	VERIFY(open(name, O_RDONLY) == -1 && errno == ENOENT);
	other = add_key(root, wrong);
	VERIFY(status(root, spec) == FSCRYPT_KEY_STATUS_ABSENT);
	VERIFY(open(name, O_RDONLY) == -1 && errno == ENOENT);
	remove_key(root, other, 0);
	other = add_key(root, key);
	VERIFY(!memcmp(&spec, &other, sizeof(spec)));
	fd = open(name, O_RDONLY);
	VERIFY(fd >= 0);
	VERIFY(read(fd, actual, sizeof(actual)) == sizeof(actual));
	VERIFY(!memcmp(block, actual, sizeof(block)));
	VERIFY(close(fd) == 0);
	remove_key(root, spec, 0);
	VERIFY(status(root, spec) == FSCRYPT_KEY_STATUS_ABSENT);
	VERIFY(close(root) == 0);
	VERIFY(umount("/mnt") == 0);
	explicit_bzero(key, sizeof(key));
	explicit_bzero(wrong, sizeof(wrong));
	dprintf(1, "UKE_FBE_OK v2 AES-XTS CTS busy remount absent wrong recovered removed\n");
}


/* Stable libcryptsetup.so.12 and libdevmapper.so.1.02 userspace entry points. */
struct crypt_device;
extern int crypt_init(struct crypt_device **, const char *);
extern int crypt_load(struct crypt_device *, const char *, void *);
extern int crypt_activate_by_passphrase(struct crypt_device *, const char *, int,
					const char *, size_t, uint32_t);
extern int crypt_deactivate(struct crypt_device *, const char *);
extern void crypt_free(struct crypt_device *);
extern void dm_udev_set_sync_support(int);

void load_module(const char *name)
{
	int fd = open(name, O_RDONLY|O_CLOEXEC);

	VERIFY(fd >= 0);
	VERIFY(syscall(SYS_finit_module, fd, "", 0) == 0 || errno == EEXIST);
	VERIFY(close(fd) == 0);
}

static int activate(struct crypt_device *cd, const char *file)
{
	char secret[32];
	int rc, fd = open(file, O_RDONLY|O_NOFOLLOW);

	VERIFY(fd >= 0);
	VERIFY(read(fd, secret, sizeof(secret)) == sizeof(secret));
	VERIFY(close(fd) == 0);
	rc = crypt_activate_by_passphrase(cd, "uke-guest", -1, secret, sizeof(secret), 0);
	explicit_bzero(secret, sizeof(secret));
	return rc;
}

static void seed_ext4(void)
{
	static uint8_t buffer[65536];
	int in = open("/blank.ext4", O_RDONLY|O_NOFOLLOW);
	int out = open("/dev/dm-0", O_WRONLY);

	VERIFY(in >= 0 && out >= 0);
	for (int n = 0; n < 256; n++) {
		VERIFY(read(in, buffer, sizeof(buffer)) == sizeof(buffer));
		VERIFY(write(out, buffer, sizeof(buffer)) == sizeof(buffer));
	}
	VERIFY(read(in, buffer, 1) == 0);
	VERIFY(fsync(out) == 0);
	VERIFY(close(out) == 0);
	VERIFY(close(in) == 0);
}

static void test_volume(void)
{
	static const char name[] = "/mnt/uke-volume-name-739aa4f4";
	const unsigned long flags = MS_NODEV | MS_NOSUID | MS_NOEXEC;
	struct crypt_device *cd = NULL;
	uint8_t block[4096], actual[4096];
	int fd, rc;

	check_sysfs("/sys/class/block/vda3/partition", "3");
	load_module("/modules/libmd5.ko");
	load_module("/modules/dm-mod.ko");
	load_module("/modules/dm-crypt.ko");
	dprintf(1, "UKE_DM_MODULES_OK\n");
	/* PID 1 runs alone here, with devtmpfs and no guest udev daemon. */
	dm_udev_set_sync_support(0);
	VERIFY(access("/dev/dm-0", F_OK) == -1 && errno == ENOENT);
	VERIFY(crypt_init(&cd, "/dev/vda3") == 0);
	VERIFY(crypt_load(cd, "LUKS2", NULL) == 0);
	rc = activate(cd, "/invalid");
	dprintf(1, "UKE_DM_INVALID %d\n", rc);
	VERIFY(rc == -EPERM);
	VERIFY(access("/dev/dm-0", F_OK) == -1 && errno == ENOENT);
	rc = activate(cd, "/primary");
	dprintf(1, "UKE_DM_PRIMARY %d\n", rc);
	VERIFY(rc == 0);
	check_sysfs("/sys/block/dm-0/dm/name", "uke-guest");
	VERIFY(getrandom(block, sizeof(block), 0) == sizeof(block));
	memcpy(block, "uke-volume-data-d8f6ebde", sizeof("uke-volume-data-d8f6ebde"));
	seed_ext4();
	VERIFY(mount("/dev/dm-0", "/mnt", "ext4", flags, NULL) == 0);
	fd = open(name, O_WRONLY|O_CREAT|O_EXCL, 0600);
	VERIFY(fd >= 0);
	VERIFY(write(fd, block, sizeof(block)) == sizeof(block));
	VERIFY(fsync(fd) == 0);
	VERIFY(close(fd) == 0);
	VERIFY(umount("/mnt") == 0);
	VERIFY(crypt_deactivate(cd, "uke-guest") == 0);
	crypt_free(cd);
	cd = NULL;
	VERIFY(access("/dev/dm-0", F_OK) == -1 && errno == ENOENT);
	VERIFY(crypt_init(&cd, "/dev/vda3") == 0);
	VERIFY(crypt_load(cd, "LUKS2", NULL) == 0);
	rc = activate(cd, "/secondary");
	dprintf(1, "UKE_DM_RECOVERY %d\n", rc);
	VERIFY(rc == 1);
	check_sysfs("/sys/block/dm-0/dm/name", "uke-guest");
	VERIFY(mount("/dev/dm-0", "/mnt", "ext4", flags | MS_RDONLY, NULL) == 0);
	fd = open(name, O_RDONLY);
	VERIFY(fd >= 0);
	VERIFY(read(fd, actual, sizeof(actual)) == sizeof(actual));
	VERIFY(!memcmp(actual, block, sizeof(block)));
	VERIFY(close(fd) == 0);
	VERIFY(umount("/mnt") == 0);
	VERIFY(crypt_deactivate(cd, "uke-guest") == 0);
	crypt_free(cd);
	VERIFY(access("/dev/dm-0", F_OK) == -1 && errno == ENOENT);
	dprintf(1, "UKE_FDE_OK LUKS2 ext4 wrong primary close recovery read close\n");
}

int main(void)
{
	struct utsname info;
	int serial, results;

	if (getpid() != 1 || uname(&info) || strcmp(info.machine, "aarch64"))
		return 1;
	serial = open("/dev/ttyAMA0", O_WRONLY|O_NOCTTY);
	if (serial < 0 || dup2(serial, STDERR_FILENO) < 0)
		return 2;
	check_sysfs("/sys/block/vda/serial", "UKE-STORAGE-ROOT");
	check_sysfs("/sys/block/vda/size", "462848");
	check_sysfs("/sys/class/block/vda2/start", "196608");
	check_sysfs("/sys/class/block/vda3/start", "327680");
	check_sysfs("/sys/class/block/vda2/partition", "2");
	/* Only use the private result partition of the verified test disk.
	 * printk and userspace can interleave on the serial console.
	 */
	check_sysfs("/sys/class/block/vda4/partition", "4");
	check_sysfs("/sys/class/block/vda4/start", "458752");
	check_sysfs("/sys/class/block/vda4/size", "2048");
	results = open("/dev/vda4", O_WRONLY | O_EXCL | O_NOFOLLOW);
	VERIFY(results >= 0);
	VERIFY(dup2(results, STDOUT_FILENO) == STDOUT_FILENO);
	if (results != STDOUT_FILENO)
		VERIFY(close(results) == 0);
	dprintf(1, "UKE_STORAGE_GUEST %s\n", info.release);
	test_files("inlinecrypt");
	test_volume();
#if defined(TEST_PERIPHERALS) || defined(TEST_RTC)
	test_memory();
#endif
#ifdef TEST_PERIPHERALS
	test_peripherals();
#endif
	VERIFY(fsync(STDOUT_FILENO) == 0);
	finish();
}
