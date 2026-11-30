#!/usr/bin/bash
set -Eeuo pipefail
export LC_ALL=C
tree=$(realpath -e "$1")
out=$(realpath -m "$2")
config=$(realpath -e "$3")
symvers=$(realpath -e "$4")
patch=$(realpath -e "$5")
jobs=$6
cd "$tree"
mkdir -p "$out"
export ARCH=arm64 LLVM=1 LLVM_IAS=1
cp "$config" "$out/.config"
# The installed config records an absolute path to the former worker's
# embedded initramfs. Module preparation does not build or use the initramfs.
make -s O="$out" LOCALVERSION=-47 olddefconfig
cmp <(grep -E '^(CONFIG_|# CONFIG_)' "$config") <(grep -E '^(CONFIG_|# CONFIG_)' "$out/.config")
[[ $(make -s O="$out" LOCALVERSION=-47 kernelrelease) == 7.3.5-47 ]]
make -s O="$out" LOCALVERSION=-47 -j"$jobs" modules_prepare
cp "$symvers" "$out/Module.symvers"
sha256sum "$config" "$symvers" "$patch" > "$out/issue62-inputs.sha256"
sha256sum drivers/gpu/drm/msm/msm_fb.c > "$out/issue62-preimage.sha256"
git apply --check --whitespace=error "$patch"
git apply --whitespace=error "$patch"
sha256sum drivers/gpu/drm/msm/msm_fb.c > "$out/issue62-postimage.sha256"
make -s O="$out" LOCALVERSION=-47 -j"$jobs" M=drivers/gpu/drm/msm modules
module="$out/drivers/gpu/drm/msm/msm.ko"
test -s "$module"
llvm-readelf -h "$module" | grep -E 'Machine:.*AArch64'
[[ $(modinfo -F vermagic "$module") == '7.3.5-47 SMP preempt mod_unload aarch64' ]]
[[ -z $(modinfo -F signer "$module") ]]
llvm-nm -u "$module" | awk '$1=="U" {print $2}' | sort -u > "$out/issue62-imports.txt"
awk '{print $2}' "$symvers" | sort -u > "$out/issue62-exported.txt"
comm -23 "$out/issue62-imports.txt" "$out/issue62-exported.txt" > "$out/issue62-missing.txt"
test ! -s "$out/issue62-missing.txt"
sha256sum "$module" > "$out/issue62-module.sha256"
git apply --reverse --check --whitespace=error "$patch"
git apply --reverse --whitespace=error "$patch"
sha256sum -c --strict "$out/issue62-preimage.sha256"
