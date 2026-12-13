#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail

tree=$(realpath -e -- "${1:?pass the kernel tree with the folio policy applied}")
shift
if (( ! $# )); then set -- gcc clang; fi
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT

sed -n '/^static int msm_gem_set_large_folios(/,/^}/p; /^static struct vfsmount \*msm_gem_backing_mount(/,/^}/p' \
    "$tree/drivers/gpu/drm/msm/msm_gem.c" > "$tmp/msm-policy.h"
sed -n '/^int drm_gem_object_init_with_mnt(/,/^}/p; /^int drm_gem_object_init(/,/^}/p' \
    "$tree/drivers/gpu/drm/drm_gem.c" > "$tmp/drm-init.h"

cat > "$tmp/check.c" <<'EOF'
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

typedef uint32_t u32;
typedef unsigned int vma_flags_t;
#define SZ_2M (2u * 1024 * 1024)
#define SZ_32M (32u * 1024 * 1024)
#define MSM_BO_NO_SHARE 1u
#define READ_ONCE(x) (x)
#define WRITE_ONCE(x, value) ((x) = (value))
#define VMA_NORESERVE_BIT 1u
#define mk_vma_flags(bits) (bits)
#define IS_ERR(ptr) (ptr == &failed_file)
#define PTR_ERR(ptr) (-ENOMEM)

struct kernel_param { void *arg; };
struct vfsmount { int unused; };
struct drm_device { struct vfsmount *mount; };
struct file { struct vfsmount *mount; };
struct drm_gem_object { struct file *filp; };
static struct file failed_file, small_file, huge_file;
static bool fail_setup;
static bool uke_gem_large_folios;

static int kstrtobool(const char *value, bool *result)
{
	if (!strcmp(value, "Y"))
		*result = true;
	else if (!strcmp(value, "N"))
		*result = false;
	else
		return -EINVAL;
	return 0;
}

static struct vfsmount *drm_gem_get_huge_mnt(struct drm_device *dev)
{
	return dev->mount;
}

static void drm_gem_private_object_init(struct drm_device *dev,
					struct drm_gem_object *obj, size_t size)
{
	assert(dev && size);
	obj->filp = NULL;
}

static struct file *shmem_file_setup(const char *name, size_t size, vma_flags_t flags)
{
	assert(name && size && flags == VMA_NORESERVE_BIT);
	return fail_setup ? &failed_file : &small_file;
}

static struct file *shmem_file_setup_with_mnt(struct vfsmount *mnt, const char *name,
					      size_t size, vma_flags_t flags)
{
	assert(mnt && name && size && flags == VMA_NORESERVE_BIT);
	huge_file.mount = mnt;
	return fail_setup ? &failed_file : &huge_file;
}

#include "msm-policy.h"
#include "drm-init.h"

int main(void)
{
	struct vfsmount mount;
	struct drm_device uke = { &mount }, generic = { NULL };
	const struct kernel_param setting = { &uke_gem_large_folios };
	struct drm_gem_object old, selected, next;
	const size_t observed = 27340800;

	assert(!msm_gem_backing_mount(&uke, observed, 0));
	assert(!drm_gem_object_init_with_mnt(&uke, &old, observed, NULL));
	assert(old.filp == &small_file);
	assert(msm_gem_set_large_folios("invalid", &setting) == -EINVAL);
	assert(!uke_gem_large_folios);
	assert(!msm_gem_set_large_folios(NULL, &setting));
	assert(msm_gem_backing_mount(&uke, observed, 0) == &mount);
	assert(msm_gem_backing_mount(&uke, SZ_2M, 0) == &mount);
	assert(msm_gem_backing_mount(&uke, SZ_32M, 0) == &mount);
	assert(!msm_gem_backing_mount(&uke, SZ_2M - 4096, 0));
	assert(!msm_gem_backing_mount(&uke, SZ_32M + 4096, 0));
	assert(!msm_gem_backing_mount(&uke, observed, MSM_BO_NO_SHARE));
	assert(!msm_gem_backing_mount(&generic, observed, 0));
	assert(!drm_gem_object_init_with_mnt(&uke, &selected, observed,
					    msm_gem_backing_mount(&uke, observed, 0)));
	assert(selected.filp == &huge_file && selected.filp->mount == &mount);
	assert(msm_gem_set_large_folios("invalid", &setting) == -EINVAL);
	assert(uke_gem_large_folios);
	assert(!msm_gem_set_large_folios("N", &setting));
	assert(!msm_gem_backing_mount(&uke, observed, 0));
	assert(!drm_gem_object_init_with_mnt(&uke, &next, observed,
					    msm_gem_backing_mount(&uke, observed, 0)));
	assert(old.filp == &small_file && next.filp == &small_file);
	assert(selected.filp == &huge_file && selected.filp->mount == &mount);
	assert(!drm_gem_object_init(&uke, &next, 4096));
	assert(next.filp == &huge_file);
	assert(!drm_gem_object_init(&generic, &next, observed));
	assert(next.filp == &small_file);
	fail_setup = true;
	assert(drm_gem_object_init(&generic, &next, observed) == -ENOMEM);
	assert(!next.filp);
	assert(drm_gem_object_init(&uke, &next, observed) == -ENOMEM);
	assert(!next.filp);
	return 0;
}
EOF

for compiler in "$@"; do
    "$compiler" -std=gnu11 -O2 -Wall -Wextra -Werror -fsanitize=undefined \
        -fno-sanitize-recover=undefined "$tmp/check.c" -o "$tmp/check"
    "$tmp/check"
done
printf '%s\n' 'MSM GEM allocation scope and shmem fallback checks passed.'
