// SPDX-License-Identifier: GPL-2.0-only
/* Guest-only test against a synthetic, throwaway ext4 partition. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define ROOT "/mnt/vendor/persist"
#define BASE "/sys/firmware/uke_persist/"
#define SECURE (MS_NODEV | MS_NOSUID | MS_NOEXEC)
#define REQUIRE(exp) do { if (!(exp)) { \
	printf("FAIL line %d errno %d\n", __LINE__, errno); goto end; \
} } while (0)

struct record {
	const char *name;
	const char *path;
};
#define RECORD(name, path, limit) { #name, path }
static const struct record records[] = {
#include "records.inc"
};
static int matches(const struct record *rec)
{
	char a[8192], b[8192], path[256];
	const char *suffix = rec->path ? rec->path :
		"stability/abnormal_poweroff_2025-12-31-23:59:59.txt";
	struct stat st;
	int ok = 0;

	snprintf(path, sizeof(path), "%s%s", BASE, rec->name);
	int fd = open(path, O_RDONLY);
	snprintf(path, sizeof(path), "%s/%s", ROOT, suffix);
	int src = open(path, O_RDONLY);
	if (fd < 0 || src < 0 || fstat(fd, &st) || (st.st_mode & 0777) != 0400)
		goto out;
	for (;;) {
		ssize_t n = read(fd, a, sizeof(a));
		if (n < 0 || read(src, b, n ? n : 1) != n || memcmp(a, b, n))
			goto out;
		if (!n)
			break;
	}
	ssize_t len = pread(fd, a, 7, 3);
	if (len < 0 || len != pread(src, b, 7, 3) || memcmp(a, b, len) ||
	    pread(fd, a, 1, 1024 * 1024) != 0)
		goto out;
	ok = 1;
out:
	if (fd >= 0) close(fd);
	if (src >= 0) close(src);
	return ok;
}
static int refused(const char *name, int expected)
{
	int fd = open(name, O_RDONLY);
	char buf[16];
	if (fd < 0)
		return errno == expected;
	int ret = read(fd, buf, sizeof(buf)) < 0 && errno == expected;
	close(fd);
	return ret;
}
int main(void)
{
	int status, fd;
	pid_t child;
	setbuf(stdout, NULL);
	REQUIRE(!mount("sysfs", "/sys", "sysfs", 0, NULL));
	REQUIRE(!mount("devtmpfs", "/dev", "devtmpfs", 0, NULL) || errno == EBUSY);
	if (access(BASE, F_OK) != 0) {
		puts("PASS foreign machine has no factory ABI");
		goto end;
	}
	REQUIRE(refused(BASE "device_id", ENODEV));
	REQUIRE(!mount("/dev/vda2", ROOT, "ext4", SECURE, NULL));
	REQUIRE(refused(BASE "device_id", ENODEV));
	REQUIRE(!umount(ROOT));
	REQUIRE(!mount("/dev/vda2", ROOT, "ext4", MS_RDONLY, "noload"));
	REQUIRE(refused(BASE "device_id", ENODEV));
	REQUIRE(!umount(ROOT));
	REQUIRE(!mount("/dev/vda2", ROOT, "ext4", MS_RDONLY | SECURE, "noload"));
	for (size_t i = 0; i < sizeof(records) / sizeof(records[0]); i++) {
		if (!matches(&records[i])) {
			printf("Failed record %s errno %d\n", records[i].name, errno);
			goto end;
		}
	}
	REQUIRE(open(BASE "device_id", O_WRONLY) < 0);
	fd = open(BASE "device_id", O_RDONLY);
	REQUIRE(fd >= 0);
	child = fork();
	REQUIRE(child >= 0);
	if (!child) {
		char b;
		if (setuid(65534)) _exit(1);
		if (read(fd, &b, 1) >= 0 || errno != EACCES) _exit(2);
		_exit(refused(BASE "device_id", EACCES) ? 0 : 3);
	}
	REQUIRE(waitpid(child, &status, 0) == child && status == 0);
	close(fd);
	REQUIRE(!umount(ROOT));
	REQUIRE(!mount("/dev/vda3", ROOT, "ext4", MS_RDONLY | SECURE, "noload"));
	REQUIRE(refused(BASE "device_id", ENODEV));
	REQUIRE(!umount(ROOT));
	REQUIRE(!mount("/dev/vda2", ROOT, "ext4", SECURE, NULL));
	REQUIRE(!unlink(ROOT "/serialno/.sno"));
	REQUIRE(!symlink(".psno", ROOT "/serialno/.sno"));
	REQUIRE(!link(ROOT "/factory_id/.factory_id", ROOT "/copy"));
	REQUIRE(!truncate(ROOT "/time/ats_1", 9));
	REQUIRE(!unlink(ROOT "/bluetooth/adjust_ble_rssi.txt"));
	REQUIRE(!rename(ROOT "/runin", ROOT "/original"));
	REQUIRE(!symlink("original", ROOT "/runin"));
	REQUIRE(!umount(ROOT));
	REQUIRE(!mount("/dev/vda2", ROOT, "ext4", MS_RDONLY | SECURE, "noload"));
	/* A final symlink fails the regular inode check before open. */
	REQUIRE(refused(BASE "device_id", EPERM));
	REQUIRE(refused(BASE "factory_id", EPERM));
	REQUIRE(refused(BASE "ats_1", EFBIG));
	REQUIRE(refused(BASE "ble_rssi_adjust", ENOENT));
	REQUIRE(refused(BASE "run_in_time", ELOOP));
	REQUIRE(!umount(ROOT));
	puts("PASS 35 records, permissions, partition identity, offsets and tamper rejection");
end:
	reboot(RB_POWER_OFF);
	return 1;
}
