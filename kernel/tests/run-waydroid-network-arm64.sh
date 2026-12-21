#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Run from the Senemos PC build environment against an image-only output.
# This disk contains only PID 1 and the matching signed PF_KEY module.
set -euo pipefail
umask 077
here=$(dirname "$(realpath "$0")")
k=$(realpath -e "${1:?Pass the directory containing Image and modules.tar.zst}")
q=${SENEMOS_VM_ROOT:?Set the QEMU SDK root}
sysroot=${SENEMOS_ARM64_ROOT:?Set the ARM64 sysroot}
(cd "$k"; sha256sum --strict --quiet -c SHA256SUMS)
"$here/check-waydroid-network.sh" "$k/config"

work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
cd "$work"
mkdir -p root/{dev,proc,sys,sbin,usr/lib/systemd}
ln -s /usr/lib/systemd/systemd root/sbin/init
clang --target=aarch64-linux-gnu --sysroot="$sysroot" -Wall -Werror \
    -fno-stack-protector -fno-builtin -O2 -nostdlib -ffreestanding -static \
    -fuse-ld=lld -o root/usr/lib/systemd/systemd "$here/waydroid-network-arm64.c"
tar --zstd -tf "$k/modules.tar.zst" >modules
member=$(grep -E '/af_key\.ko(\.zst)?$' modules)
[[ $member != *$'\n'* ]]
tar --zstd -xOf "$k/modules.tar.zst" -- "$member" >pf
if [[ $member == *.zst ]]; then
    zstd -dc pf >root/af_key.ko
else
    mv pf root/af_key.ko
fi
test -n "$(modinfo -F signer root/af_key.ko)"
truncate -s 96M disk
printf 'label: gpt\nstart=2048, size=180224, type=linux, name="linux"\n' |
    sfdisk --no-reread --no-tell-kernel disk >partition.log
mkfs.ext4 -q -b 4096 -E offset=1048576 -d root disk 22528
timeout -k 5s 100 env LD_LIBRARY_PATH="$q/usr/lib64" "$q/usr/bin/qemu-system-aarch64" \
    -L "$q/usr/share/qemu" -machine virt,dtb-randomness=off -cpu max -smp 2 -m 2G \
    -nographic -monitor none -nic none -no-reboot -snapshot -kernel "$k/Image" \
    -drive if=none,id=demo,format=raw,file=disk -device virtio-blk-device,drive=demo \
    -append 'console=ttyAMA0' </dev/null >disk.log 2>&1 || { tail -20 disk.log; exit 1; }
cat disk.log
grep -q '^PASS XFRM' disk.log
