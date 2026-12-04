#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Adapt the final staged Fedora ramdisk before the unified cpio is written.
set -Eeuo pipefail
export LC_ALL=C

[[ $# == 1 ]] || { echo "Usage: ${0##*/} STAGED_FEDORA_ROOT" >&2; exit 2; }
here=$(cd -- "$(dirname -- "$0")" && pwd)
root=$(realpath -e -- "$1")
[[ -d $root && $root != / ]]
cd -- "$root"

for directory in etc/cmdline.d etc/systemd usr/libexec usr/lib/systemd/system \
    usr/lib/systemd/system/sysroot.mount.requires usr/lib/systemd/system/uke-root-guard.service.d; do
    [[ $(realpath -m -- "$directory") == "$root/$directory" ]]
done
for file in usr/libexec/uke-root-guard usr/lib/systemd/system/uke-root-guard.service \
    usr/lib/systemd/system/uke-root-guard.service.d/60-uke-super.conf \
    usr/lib/systemd/system/uke-userdata-grow.service usr/lib/systemd/system/systemd-fsck@.service \
    etc/cmdline.d/10-default.conf; do
    [[ -f $file && ! -L $file ]]
done
sha256sum -c --strict --quiet <<'EOF'
ec0fdd320d0cd640bab04a6f2e307db48814d7456e8b6fe6c52291684b8c586f  usr/libexec/uke-root-guard
f5cfc874f76963518588ecdd7bf3ba85b389b5c07fc4d43ae4d82ffddda68903  usr/lib/systemd/system/uke-root-guard.service
f2a73b0d9df3f9be06854305abccc7a1f63f7055c98b554ec4bb993a9f645afb  usr/lib/systemd/system/uke-root-guard.service.d/60-uke-super.conf
650a6db2a3ea31bae3c8f07fe190df46d6fef97b9006b3b7b7203d9ad620f483  usr/lib/systemd/system/uke-userdata-grow.service
9ef981741e917bea7440efccf8e1f6dc2caafa47c5b4e062c877b31b379d85d1  usr/lib/systemd/system/systemd-fsck@.service
9cde509a2e56c67e3d8751b87a69e4672416e1f66573036074bae7564446e2c3  etc/cmdline.d/10-default.conf
EOF

units=usr/lib/systemd/system
fsck_order=$units/systemd-fsck@.service.d
generator_masks=etc/systemd/system-generators
[[ $(readlink -- "$units/sysroot.mount.requires/uke-root-guard.service") == ../uke-root-guard.service ]]
[[ $(readlink -- "$units/sysroot.mount.requires/uke-userdata-grow.service") == ../uke-userdata-grow.service ]]
[[ $(find "$units/uke-root-guard.service.d" -mindepth 1 -maxdepth 1 -printf '%f\n') == 60-uke-super.conf ]]
[[ $(find etc/cmdline.d -mindepth 1 -maxdepth 1 -printf '%f\n') == 10-default.conf ]]
for path in etc/cmdline etc/fstab etc/crypttab "$fsck_order" "$generator_masks"; do
    [[ ! -e $path && ! -L $path ]]
done

# GNU patch's explicit input and output keep preparation independent of the
# current Git worktree. The original remains available until the postimage
# and the other inputs have passed verification.
patched=$(mktemp -- "$root/.unified-root-guard.XXXXXXXX")
trap 'rm -f -- "$patched"' EXIT
patch -s -o "$patched" usr/libexec/uke-root-guard "$here/root-guard.patch"
printf '%s  %s\n' 3510ffee70b222f06e9ce559463b57c760a78c8526a8002c5113edc8ac6f74db "$patched" |
    sha256sum -c --strict --quiet
sh -n "$patched"
chmod 0755 "$patched"
mv -T -- "$patched" usr/libexec/uke-root-guard
trap - EXIT

rm -- "$units/uke-root-guard.service.d/60-uke-super.conf" \
    "$units/sysroot.mount.requires/uke-userdata-grow.service"
rmdir -- "$units/uke-root-guard.service.d"
install -Dm644 "$here/40-uke-root-admission.conf" "$fsck_order/40-uke-root-admission.conf"
mkdir -- "$generator_masks"
for generator in systemd-fstab-generator systemd-gpt-auto-generator systemd-hibernate-resume-generator; do
    ln -s -- /dev/null "$generator_masks/$generator"
done
