#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 4 ]] || {
    echo "Usage: ${0##*/} GEN_INIT_CPIO INSPECTOR ARM64_STATIC_INIT NEW_OUTPUT" >&2
    exit 2
}
repo=$(cd -- "$(dirname -- "$0")/../.." && pwd)
generator=$(realpath -e -- "$1")
inspector=$(realpath -e -- "$2")
init=$(realpath -e -- "$3")
work=$(realpath -m -- "$4")
mkdir -m700 -- "$work"
cd -- "$work"
ln -s -- "$init" init
cat > generic.list <<'EOF'
file /init init 0750 0 0
dir /first_stage_ramdisk 0755 0 0
EOF
"$generator" -t 0 generic.list > generic.raw
# Give the generic init record a separate device number, as in an Android mkbootfs ramdisk.
printf 00000000 | dd of=generic.raw bs=1 seek=62 conv=notrunc status=none
gzip -n < generic.raw > generic.cpio.gz
generic_hash=$(sha256sum < generic.cpio.gz)

for partition in system vendor product; do
    printf '%s /%s ext4 ro wait,logical,slotselect,first_stage_mount,avb\n' "$partition" "$partition"
done > fstab
fstab_hash=$(sha256sum < fstab)
release=7.3.7-1-unstable
modules=ramdisk/lib/modules/$release
mkdir -p -- "$modules/kernel/drivers/md"
module=kernel/drivers/md/dm-test.ko
printf 'test module contents\n' > "$modules/$module"
printf '%s\n' "$module" > "$modules/modules.load"
printf '%s:\n' "$module" > "$modules/modules.dep"
(cd ramdisk; find lib -type f -print0 | sort -z | xargs -0 sha256sum) > ramdisk.sha256

assemble() {
    bash "$repo/boot/initramfs/android/assemble-first-stage.sh" "$generator" "$inspector" \
        generic.cpio.gz "${generic_hash%% *}" fstab "$2" . "$release" "$1"
}
assemble a "${fstab_hash%% *}"
assemble b "${fstab_hash%% *}"
cmp a/first-stage.cpio.gz b/first-stage.cpio.gz
cmp a/android-ramdisk.json b/android-ramdisk.json
gzip -dc a/first-stage.cpio.gz > combined.cpio
cpio -i --quiet --to-stdout init < combined.cpio | cmp - "$init"
cpio -i --quiet --to-stdout "${modules#ramdisk/}/$module" < combined.cpio | cmp - "$modules/$module"

if assemble wrong-fstab "${generic_hash%% *}" > wrong-fstab.log 2>&1; then exit 1; fi
printf 'unexpected module\n' >> "$modules/modules.load"
if assemble wrong-modules "${fstab_hash%% *}" > wrong-modules.log 2>&1; then exit 1; fi
[[ ! -e wrong-fstab && ! -e wrong-modules ]]
