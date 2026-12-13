// SPDX-License-Identifier: GPL-2.0-only
#include "uke-luks.h"
#include <sys/ioctl.h>
#ifdef UKE_HWKM_OFFLINE
#include <cstdio>
#include <cerrno>
#endif
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>

int hwkm_request(uke_luks& request, bool create) {
    int fd = open("/dev/uke-hwkm-luks", O_RDWR | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) return -1;
    struct stat st{};
    int rc = -1;
    if (!fstat(fd, &st) && S_ISCHR(st.st_mode) && st.st_uid == 0 && !(st.st_mode & 0077))
        rc = ioctl(fd, create ? UKE_LUKS_NEW : UKE_LUKS_OPEN, &request);
#ifdef UKE_HWKM_OFFLINE
    if (rc < 0) std::fprintf(stderr, "HWKM request refused (errno %d)\n", errno);
#endif
    close(fd);
    return rc;
}
