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

cp -a -- "$tree" "$work/conflict"
ln -s /dev/null "$work/conflict/usr/libexec/uke-observe-fedora-root"
if bash "$prepare" "$work/conflict" > "$work/conflict.log" 2>&1; then exit 1; fi
grep -Fq 'Unexpected existing path usr/libexec/uke-observe-fedora-root' "$work/conflict.log"
cmp "$work/conflict/usr/libexec/uke-root-guard" "$tree/usr/libexec/uke-root-guard"
bash "$prepare" "$tree"
units=$tree/usr/lib/systemd/system
observer=uke-unified-fedora-root.service
[[ $(readlink "$units/initrd-root-fs.target.wants/$observer") == "../$observer" ]]
grep -Fxq 'Requires=uke-root-guard.service sysroot.mount' "$units/$observer"
grep -Fxq 'Before=initrd-root-fs.target initrd-switch-root.target' "$units/$observer"
test -x "$tree/usr/libexec/uke-observe-fedora-root"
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

# Reproduce the initramfs paths without accessing a physical block device.
mkdir "$work/report" "$work/observation-bin"
sed -e "s|/proc/cmdline|$tree/proc/cmdline|g" -e "s|/proc/bootconfig|$tree/proc/bootconfig|g" \
    -e "s|/\.uke-boot-selection|$record|g" -e "s|/run/initramfs|$work/report|g" \
    "$tree/usr/libexec/uke-observe-fedora-root" > "$work/observe.sh"
cat > "$work/observation-bin/stat" <<'SH'
#!/bin/sh
if [ "$*" = '-Lc %F:%t:%T -- /dev/disk/by-partlabel/linux' ]; then
    printf '%s\n' "$TEST_DEVICE"
else
    exec /usr/bin/stat "$@"
fi
SH
cat > "$work/observation-bin/findmnt" <<'SH'
#!/bin/sh
[ "$*" = '--kernel --mountpoint /sysroot --noheadings --raw --output MAJ:MIN,FSROOT,FSTYPE' ] || exit 1
printf '%s\n' "$TEST_MOUNT"
SH
chmod 755 "$work/observation-bin/"*
export TEST_DEVICE='block special file:8:21' TEST_MOUNT='8:33 / ext4'
report=$work/report/uke-fedora-root
observe() {
    PATH="$work/observation-bin:$PATH" unshare --user --map-root-user sh -eu "$work/observe.sh"
}
expect_report() {
    observe
    [[ $(stat -c '%a:%h' "$report") == 600:1 ]]
    { cat "$work/good-record"; printf 'root_filesystem=ext4\nroot_device=8:33\nslot_suffix=%s\n' "$1"; } > "$work/expected"
    cmp "$work/expected" "$report"
    if observe; then echo 'Replaced an existing boot record' >&2; exit 1; fi
    cmp "$work/expected" "$report"
    rm "$report"
}
refuse_report() {
    if observe; then echo "Accepted invalid observation $1" >&2; exit 1; fi
    [[ -z $(ls -A "$work/report") ]]
}
expect_report _a
printf 'androidboot.slot_suffix = "_a"\n' > "$tree/proc/bootconfig"
expect_report _a
TEST_DEVICE='regular file:8:21' refuse_report type
TEST_DEVICE='block special file:0:21' refuse_report major
TEST_MOUNT='8:32 / ext4' refuse_report identity
TEST_MOUNT='8:33 /home ext4' refuse_report subdirectory
TEST_MOUNT='8:33 / f2fs' refuse_report filesystem
printf 'androidboot.slot_suffix = "_b"\n' > "$tree/proc/bootconfig"
refuse_report conflict
printf 'rdinit=/init senemos.boot=unified-v1\n' > "$tree/proc/cmdline"
expect_report _b
printf 'androidboot.slot_suffix = "_b"\n' >> "$tree/proc/bootconfig"
refuse_report duplicate
rm "$tree/proc/bootconfig"
refuse_report missing
cp "$work/good-cmdline" "$tree/proc/cmdline"
chmod 644 "$record"
refuse_report mode
rm "$record"
ln -s "$work/good-record" "$record"
refuse_report symlink
echo 'Verified the Fedora root report and slot selection.'
printf 'Fedora generator and dedicated-root admission passed.\n'
