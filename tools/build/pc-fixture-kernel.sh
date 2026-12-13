#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Minimal system guest for host-side AArch64 test executables. Never package it.
set -Eeuo pipefail
umask 077
export LC_ALL=C
[[ $# == 1 && $EUID != 0 && $(uname -m) == x86_64 ]]
cache=$(realpath -e "$SENEMOS_HOST_SDK/..")
target=$cache/test-guest
if [[ -d $target && ! -L $target && -O $target ]];then
    cd "$target"
    sha256sum -c --quiet --strict SHA256SUMS
    exit 0
fi
[[ ! -e $target && ! -L $target ]]
cd "$(realpath -e "$1")"
export ARCH=arm64 LLVM=1 LLVM_IAS=1 LOCALVERSION=-pc-probe
export KBUILD_BUILD_TIMESTAMP='2026-11-10 00:00:00 UTC' KBUILD_BUILD_VERSION=1
export KBUILD_BUILD_USER=senemos KBUILD_BUILD_HOST=pc
[[ $(make -s kernelversion) == 7.3.8 && ! -f .config ]]
df -Pk "$cache" |awk 'NR==2{exit ($4<25*1024*1024)}'
df -Pi "$cache" |awk 'NR==2&&$2&&$4<20000{exit 1}'
work=$(mktemp -d "$cache/.fixture.XXXXXXXX")
trap 'rm -rf --one-file-system -- "$work"' EXIT
out=$work/out
mkdir "$out" "$work/result"
make -s O="$out" tinyconfig
args=()
for k in PRINTK ARM_PSCI_FW SMP HIGH_RES_TIMERS POSIX_TIMERS MULTIUSER TTY SERIAL_AMBA_PL011 \
    SERIAL_AMBA_PL011_CONSOLE DEVTMPFS DEVTMPFS_MOUNT SYSFS PROC_FS BINFMT_ELF BINFMT_SCRIPT \
    SHMEM TMPFS FUTEX BLK_DEV_INITRD RD_GZIP COREDUMP KALLSYMS SYSVIPC EPOLL SIGNALFD TIMERFD \
    EVENTFD OF ARM_GIC ARM_GIC_V3 ARM_ARCH_TIMER GENERIC_CLOCKEVENTS;do
    args+=(-e "$k")
done
bash scripts/config --file "$out/.config" "${args[@]}" -d INITRAMFS_FORCE -d CMDLINE_FORCE \
    -d CPU_FREQ -d MODULES -d NET -d SYSTEM_TRUSTED_KEYRING --set-str INITRAMFS_SOURCE ""
make -s O="$out" olddefconfig
for k in ARM64 BINFMT_ELF BINFMT_SCRIPT SERIAL_AMBA_PL011_CONSOLE BLK_DEV_INITRD PROC_FS DEVTMPFS;do
    grep -Fxq "CONFIG_$k=y" "$out/.config"
done
if grep -Eq '^CONFIG_(CMDLINE_FORCE|INITRAMFS_FORCE|MODULES|NET)=y' "$out/.config";then exit 1;fi
jobs=${JOBS:-20}
[[ $jobs =~ ^[1-9][0-9]?$ && $jobs -le 32 ]]
make -s -j"$jobs" O="$out" Image
gcc -O2 -Wall -Werror usr/gen_init_cpio.c -o "$work/result/gen_init_cpio"
cp "$out/arch/arm64/boot/Image" "$work/result/"
cp "$out/.config" "$work/result/config"
(cd "$work/result";sha256sum Image gen_init_cpio config >SHA256SUMS)
mv -T "$work/result" "$target"
echo 'Prepared a separate ARM64 test kernel for the isolated sanitizer guest'
