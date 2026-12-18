#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -Eeuo pipefail
umask 077
export LC_ALL=C
gapps=0
second=0
apex=0
probe=0
if [[ ${1:-} == --init-mounts && $# -gt 1 ]]; then
    probe=1
    helper=$(realpath -e "$2")
    shift 2
fi
if [[ ${1:-} == --bootstrap ]]; then apex=1; shift; fi
if [[ ${1:-} == --second-stage ]]; then second=1; shift; fi
if [[ ${1:-} == --penguin-gapps ]]; then gapps=1; shift; fi
[[ $# == 8 && $EUID != 0 && $probe -le $apex && $((apex + second)) -le 1 &&
   $1 =~ ^[a-zA-Z0-9][a-zA-Z0-9_.-]{0,63}$ &&
   $4 =~ ^[a-f0-9]{64}$ ]] || {
    echo "Usage: $0 [[--init-mounts BIONIC_TEST] --bootstrap|--second-stage] [--penguin-gapps] ROM_ID PAIRED_DIRECTORY LAYOUT LAYOUT_SHA256 SENEMOS_OUTPUT GEN_INIT_CPIO ARM64_TEST_INIT ARM64_SYSROOT" >&2
    exit 2
}
qemu=$(command -v "${QEMU_SYSTEM_AARCH64:-qemu-system-aarch64}")
kernel=$(realpath -e "$5")
gen=$(realpath -e "$6")
src=$(realpath -e "$2")
sysroot=$(realpath -e "$8")
work=$(mktemp -d "$src/../.rom-guest.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
printf '%s' "$1" > "$work/id"
printf '%s' "$4" > "$work/pin"
cp "$3" "$work/layout"
cp "$7" "$work/init"
(cd "$kernel" && sha256sum --quiet --strict -c SHA256SUMS)
cd "$work"
echo "$4  layout" | sha256sum --quiet --strict -c -
release=$(cat "$kernel/kernel.release")
[[ $release =~ ^[0-9A-Za-z.+_-]+$ ]]
tar --strip-components=6 -xf "$kernel/modules.tar.zst" "lib/modules/$release/kernel/drivers/md/"{dm-mod,dm-bufio,dm-verity}.ko
tar --strip-components=6 -xf "$kernel/modules.tar.zst" "lib/modules/$release/kernel/"{fs/netfs/netfs,fs/9p/9p,net/9p/9pnet,net/9p/9pnet_virtio}.ko
cp -L "$sysroot"/usr/lib/ld-linux-aarch64.so.1 "$sysroot"/usr/lib64/{libcrypto.so.4,libz.so.1,libstdc++.so.6,libm.so.6,libc.so.6,libgcc_s.so.1} .
cat >manifest <<'CPIO'
dir /lib 0755 0 0
dir /lib64 0755 0 0
file /lib/ld-linux-aarch64.so.1 ld-linux-aarch64.so.1 0555 0 0
file /lib64/libcrypto.so.4 libcrypto.so.4 0555 0 0
file /lib64/libz.so.1 libz.so.1 0555 0 0
file /lib64/libstdc++.so.6 libstdc++.so.6 0555 0 0
file /lib64/libm.so.6 libm.so.6 0555 0 0
file /lib64/libc.so.6 libc.so.6 0555 0 0
file /lib64/libgcc_s.so.1 libgcc_s.so.1 0555 0 0
dir /dev 0755 0 0
nod /dev/console 0600 0 0 c 5 1
dir /proc 0755 0 0
dir /sys 0755 0 0
file /init init 0755 0 0
file /layout layout 0400 0 0
file /id id 0400 0 0
file /pin pin 0400 0 0
file /netfs.ko netfs.ko 0400 0 0
file /9pnet.ko 9pnet.ko 0400 0 0
file /9pnet_virtio.ko 9pnet_virtio.ko 0400 0 0
file /9p.ko 9p.ko 0400 0 0
file /dm-mod.ko dm-mod.ko 0400 0 0
file /dm-bufio.ko dm-bufio.ko 0400 0 0
file /dm-verity.ko dm-verity.ko 0400 0 0
CPIO
if ((probe)); then
    cp "$helper" init-apex
    echo 'file /init-apex init-apex 0555 0 0' >>manifest
fi
"$gen" manifest >initrd
mkdir -p images/ramdisk
for name in system.img system_ext.img product.img vendor.img odm.img ramdisk/init; do
    [[ -f $src/$name && ! -L $src/$name ]]
    cp --reflink=always -- "$src/$name" "images/$name"
done
run() {
    timeout -k 3 120 "$qemu" -machine virt,gic-version=3 -cpu max -smp 2 -m 1024M -accel tcg \
        -nodefaults -no-reboot -nic none -display none -monitor none -serial stdio \
        -kernel "$kernel/Image" -initrd initrd -append "console=ttyAMA0 rdinit=/init quiet uke.rom=fixture uke.apex=$apex uke.second=$second uke.gapps=$gapps panic=-1" \
        -fsdev local,id=rom,path=images,readonly=on,security_model=none -device virtio-9p-device,fsdev=rom,mount_tag=paired 2>&1 | tee "$1"
}
run good
grep -qF 'PASS isolated Android PID 1, mapped files, private Binder and hidden host paths' good
if ((second)); then
    grep -qF 'OBSERVED Android second stage, property socket and early-init actions' good
else
    grep -qF 'PASS four private boot mounts survived namespace switch, descriptors closed' good
    if ((apex)); then
        if ((probe)); then
            grep -qF 'PASS native init mount functions created empty APEX views' good
            grep -qF 'PASS distinct linker configurations, bootstrap' good
            grep -qF 'PASS hosted init across exec, separate APEX views and invalid handoffs refused' good
            [[ $(grep -c '^PASS private dev, proc, Binder and PTY across exec' good) == 2 ]]
            [[ $(grep -c '^PASS Binder observer guest ID across exec ' good) == 2 ]]
            [[ $(grep '^PASS Binder observer guest ID across exec ' good | sort -u | wc -l) == 2 ]]
            grep -qF 'OBSERVED missing SELinux policy at hosted entry' good
            grep -qF 'PASS missing policy refused before Android services' good
        fi
        [[ $(grep -c '^PASS bootstrap APEX ' good) == 5 ]]
        grep -qF 'PASS Android linkerconfig from verified factory APEX' good
    fi
    if grep -qF 'Android | ' good; then exit 1; fi
fi
grep -qF 'PASS pinned release and both Android init digests' good
grep -qF 'PASS detached root, ARM64 init read and all mappings retired' good
[[ $(grep -cF 'dm-verity read-only Android 17' good) == 5 ]]
if ((gapps)); then [[ $(grep -cF 'PASS verified read' good) == 5 ]]; fi
# Change only this disposable reflink. The release pin stays untouched.
if ((apex)); then
    # The first payload block follows the 4 KiB local ZIP header.
    block=$(debugfs -R 'bmap /system/apex/com.android.runtime.apex 1' images/system.img 2>/dev/null)
    [[ $block =~ ^[1-9][0-9]{0,7}$ && $(((block + 1) * 4096)) -le $(stat -c%s images/system.img) ]]
    offset=$((block * 4096 + 1080))
    [[ $(od -An -tx1 -j "$offset" -N2 images/system.img | tr -d ' ') == 53ef ]]
    printf '\000\000' | dd of=images/system.img bs=1 seek="$offset" conv=notrunc status=none
    run bad-apex
    grep -Ei 'verity.*(corrupt|mismatch)' bad-apex >/dev/null
    grep -qF 'FAIL Android root open verified Android filesystem' bad-apex
    if grep -qF 'PASS isolated Android PID 1' bad-apex; then exit 1; fi
    dd if="$src/system.img" of=images/system.img bs=4096 skip="$block" seek="$block" count=1 \
        conv=notrunc status=none
    echo 'PASS modified runtime APEX refused before guest execution'
fi
printf '\000\000' | dd of=images/odm.img bs=1 seek=1080 conv=notrunc status=none
run bad
grep -qF 'FAIL Android root open verified Android filesystem' bad
grep -Ei 'verity.*(corrupt|mismatch)' bad >/dev/null
if grep -qF 'PASS detached root' bad; then exit 1; fi
echo 'PASS modified ODM refused before root delivery'
printf '\000' | dd of=images/ramdisk/init bs=1 seek=0 conv=notrunc status=none
run changed
grep -qF 'FAIL Android root Android release digest mismatch' changed
if grep -qF 'PASS pinned release' changed; then exit 1; fi
echo 'PASS changed init refused before mapping'
