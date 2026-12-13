#!/usr/bin/bash
# SPDX-License-Identifier: MIT
set -Eeuo pipefail

[[ $# == 2 ]]
sdk=$(realpath -e -- "$1")
release=$2
here=$(dirname "$(realpath -e -- "$0")")
(cd "$sdk" && sha256sum -c --strict "$here/headers.sha256")
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT

"$sdk/prepare-host" "$work/build"
[[ $(<"$work/build/include/config/kernel.release") == "$release" ]]
mkdir -- "$work/module"
printf '%s\n' 'obj-m := uke-devel-smoke.o' > "$work/module/Kbuild"
cat > "$work/module/uke-devel-smoke.c" <<'EOF'
// SPDX-License-Identifier: GPL-2.0-only
#include <linux/init.h>
#include <linux/module.h>
#include <linux/iio/uke-ssc-flicker.h>
#include <linux/power/uke-typec.h>
#include <linux/qcom-uke-display.h>
#include <linux/shmem_fs.h>
#include <media/uke-camera-flicker-queue.h>
#include <media/uke-camera-flicker.h>
#include <uapi/linux/android/binder.h>
#include <uapi/linux/qcom-camss-config.h>

static int __init uke_devel_smoke_init(void)
{
	pr_info("Uke development headers smoke test\n");
	return 0;
}

static void __exit uke_devel_smoke_exit(void)
{
}

module_init(uke_devel_smoke_init);
module_exit(uke_devel_smoke_exit);
MODULE_DESCRIPTION("Uke external module build test");
MODULE_LICENSE("GPL");
EOF

make -C "$work/build" ARCH=arm64 LLVM=1 KCFLAGS=-Werror M="$work/module" modules
module=$work/module/uke-devel-smoke.ko
readelf -h "$module" | grep -F AArch64
[[ $(modinfo -F vermagic "$module") == "$release "* ]]
printf 'ARM64 external module built for %s on %s.\n' "$release" "$(uname -m)"
