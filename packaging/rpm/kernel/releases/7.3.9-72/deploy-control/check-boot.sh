#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Inspect signed boot images as data only. Never run a program from the initramfs.
set -Eeuo pipefail
export LC_ALL=C
here=$(dirname "$(realpath -e "$0")")
inspect=$here/inspect-embedded-initramfs.sh
if [[ ! -f $inspect ]]; then inspect=$here/../../../../tools/build/inspect-embedded-initramfs.sh; fi
krel=$1
# Each provisioning kernel has its own link layout. Locate the aligned
# Linux __initramfs_size following the archive and require the signed hash.
provision_archive() {
    local image=$1 output=$2 end start count expected
    end=$((4096 + $(od -An -tu4 -j8 -N4 "$image")))
    (( end > 4096 && end <= $(stat -c %s "$image") ))
    expected=$(jq -er .initramfs_sha256 "${image%.img}.json")
    mkdir "$output"
    printf '\037\213\010\000\000\000\000\000\002\003' >"$output/header"
    grep -Faob -f "$output/header" "$image" | cut -d: -f1 >"$output/offsets"
    [[ $(wc -l <"$output/offsets") -le 64 ]]
    while read -r start; do
        (( start > 4096 && start < end )) || continue
        # The length word is little endian and 8-byte aligned.
        local skip=$(((start + 7) / 8 * 8))
        od -An -v -tu8 -w64 -j "$skip" -N "$((end - skip))" "$image" |
            awk -v n="$((skip-start))" '{for(i=1;i<=NF;i++){if($i>0 && $i<=n && n-$i<8)print $i; n+=8}}' >"$output/lengths"
        while read -r count; do
            dd if="$image" of="$output/part" bs=1M iflag=skip_bytes,count_bytes skip="$start" count="$count" status=none
            if [[ $(sha256sum <"$output/part" | cut -d' ' -f1) == "$expected" ]]; then
                [[ ! -e $output/initramfs.cpio.gz ]]
                mv "$output/part" "$output/initramfs.cpio.gz"
            fi
        done <"$output/lengths"
    done <"$output/offsets"
    [[ -s $output/initramfs.cpio.gz ]]
}
mod=root/usr/lib/modules/$krel
bundle=root/usr/lib/senemos/kernel-updates/$krel
proof=root/usr/share/senemos/uke/$krel/unified
bash "$inspect" "$bundle/linux.img" --receipt "$bundle/shared-signing-input/unified-boot-manifest.json" shared
if grep -Eq "/hid-nanosic-uke[.]ko([.][[:alnum:]]+)?$" shared/initramfs-inventory.txt; then
    echo "Pogo must bind after device-local firmware preparation" >&2; exit 1
fi
bash "$inspect" "$proof/senemos-uke-unified.boot.img" --receipt "$proof/unified-boot-manifest.json" proof
raw=$(sha256sum <"$mod/vmlinuz" | cut -d' ' -f1)
jq -e --arg sha "$raw" '.kernel_sha256==$sha and .external_ramdisk_bytes==0' shared/receipt.json >/dev/null
for img in "$bundle/userdata.img" "$bundle"/provisioning-images/provision-{capture,write}.img; do
    name=${img##*/}
    if [[ $name == userdata.img ]]; then
        bash "$inspect" "$img" "$mod/System.map" "$name"
        jq -e --arg sha "$raw" '.kernel_sha256==$sha and .external_ramdisk_bytes==0' "$name/receipt.json" >/dev/null
        cmp shared/initramfs.cpio.gz "$name/initramfs.cpio.gz"
    else
        provision_archive "$img" "$name"
        sha=$(sha256sum <"$img" | cut -d" " -f1)
        jq -e --arg sha "$sha" --arg r "$krel" '.release==$r and .sha256==$sha' "${img%.img}.json" >/dev/null
    fi
done
for os in linux android; do
    gzip -dc proof/initramfs.cpio.gz | cpio --quiet -i --to-stdout ".uke-dispatch/$os.cpio.gz" > "$os.gz"
    sha=$(sha256sum <"$os.gz" | cut -d' ' -f1)
    jq -e --arg os "$os" --arg sha "$sha" '
        [.payloads[]|select(.target_os==$os and .sha256==$sha)] | length==1
    ' "$proof/unified-boot-manifest.json" >/dev/null
done
gzip -dc shared/initramfs.cpio.gz | cpio --quiet -i --to-stdout usr/lib/uke-shared-android/first-stage.cpio.gz >first-stage.gz
gzip -dc shared/initramfs.cpio.gz | cpio --quiet -i --to-stdout usr/libexec/uke-boot-selector | cmp - "$mod/uke-boot-selector"
for archive in shared/initramfs.cpio.gz proof/initramfs.cpio.gz provision-{capture,write}.img/initramfs.cpio.gz \
    linux.gz android.gz first-stage.gz; do
    gzip -dc "$archive" | cpio --quiet -it >names
    [[ -s names ]]
    if grep -Ei '(^|/)([^/]*[.]py[coz]?|libpython[^/]*|python[0-9.]*|pypy[^/]*)$' names; then exit 1; fi
done
echo "Verified boot images and embedded archives for $krel"
