/* SPDX-License-Identifier: GPL-2.0-only */
/* Included only in the synthetic storage VM. No physical device path. */
#include <sys/wait.h>
extern const char *crypt_get_uuid(struct crypt_device *);
static int run_helper(const char *cmd, const char *uuid, const char *input, int wrong)
{
	int status;
	pid_t pid = fork();

	VERIFY(pid >= 0);
	if (!pid) {
		int fd = open(input, O_RDONLY);
		if (fd < 0 || dup2(fd, 0) < 0)
			_exit(125);
		if (wrong)
			setenv("FIXTURE_WRONG", "yes", 1);
		execl("/sbin/hwkm-test", "hwkm-test", cmd, "/dev/vda4", uuid, NULL);
		_exit(126);
	}
	VERIFY(waitpid(pid, &status, 0) == pid && WIFEXITED(status));
	return WEXITSTATUS(status);
}
static void check_hwkm_payload(void)
{
	unsigned char block[4096], ref[4096];
	int fd = open("/hwkm-reference", O_RDONLY);

	VERIFY(fd >= 0 && read(fd, ref, sizeof(ref)) == sizeof(ref) && !close(fd));
	VERIFY(!mount("/dev/dm-0", "/mnt", "ext4", MS_NODEV|MS_NOEXEC|MS_NOSUID|MS_RDONLY, NULL));
	fd = open("/mnt/hwkm-data", O_RDONLY);
	VERIFY(fd >= 0 && read(fd, block, sizeof(block)) == sizeof(block) && !close(fd));
	VERIFY(!memcmp(block, ref, sizeof(block)) && !umount("/mnt"));
}

extern int crypt_token_json_get(struct crypt_device *, int, const char **);
static void check_second_boot(void)
{
	struct crypt_device *cd = NULL;
	const char *json = NULL;

	check_sysfs("/sys/class/block/vda4/start", "458752");
	VERIFY(crypt_init(&cd, "/dev/vda4") == 0);
	VERIFY(crypt_load(cd, "LUKS2", NULL) == 0);
	if (crypt_token_json_get(cd, 0, &json) < 0) {
		crypt_free(cd);
		return;
	}
	load_module("/modules/libmd5.ko");
	load_module("/modules/dm-mod.ko");
	load_module("/modules/dm-crypt.ko");
	dm_udev_set_sync_support(0);
	VERIFY(run_helper("open", crypt_get_uuid(cd), "/dev/null", 0) == 0);
	check_hwkm_payload();
	VERIFY(!crypt_deactivate(cd, "uke-root"));
	crypt_free(cd);
	dprintf(1, "UKE_HWKM_SECOND_BOOT_OK auto-open ext4 read close\n");
	finish();
}
static void test_hwkm(void)
{
	struct crypt_device *cd = NULL;
	char uuid[37];
	int fd;
	unsigned char block[4096];

	check_sysfs("/sys/class/block/vda4/start", "458752");
	VERIFY(crypt_init(&cd, "/dev/vda4") == 0);
	VERIFY(crypt_load(cd, "LUKS2", NULL) == 0);
	memcpy(uuid, crypt_get_uuid(cd), sizeof(uuid));
	crypt_free(cd);
	VERIFY(run_helper("enroll", uuid, "/invalid", 0) == 1);
	VERIFY(run_helper("enroll", uuid, "/primary", 0) == 0);
	VERIFY(run_helper("enroll", uuid, "/primary", 0) == 1);
	VERIFY(run_helper("open", "00000000-0000-0000-0000-000000000000", "/dev/null", 0) == 1);
	VERIFY(run_helper("open", uuid, "/dev/null", 1) == 1);
	VERIFY(access("/dev/dm-0", F_OK) == -1 && errno == ENOENT);
	VERIFY(run_helper("open", uuid, "/dev/null", 0) == 0);
	check_sysfs("/sys/block/dm-0/dm/name", "uke-root");
	seed_ext4();
	VERIFY(!mount("/dev/dm-0", "/mnt", "ext4", MS_NODEV|MS_NOEXEC|MS_NOSUID, NULL));
	fd = open("/hwkm-reference", O_RDONLY);
	VERIFY(fd >= 0 && read(fd, block, sizeof(block)) == sizeof(block) && !close(fd));
	fd = open("/mnt/hwkm-data", O_CREAT|O_EXCL|O_WRONLY, 0600);
	VERIFY(fd >= 0 && write(fd, block, sizeof(block)) == sizeof(block));
	VERIFY(!fsync(fd) && !close(fd) && !umount("/mnt"));
	VERIFY(crypt_init(&cd, "/dev/vda4") == 0);
	VERIFY(crypt_load(cd, "LUKS2", NULL) == 0);
	VERIFY(!crypt_deactivate(cd, "uke-root"));
	VERIFY(run_helper("open", uuid, "/dev/null", 0) == 0);
	check_hwkm_payload();
	VERIFY(!crypt_deactivate(cd, "uke-root"));
	VERIFY(activate(cd, "/primary") == 0);
	check_hwkm_payload();
	VERIFY(!crypt_deactivate(cd, "uke-guest"));
	crypt_free(cd);
	dprintf(1, "UKE_HWKM_FIXTURE_OK recovery wrong-device wrong-uuid repeat-open\n");
}
