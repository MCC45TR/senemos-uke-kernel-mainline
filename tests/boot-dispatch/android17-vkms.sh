#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Called by the Android 17 Mesa test with an isolated vendor tree.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 6 ]] || { echo 'Usage: android17-vkms.sh DEVELOPMENT INIT GEN_INIT_CPIO RUNTIME VENDOR PROBE' >&2; exit 2; }
development=$(realpath -e -- "$1")
init=$(realpath -e -- "$2")
gen=$(realpath -e -- "$3")
runtime=$(realpath -e -- "$4")
vendor=$(realpath -e -- "$5")
probe=$(realpath -e -- "$6")
qemu=$(command -v "${QEMU_SYSTEM_AARCH64:-qemu-system-aarch64}")
tmp=$(mktemp -d)
trap 'find "$tmp" -depth -delete' EXIT
for path in "$runtime" "$vendor" "$init" "$tmp" "$probe"; do
    [[ $path != *[[:space:]]* && $path != *'$'* ]] || exit 1
done
(cd "$development" && sha256sum --quiet --strict -c SHA256SUMS)
for item in CONFIG_DRM_VKMS=y CONFIG_CONFIGFS_FS=y CONFIG_DEVTMPFS=y CONFIG_RD_GZIP=y \
            'CONFIG_INITRAMFS_SOURCE=""' '# CONFIG_INITRAMFS_FORCE is not set'; do
    grep -Fxq "$item" "$development/config"
done
grep -q '^CONFIG_CMDLINE="rdinit=/usr/lib/systemd/systemd ' "$development/config"
# Only include the runtime files used by the loader test. The guest has
# no backing block device, persistent storage, network or host GPU.
timeout -k 2 12 bwrap --unshare-all --die-with-parent --clearenv \
    --ro-bind "$runtime/qemu-aarch64-static" /qemu --ro-bind "$runtime/apex" /apex \
    --ro-bind "$runtime/system/lib64" /system/lib64 --ro-bind "$runtime/generated" /linkerconfig \
    --ro-bind "$vendor" /vendor --ro-bind "$probe" /system/bin/uke-mesa-probe \
    --dev /dev --proc /proc --tmpfs /tmp -- /qemu -strace /system/bin/uke-mesa-probe --minigbm \
    > "$tmp/control" 2> "$tmp/trace"
grep -Fxq 'PASS Vulkan instance' "$tmp/control"
{
    awk -F '"' '/openat\(.*\) = [0-9]+$/ && $2 ~ /^\/(apex|system|vendor)\// {print $2}' "$tmp/trace"
    echo /apex/com.android.runtime/bin/linker64
    printf '/apex/com.android.runtime/lib64/bionic/%s.so\n' libc libdl libdl_android libm
} | sort -u > "$tmp/used"
: > "$tmp/marker"
cat > "$tmp/manifest" <<CPIO
dir /usr 0755 0 0
dir /usr/lib 0755 0 0
dir /usr/lib/systemd 0755 0 0
file /usr/lib/systemd/systemd $init 0755 0 0
file /uke-vkms-guest $tmp/marker 0400 0 0
dir /proc 0755 0 0
dir /sys 0755 0 0
dir /dev 0755 0 0
nod /dev/console 0600 0 0 c 5 1
dir /tmp 01777 0 0
dir /linkerconfig 0755 0 0
file /linkerconfig/ld.config.txt $runtime/generated/ld.config.txt 0644 0 0
dir /system 0755 0 0
dir /system/bin 0755 0 0
dir /system/lib64 0755 0 0
file /system/bin/uke-mesa-probe $probe 0755 0 0
slink /system/bin/linker64 /apex/com.android.runtime/bin/linker64 0777 0 0
dir /apex 0755 0 0
dir /vendor 0755 0 0
dir /vendor/lib64 0755 0 0
dir /vendor/lib64/hw 0755 0 0
dir /vendor/lib64/egl 0755 0 0
CPIO
find "$runtime/apex" -mindepth 1 -type d -printf 'dir /apex/%P 0755 0 0\n' | sort >> "$tmp/manifest"
while read -r item; do
    [[ $item =~ ^/[A-Za-z0-9_./@+-]+$ && $item != *..* ]] || exit 1
    case "$item" in
        /apex/*|/system/lib64/*) disk=$runtime$item ;;
        /vendor/lib64/*) disk=$vendor/${item#/vendor/} ;;
        *) continue ;;
    esac
    if [[ -L $disk ]]; then
        target=$(readlink "$disk")
        [[ $target =~ ^/apex/[A-Za-z0-9_./@+-]+$ && $target != *..* ]] || exit 1
        printf 'slink %s %s 0777 0 0\n' "$item" "$target"
    elif [[ -f $disk ]]; then
        printf 'file %s %s 0755 0 0\n' "$item" "$disk"
    fi
done < "$tmp/used" >> "$tmp/manifest"
"$gen" -t 0 "$tmp/manifest" | gzip -1n > "$tmp/ramdisk"
timeout -k 2 45 "$qemu" -machine virt,gic-version=3 -cpu max -smp 2 -m 1024M -accel tcg \
    -nodefaults -nic none -no-reboot -display none -monitor none -serial stdio \
    -kernel "$development/Image" -initrd "$tmp/ramdisk" | tr -d '\r' | tee "$tmp/output"
grep -Fq 'PASS Mapper5 import and shared RGBA readback 640x480 ' "$tmp/output"
[[ $(grep -Fc 'PASS Mapper5 import and shared RGBA readback 800x600 ' "$tmp/output") == 2 ]]
grep -Fxq 'PASS VKMS secondary reconnect with primary active' "$tmp/output"
grep -Fxq 'PASS VKMS two framebuffers, active modes, vblank and release' "$tmp/output"
grep -Fxq 'PASS guest graphics' "$tmp/output"
