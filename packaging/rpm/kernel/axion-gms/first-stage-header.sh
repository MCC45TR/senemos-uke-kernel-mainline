#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Emit the existing static boot verifier's module set from the linked payload.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 4 ]] || { echo "Usage: $0 PROFILE ANDROID_RECEIPT FIRST_STAGE_GZ RELEASE" >&2; exit 2; }
profile=$(realpath -e -- "$1")
json=$(realpath -e -- "$2")
archive=$(realpath -e -- "$3")
release=$4
[[ $release =~ ^[0-9]+[.][0-9]+[.][0-9]+-[1-9][0-9]*-unstable$ ]]
temp=$(mktemp -d)
trap 'find "$temp" -depth -delete' EXIT
cd "$temp"
digest() { sha256sum < "$1" | cut -d ' ' -f1; }
jq -se --arg release "$release" --arg sha "$(digest "$archive")" \
    --argjson bytes "$(stat -c %s "$archive")" --slurpfile lock "$profile" '
    length==1 and ($lock|length)==1 and ($lock[0] as $p | .[0] |
        .schema_version==1 and .role=="combined" and .architecture=="aarch64" and
        .profile_id=="axionos-2.9-20261208-gms-uke" and .profile_id==$p.profile_id and
        .fastboot_sha256==$p.fastboot_sha256 and (has("ota_sha256")|not) and
        .release_id==$release and .compressed_bytes==$bytes and .payload_sha256==$sha and
        .archive_bytes>0 and .archive_bytes<=134217728 and
        .donor_fstab_sha256==$p.files["fstab.qcom"] and .fstab_sha256==$p.system_chain_fstab_sha256 and
        .storage_admission=="uke-separate-fedora-v1" and .persist_block_readonly==true and
        .metadata_encryption=="wrappedkey_v0" and .tee_driver=="qcomtee" and
        .snapshot_backend=="dm-snapshot" and .usb_udc==$p.usb.udc and
        .memory_modules==$p.memory_modules and .firmware_filesystem_modules==$p.firmware_filesystem_modules and
        .android_runtime_modules==$p.android_runtime_modules)
' "$json" >/dev/null
gzip -dc -- "$archive" | head -c 134217729 > first.cpio
[[ $(stat -c %s first.cpio) == "$(jq -er .archive_bytes "$json")" ]]
cpio --quiet -it < first.cpio > files
cpio --quiet -i --to-stdout first_stage_ramdisk/fstab.qcom < first.cpio > fstab
[[ $(digest fstab) == "$(jq -er .fstab_sha256 "$json")" ]]
prefix=lib/modules/$release
cpio --quiet -i --to-stdout "$prefix/modules.load" < first.cpio > load
# Preserve load order, including the pinned firmware, USB, memory and GMS groups.
jq -er '(.firmware_filesystem_modules[],.usb.early_modules[],.memory_modules[],.android_runtime_modules[])
    | sub("[.]zst$";"")' "$profile" > required
tail -n +10 load | cmp - required
awk -F/ '
    !/^kernel\/[A-Za-z0-9_.\/-]+[.]ko$/ || /\/\.\.?\/|\/\// {exit 1}
    {n=$NF; sub(/[.]ko$/, "", n); gsub(/-/, "_", n); print n}
' load > names
jq -er '.first_stage_module_names[]' "$json" | cmp - names
sed "s|^|$prefix/|" load | sort > listed
grep -E '[.]ko([.](gz|xz|zst))?$' files | sort | cmp - listed
jq -er --arg release "$release" '
    .first_stage_module_names as $names |
    select(($names|length)<=64 and ($names|unique|length)==($names|length) and
        $names[0:9]==["dm_mod","dm_bufio","dm_verity","dm_snapshot","dm_default_key",
          "phy_qcom_qmp_ufs","qcom_ice","ufs_qcom","qcomtee"] and
        (["erofs","fuse","system_heap","zram","qcom_stats","snd_rawmidi","usb_f_midi"]-$names)==[] and
        all($names[];test("^[A-Za-z0-9_]{1,55}$"))) |
    "#include <array>\n#include <string_view>\n" +
    "constexpr std::string_view expected_release = \($release | @json);\n" +
    "constexpr std::array<std::string_view, \($names|length)> expected_modules{\n" +
    ($names | map(@json) | join(",\n")) + "\n};"
' "$json"
