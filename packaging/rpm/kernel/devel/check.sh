#!/usr/bin/bash
# SPDX-License-Identifier: MIT
set -Eeuo pipefail

[[ $# == 2 ]]
sdk=$(realpath -e -- "$1")
release=$2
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
MODULE_LICENSE("GPL");
EOF

make -C "$work/build" ARCH=arm64 LLVM=1 M="$work/module" modules
module=$work/module/uke-devel-smoke.ko
readelf -h "$module" | grep -F AArch64
[[ $(modinfo -F vermagic "$module") == "$release "* ]]
printf 'ARM64 external module built for %s on %s.\n' "$release" "$(uname -m)"
