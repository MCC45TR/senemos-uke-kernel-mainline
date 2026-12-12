#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Build only. One private scratch tree and one replaceable local result.
set -Eeuo pipefail
export LC_ALL=C
umask 077
die() { printf '%s\n' "$*" >&2; exit 1; }
[[ $# == 3 && $(uname -m) == x86_64 && $EUID != 0 ]] ||
    die "Usage: $0 PREPARED_LINUX_TREE CONFIG STATE_PARENT"
src=$(realpath -e -- "$1")
config=$(realpath -e -- "$2")
parent=$(realpath -e -- "$3")
[[ -d $parent && -O $parent && $parent != / && -s $config && -f $config ]] || die 'Invalid input'
state=$parent/.senemos-arm64
[[ $src != "$state" && $src != "$state/"* && $config != "$state/"* ]] || die 'Input inside output'
[[ -s $src/scripts/Makefile.build && -s $src/arch/arm64/boot/dts/qcom/sm7675-xiaomi-uke.dts &&
   ! -e $src/.config && ! -e $src/include/config ]] || die 'An out-of-tree ready Uke Linux source is required'
available=$(nproc)
jobs=${JOBS:-$((available < 32 ? available : 32))}
[[ $jobs =~ ^[1-9][0-9]?$ && $jobs -le 32 ]] || die 'JOBS must be 1 to 32'
for tool in make clang clang++ ld.lld llvm-ar llvm-nm llvm-objcopy llvm-strip llvm-readelf \
    rustc bindgen gcc bc flex bison openssl perl zstd tar flock setsid findmnt; do
    command -v "$tool" >/dev/null || die "Missing $tool"
done
unset KBUILD_OUTPUT KBUILD_EXTMOD KBUILD_EXTMOD_OUTPUT KCONFIG_CONFIG MAKEFLAGS MFLAGS KERNELRELEASE \
    INSTALL_MOD_PATH INSTALL_PATH CROSS_COMPILE CC CXX CFLAGS LDFLAGS KCFLAGS KCPPFLAGS
export ARCH=arm64 LLVM=1 LLVM_IAS=1 LOCALVERSION=-uke-local
export KBUILD_BUILD_USER=senemos KBUILD_BUILD_HOST=pc KBUILD_BUILD_VERSION=1
export CCACHE_DISABLE=1
[[ $(make -s --no-print-directory -C "$src" kernelversion) == 7.3.8 ]] || die 'Expected Linux 7.3.8'
tag=senemos-private-arm64-v1
if mkdir -m700 -- "$state" 2>/dev/null; then
    printf '%s\n' "$tag" >"$state/.owner"
fi
owned() {
    [[ -d $1 && ! -L $1 && -O $1 && $(stat -c %a "$1") == 700 && -f $1/.owner &&
        ! -L $1/.owner && -O $1/.owner && $(<"$1/.owner") == "$tag" ]]
}
owned "$state" || die 'Refusing unowned build directory'
exec 9<"$state"
flock -n 9 || die 'A build is active'
cd "$state"
remove_owned() {
    [[ $1 == work || $1 == latest ]] || exit 2
    if [[ -e $1 || -L $1 ]]; then
        owned "$1" || die "Refusing unexpected $1 directory"
        local target mounts
        mounts=$(findmnt -rno TARGET) || die 'Cannot check mount points'
        while IFS= read -r target; do
            printf -v target '%b' "$target"
            [[ $target != "$PWD/$1" && $target != "$PWD/$1/"* ]] || die "Mount below $1"
        done <<<"$mounts"
        rm -rf --one-file-system -- "$1"
    fi
}
free_kib() { df -Pk . | awk 'NR==2 {print $4}'; }
remove_owned work
if [[ -e latest || -L latest ]]; then owned latest || die 'Refusing unexpected latest directory'; fi
(( $(free_kib) >= 32*1024*1024 )) || die 'Need 8 GiB build space and a 24 GiB reserve'
df -Pi . | awk 'NR==2 && $2>0 && $4<150000 {exit 1}' || die 'Insufficient inodes'
awk '/^MemAvailable:/ {ok=$2>8388608} END{exit !ok}' /proc/meminfo || die 'Need 8 GiB available memory'
mkdir -m700 work
printf '%s\n' "$tag" >work/.owner
child=
cleanup() {
    local status=$?
    trap - EXIT HUP INT TERM
    if [[ -n $child ]]; then kill -TERM -- "-$child" 2>/dev/null || :; wait "$child" || :; fi
    remove_owned work
    exit "$status"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM HUP
mkdir -m700 work/{obj,tmp,result}
cp work/.owner work/result/
export TMPDIR=$state/work/tmp
out=$state/work/obj
result=$state/work/result
cp -- "$config" "$out/.config"
# Non-bootable development build. Never embed a previous build's initramfs.
bash "$src/scripts/config" --file "$out/.config" --set-str INITRAMFS_SOURCE ''
build=(make -s --no-print-directory -C "$src" O="$out" -j"$jobs")
"${build[@]}" olddefconfig
for flag in ARM64 ARCH_QCOM MODULES MODULE_SIG_FORCE MODULE_SIG_ALL RUST; do
    grep -Fxq "CONFIG_$flag=y" "$out/.config" || die "Missing $flag"
done
"${build[@]}" rustavailable
release=$("${build[@]}" kernelrelease)
[[ $release == 7.3.8-uke-local ]] || die "Unexpected ABI $release"
printf 'Building %s with %s jobs\n' "$release" "$jobs"
setsid "${build[@]}" Image modules qcom/sm7675-xiaomi-uke.dtb &
child=$!
while kill -0 "$child" 2>/dev/null; do
    (( $(free_kib) > 24*1024*1024 )) || die 'Disk reserve reached'
    sleep 3
done
wait "$child"
child=
llvm-readelf -h "$out/vmlinux" | grep -E 'Machine:.*AArch64'
"${build[@]}" modules_install INSTALL_MOD_PATH="$state/work/modules" INSTALL_MOD_STRIP=1 DEPMOD=true
mods=$state/work/modules/lib/modules/$release
find "$mods" -maxdepth 1 -type l \( -name build -o -name source \) -delete
[[ -n $(find "$mods/kernel" -name '*.ko*' -print -quit) ]] || die 'No modules built'
tar -C "$state/work/modules" -cf - lib | zstd -T4 -3 -q >"$result/modules.tar.zst"
cp "$out/arch/arm64/boot/Image" "$out/arch/arm64/boot/dts/qcom/sm7675-xiaomi-uke.dtb" \
    "$out/System.map" "$out/Module.symvers" "$out/certs/signing_key.x509" "$result/"
cp "$out/.config" "$result/config"
printf '%s\n' "$release" >"$result/kernel.release"
(cd "$result"; sha256sum Image *.dtb System.map Module.symvers config kernel.release modules.tar.zst signing_key.x509 >SHA256SUMS)
remove_owned latest
mv -T work/result latest
printf 'Development output only. %s/latest (%s, %ss)\n' "$state" "$(du -sh latest | cut -f1)" "$SECONDS"
