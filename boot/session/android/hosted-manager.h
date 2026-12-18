// SPDX-License-Identifier: MIT
// Included privately by Android libselinux after the hosted view check.
#include <sys/socket.h>

static const char uke_init_sid[] = "system_u:system_r:uke_android_init_t:s0";
static const char uke_manager_sid[] = "system_u:system_r:uke_android_servicemanager_t:s0";
static uint32_t uke_registry_status[5];

static int uke_current_registry(void)
{
	uint32_t now[5];
	int fd = open(SELINUXMNT "/status", O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
	if (fd < 0)
		return 0;
	ssize_t n = read(fd, now, sizeof(now));
	close(fd);
	return n == sizeof(now) && now[0] == 1 && !(now[1] & 1) && now[2] == 1 &&
	       !memcmp(now, uke_registry_status, sizeof(now));
}

static int uke_accept_registry(void)
{
	const char *value = getenv("UKE_MANAGER_STATUS_FD");
	if (!value || getppid() != 1 || !*value || strspn(value, "0123456789") != strlen(value))
		return 0;
	long number = strtol(value, NULL, 10);
	if (number < 3 || number > INT_MAX || unsetenv("UKE_MANAGER_STATUS_FD"))
		return 0;
	int fd = (int)number;
	struct ucred peer;
	char label[128];
	int type;
	socklen_t l = sizeof(label), p = sizeof(peer), t = sizeof(type);
	int ok = !getsockopt(fd, SOL_SOCKET, SO_TYPE, &type, &t) &&
	         t == sizeof(type) && type == SOCK_SEQPACKET &&
	         !getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &peer, &p) &&
	         p == sizeof(peer) && peer.pid == getpid() &&
	         !getsockopt(fd, SOL_SOCKET, SO_PEERSEC, label, &l) &&
	         l == sizeof(uke_init_sid) && !memcmp(label, uke_init_sid, l) &&
	         recv(fd, uke_registry_status, sizeof(uke_registry_status),
	              MSG_TRUNC | MSG_DONTWAIT) == sizeof(uke_registry_status);
	close(fd);
	return ok && uke_current_registry();
}

// These are the two exact decisions made by PolicyQuery for the current
// policy generation. The pinned Android service label names only manager.
int uke_registry_access(const char *source, const char *target, const char *permission);
int uke_registry_access(const char *source, const char *target, const char *permission)
{
	if (source && target && permission &&
	    !strcmp(target, "u:object_r:service_manager_service:s0") &&
	    ((!strcmp(source, uke_manager_sid) && !strcmp(permission, "add")) ||
	     (!strcmp(source, uke_init_sid) && !strcmp(permission, "find"))) &&
	    uke_current_registry())
		return 0;
	errno = EACCES;
	return -1;
}
