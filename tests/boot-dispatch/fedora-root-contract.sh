#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Replay the unified Fedora layer against the approved legacy initramfs.
set -Eeuo pipefail
export LC_ALL=C

[[ $# == 2 ]] || { echo "Usage: ${0##*/} ACCEPTED_INITRAMFS_GZIP NEW_OUTPUT_DIRECTORY" >&2; exit 2; }
repo=$(cd -- "$(dirname -- "$0")/../.." && pwd)
archive=$(realpath -e -- "$1")
work=$(realpath -m -- "$2")
mkdir -m 700 -- "$work"
tree=$work/fedora
mkdir -- "$tree"
(
    cd -- "$tree"
    gzip -dc -- "$archive" | cpio -idm --quiet --no-absolute-filenames --no-preserve-owner \
        'etc/cmdline*' 'etc/systemd' 'usr/lib/systemd/system/*uke-root-guard*' \
        'usr/lib/systemd/system/uke-userdata-grow.service' 'usr/lib/systemd/system/systemd-fsck@.service' \
        'usr/lib/systemd/system/sysroot.mount.requires/*' 'usr/libexec/uke-root-guard' \
        'usr/lib/systemd/system-generators/dracut-rootfs-generator' \
        'usr/lib/dracut-lib.sh' 'usr/lib/dracut-dev-lib.sh'
)
prepare=$repo/boot/initramfs/dracut/unified/prepare-fedora.sh
cp -a -- "$tree" "$work/drifted"
printf '\n' >> "$work/drifted/usr/libexec/uke-root-guard"
if bash "$prepare" "$work/drifted" > "$work/drifted.log" 2>&1; then
    echo 'Accepted a changed physical root guard' >&2
    exit 1
fi
test -L "$work/drifted/usr/lib/systemd/system/sysroot.mount.requires/uke-userdata-grow.service"

bash "$prepare" "$tree"
units=$tree/usr/lib/systemd/system
orders=$units/systemd-fsck@.service.d/40-uke-root-admission.conf
grep -Fxq 'Requires=uke-root-guard.service' "$orders"
grep -Fxq 'After=uke-root-guard.service' "$orders"
grep -Fxq 'Before=sysroot.mount' "$units/uke-root-guard.service"
[[ $(readlink -- "$units/sysroot.mount.requires/uke-root-guard.service") == ../uke-root-guard.service ]]
[[ ! -e $units/uke-root-guard.service.d && ! -L $units/sysroot.mount.requires/uke-userdata-grow.service ]]
for generator in systemd-fstab-generator systemd-gpt-auto-generator systemd-hibernate-resume-generator; do
    [[ $(readlink -- "$tree/etc/systemd/system-generators/$generator") == /dev/null ]]
done

mkdir -p -- "$tree"/{proc,run/initramfs/cmdline.d} "$work/bin"
mkdir -- "$work"/{no-root,generated}
printf 'rdinit=/init senemos.boot=unified-v1 androidboot.slot_suffix=_a\n' > "$tree/proc/cmdline"

dracut_dir=$(pkg-config --variable=dracutdir dracut)
ln -s -- "${dracut_dir:-/usr/lib/dracut}/dracut-util" "$work/bin/dracut-getarg"
test -x "$work/bin/dracut-getarg"
sed -e "s|/lib/dracut-dev-lib.sh|$tree/usr/lib/dracut-dev-lib.sh|g" \
    -e "s|/etc/cmdline|$tree/etc/cmdline|g" -e "s|/proc/cmdline|$tree/proc/cmdline|g" \
    -e "s|/run/initramfs/cmdline.d|$tree/run/initramfs/cmdline.d|g" \
    "$tree/usr/lib/dracut-lib.sh" > "$work/dracut-lib.sh"
sed "s|/proc/cmdline|$tree/proc/cmdline|g" "$tree/usr/lib/systemd/system-generators/dracut-rootfs-generator" \
    > "$work/dracut-rootfs-generator"
run_generator() {
    PREFIX=fixture PATH="$work/bin:$PATH" bash -c '. "$1"; . "$2" "$3"' dracut-generator \
        "$work/dracut-lib.sh" "$work/dracut-rootfs-generator" "$1"
}
run_generator "$work/no-root"
test ! -e "$work/no-root/sysroot.mount"

root_args=$tree/etc/cmdline.d/85-uke-unified-root.conf
record=$tree/.uke-boot-selection
umask 077
printf 'root=PARTLABEL=linux rootfstype=ext4 rootflags=rw\n' > "$root_args"
printf 'schema_version=1\ntarget_os=linux\nlinux_root_profile=linux\nsource=default\nrelease_id=%s\n' \
    "$(uname -r)" > "$record"
run_generator "$work/generated"
for line in 'What=/dev/disk/by-partlabel/linux' 'Type=ext4' 'Options=rw' \
    'Requires=systemd-fsck@dev-disk-by\x2dpartlabel-linux.service'; do
    grep -Fxq -- "$line" "$work/generated/sysroot.mount"
done

# Exercise the installed guard through the point where it hands off to the
# inherited physical partition checks. Use only fixture files for /proc
# and the handoff, so a failing case cannot probe the host hardware.
sed -n '/^reject_selection()/,/^partlabel=linux$/p' "$tree/usr/libexec/uke-root-guard" |
    sed -e "s|/proc/cmdline|$tree/proc/cmdline|g" -e "s|/\.uke-boot-selection|$record|g" \
        -e "s|/etc/cmdline.d/85-uke-unified-root.conf|$root_args|g" > "$work/admission.sh"
printf 'test "$partlabel" = linux\n' >> "$work/admission.sh"
run_admission() {
    unshare --user --map-root-user sh -eu "$work/admission.sh"
}
run_admission
cp -a -- "$record" "$work/good-record"
cp -a -- "$root_args" "$work/good-root"
cp -a -- "$tree/proc/cmdline" "$work/good-cmdline"
reject() {
    local name=$1 diagnostic=$2
    if run_admission > "$work/$name.log" 2>&1; then
        echo "Accepted $name" >&2
        return 1
    fi
    grep -Fq -- "$diagnostic" "$work/$name.log"
    rm -- "$record" "$root_args" "$tree/proc/cmdline"
    cp -a -- "$work/good-record" "$record"
    cp -a -- "$work/good-root" "$root_args"
    cp -a -- "$work/good-cmdline" "$tree/proc/cmdline"
}
printf 'rdinit=/init senemos.boot=unified-v1 root=PARTLABEL=userdata\n' > "$tree/proc/cmdline"
reject kernel-userdata 'conflicting boot or storage argument'
printf 'rdinit=/init senemos.boot=unified-v1 senemos.boot=unified-v1\n' > "$tree/proc/cmdline"
reject duplicate-marker 'missing or ambiguous unified boot contract'
printf 'rdinit=/init senemos.boot=unified-v1 resume=/dev/anything\n' > "$tree/proc/cmdline"
reject kernel-resume 'conflicting boot or storage argument'
sed 's/^target_os=linux$/target_os=android/' "$work/good-record" > "$record"
reject android-record 'selection record does not match dedicated Linux root'
sed 's/^release_id=.*/release_id=old/' "$work/good-record" > "$record"
reject stale-record 'selection record does not match dedicated Linux root'
printf 'root=PARTLABEL=userdata rootfstype=ext4 rootflags=rw\n' > "$root_args"
reject dracut-userdata 'dracut root configuration does not match selection'
ln -sfn -- "$work/good-record" "$record"
reject symlink-record 'invalid handoff file ownership or mode'
chmod 0644 "$record"
reject loose-record 'invalid handoff file ownership or mode'
printf 'Fedora generator and dedicated-root admission passed.\n'
