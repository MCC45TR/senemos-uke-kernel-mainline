#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Sign offline AVB metadata for the pinned AxionOS shared boot proof.
set -Eeuo pipefail
export LC_ALL=C
umask 077
recovery_input=
if [[ ${1:-} == --recovery-leaf ]]; then
    (( $# >= 3 ))
    [[ -d $2 && ! -L $2 && $3 =~ ^[0-9a-f]{64}$ ]]
    recovery_input=$(realpath -e -- "$2")
    recovery_receipt_sha256=$3
    shift 3
fi
lab_adb_input=
if [[ ${1:-} == --lab-adb-product ]]; then
    (( $# >= 3 ))
    [[ -d $2 && ! -L $2 && $3 =~ ^[0-9a-f]{64}$ ]]
    lab_adb_input=$(realpath -e -- "$2")
    lab_adb_receipt_sha256=$3
    shift 3
fi
p3_ota_input=
if [[ ${1:-} == --p3-ota-isolation ]]; then
    (( $# >= 3 ))
    [[ -d $2 && ! -L $2 && $3 =~ ^[0-9a-f]{64}$ ]]
    p3_ota_input=$(realpath -e -- "$2")
    p3_ota_receipt_sha256=$3
    shift 3
fi
[[ $# == 5 || $# == 7 ]] || {
    echo "Usage: ${0##*/} [--recovery-leaf LEAF_DIR RECEIPT_SHA256] [--lab-adb-product PRODUCT_DIR RECEIPT_SHA256] [--p3-ota-isolation SYSTEM_EXT_DIR RECEIPT_SHA256] AVBTOOL UNIFIED_PROOF AXION_AUXILIARY_IMAGES SIGNING_KEY NEW_OUTPUT [AXION_LOGICAL_IMAGES VERITYSETUP]" >&2
    exit 2
}
tool=$(realpath -e -- "$1")
proof=$(realpath -e -- "$2")
auxiliary=$(realpath -e -- "$3")
key=$(realpath -e -- "$4")
output=$(realpath -m -- "$5")
[[ -x $tool && -f $key && ! -e $output && ! -L $output ]]
logical=
if [[ $# == 7 ]]; then
    logical=$(realpath -e -- "$6")
    verity=$(realpath -e -- "$7")
    [[ -d $logical && -x $verity ]]
fi
here=$(cd -- "$(dirname -- "$0")" && pwd)
lock=$here/../initramfs/android/axion-uke-20261123.json
profile=$(jq -er '.profile_id' "$lock")
ota=$(jq -er '.ota_sha256' "$lock")
snapshot_backend=$(jq -er '.snapshot_backend' "$lock")
metadata_encryption=$(jq -er '.metadata_encryption' "$lock")
tee_driver=$(jq -er '.tee_driver' "$lock")
manifest=$proof/unified-boot-manifest.json
boot=$proof/senemos-uke-unified.boot.img
release=$(jq -er '.release_id | select(test("^[0-9]+\\.[0-9]+\\.[0-9]+-[1-9][0-9]*-unstable$"))' "$manifest")
boot_hash=$(jq -er --arg profile "$profile" --arg ota "$ota" --arg snapshot_backend "$snapshot_backend" \
    --arg metadata_encryption "$metadata_encryption" --arg tee_driver "$tee_driver" '
    select(.schema_version == 1 and .architecture == "aarch64" and .proof_only == true and
           .payloads[1].profile_id == $profile and .android_bootstrap.ota_sha256 == $ota and
           .android_bootstrap.storage_admission == "uke-separate-fedora-v1" and
           .android_bootstrap.snapshot_backend == $snapshot_backend and
           .android_bootstrap.metadata_encryption == $metadata_encryption and
           .android_bootstrap.tee_driver == $tee_driver and
           .boot.boot_bytes == 100663296 and .boot.external_ramdisk_bytes == 0)
    | .boot.boot_sha256 | select(test("^[0-9a-f]{64}$"))
' "$manifest")
work=$(mktemp -d "${output}.work.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
boot_usb=$(jq -er '.android_bootstrap | if has("usb_udc") then .usb_udc else "" end | select(type == "string")' "$manifest")
boot_modules=$(jq -er '.android_bootstrap | if has("boot_modules_helper_sha256") then
    .boot_modules_helper_sha256 | select(test("^[a-f0-9]{64}$")) else "" end' "$manifest")
logical_manifest=
if [[ -n $logical && -f $logical/logical-images.json ]]; then
    logical_manifest=$logical/logical-images.json
    [[ ! -L $logical_manifest ]]
    if ! jq -e --arg ota "$ota" --arg usb "$boot_usb" '
        .schema_version == 1 and .ota_sha256 == $ota and
        ((if has("usb_udc") then .usb_udc else "" end) == $usb)
    ' "$logical_manifest" >/dev/null; then
        echo "AxionOS logical image receipt does not match the boot USB profile" >&2
        exit 1
    fi
fi
system_companion=null
if [[ -n $logical_manifest ]] && jq -e 'has("system_companion")' "$logical_manifest" >/dev/null; then
    system_companion=$(jq -ec --arg release "$release" --arg boot "$boot_hash" '
        .images["system.img"].sha256 as $image_hash |
        has("init_rpm") as $has_rpm |
        .init_rpm as $rpm |
        .system_companion | select(.release_id == $release and .boot_sha256 == $boot and
            .system_sha256 == $image_hash and
            all(.system_sha256, .init_sha256; test("^[a-f0-9]{64}$"))) |
        {release_id, boot_sha256, system_sha256, init_sha256} |
        if $has_rpm then
            .init_sha256 as $init |
            ($rpm | select(.schema_version == 1 and .init_sha256 == $init and
                (.nevra | test("^uke-axion-init-[0-9]+\\.[0-9]+\\.[0-9]+-1\\.fc[0-9]+\\.aarch64$")) and
                (.signing_key_fingerprint | test("^[0-9a-f]{40}$")) and
                all(.rpm_sha256, .platform_manifest_sha256; test("^[0-9a-f]{64}$")))) as $init_rpm |
            . + {$init_rpm}
        else . end
    ' "$logical_manifest")
elif [[ -n $logical && ( -e $logical/system.img || -L $logical/system.img ) ]] ||
     { [[ -n $logical_manifest ]] && jq -e 'has("init_rpm") or (.images | has("system.img"))' "$logical_manifest" >/dev/null; }; then
    echo 'A rebuilt AxionOS system image requires its release-bound boot and init receipt' >&2
    exit 1
fi
if [[ -n $lab_adb_input && $system_companion == null ]]; then
    echo 'An AxionOS lab ADB product requires the matching system companion' >&2
    exit 1
fi
if [[ -n $p3_ota_input && $system_companion == null ]]; then
    echo 'AxionOS P3 OTA isolation requires the matching system companion' >&2
    exit 1
fi
if [[ -n $boot_modules ]]; then
    if [[ -z $logical_manifest ]] || ! jq -e --arg release "$release" --arg boot "$boot_hash" \
        --arg helper "$boot_modules" '
        .boot_modules | .release_id == $release and .boot_sha256 == $boot and .helper_sha256 == $helper and
        .ready_property == "vendor.senemos.boot_modules.ready"
    ' "$logical_manifest" >/dev/null; then
        echo 'AxionOS requires vendor boot modules from the matching signed core RPM' >&2
        exit 1
    fi
    [[ -f $logical/vendor.img && ! -L $logical/vendor.img ]]
    debugfs -R "dump /bin/vendor_modprobe.sh $work/axion-boot-modules" "$logical/vendor.img"
    printf '%s  %s\n' "$boot_modules" "$work/axion-boot-modules" | sha256sum --check --strict --quiet
elif [[ -n $logical_manifest ]] && jq -e 'has("boot_modules")' "$logical_manifest" >/dev/null; then
    echo 'AxionOS vendor boot modules require their matching shared boot image' >&2
    exit 1
fi
if [[ -n $boot_usb ]]; then
    [[ $boot_usb == "$(jq -er '.usb.udc' "$lock")" && -n $logical_manifest ]] || {
        echo "AxionOS USB boot profile requires the matching logical images" >&2
        exit 1
    }
    if ! persist_fstab_hash=$(jq -er '
        .persist_mount | select(.path=="/mnt/vendor/persist" and .readonly==true and
            .journal_replay==false and .fsck==false)
        | .fstab_sha256 | select(test("^[0-9a-f]{64}$"))
    ' "$logical_manifest"); then
        echo 'AxionOS requires an image with the read-only persist mount' >&2
        exit 1
    fi
    [[ -f $logical/vendor.img && ! -L $logical/vendor.img ]]
    vendor_fstab=$work/axion-vendor.fstab
    debugfs -R 'cat /etc/fstab.qcom' "$logical/vendor.img" > "$vendor_fstab"
    printf '%s  %s\n' "$persist_fstab_hash" "$vendor_fstab" | sha256sum --check --strict --quiet
    awk '
        $1 == "/dev/block/bootdevice/by-name/persist" || $2 == "/mnt/vendor/persist" {
            if ($1 != "/dev/block/bootdevice/by-name/persist" || $2 != "/mnt/vendor/persist" ||
                $3 != "ext4" || $4 != "ro,noload,noatime,nosuid,nodev,barrier=1" ||
                $5 != "wait" || NF != 5 || ++matches != 1) exit 1
        }
        END { if (matches != 1) exit 1 }
    ' "$vendor_fstab"
fi
metadata_key_init=null
if [[ -n $p3_ota_input ]] ||
   { [[ -n $logical_manifest ]] && jq -e 'has("metadata_key_init")' "$logical_manifest" >/dev/null; }; then
    if [[ -z $logical_manifest ]] || ! metadata_key_init=$(jq -ec '
        .metadata_key_init | select(.delete_all_keys == false and
            (.vendor_build_prop_sha256 | test("^[0-9a-f]{64}$"))) |
        {delete_all_keys, vendor_build_prop_sha256}
    ' "$logical_manifest"); then
        echo 'AxionOS requires a vendor receipt that preserves existing KeyMint keys' >&2
        exit 1
    fi
    [[ -f $logical/vendor.img && ! -L $logical/vendor.img ]]
    vendor_props=$work/axion-vendor-build.prop
    debugfs -R 'cat /build.prop' "$logical/vendor.img" > "$vendor_props"
    vendor_props_hash=$(jq -er '.vendor_build_prop_sha256' <<< "$metadata_key_init")
    printf '%s  %s\n' "$vendor_props_hash" "$vendor_props" | sha256sum --check --strict --quiet
    if ! awk '
        /^[[:space:]]*ro\.crypto\.metadata_init_delete_all_keys\.enabled[[:space:]]*=/ {
            if ($0 != "ro.crypto.metadata_init_delete_all_keys.enabled=false" || ++matches != 1) exit 1
        }
        END { if (matches != 1) exit 1 }
    ' "$vendor_props"; then
        echo 'AxionOS vendor properties do not preserve existing KeyMint keys' >&2
        exit 1
    fi
fi
[[ $(stat -c %s -- "$boot") == 100663296 ]]
grep -Fxq 'CONFIG_DM_VERITY_FEC=y' "$proof/.config"
grep -Fxq 'CONFIG_DM_SNAPSHOT=m' "$proof/.config"
grep -Fxq 'CONFIG_DM_DEFAULT_KEY=m' "$proof/.config"
grep -Fxq 'CONFIG_QCOMTEE=m' "$proof/.config"
config_hash=$(jq -er '.config_sha256 | select(test("^[0-9a-f]{64}$"))' "$manifest")
inventory_hash=$(jq -er '.module_inventory_sha256 | select(test("^[0-9a-f]{64}$"))' "$manifest")
printf '%s  %s\n' "$config_hash" "$proof/.config" "$inventory_hash" "$proof/modules.sha256" |
    sha256sum -c --strict --quiet
printf '%s  %s\n' "$boot_hash" "$boot" | sha256sum -c --strict --quiet
for input in init_boot.img vendor_boot.img dtbo.img vbmeta.img vbmeta_system.img; do
    expected=$(jq -er --arg input "$input" '.files[$input] | select(test("^[0-9a-f]{64}$"))' "$lock")
    printf '%s  %s\n' "$expected" "$auxiliary/$input" | sha256sum -c --strict --quiet
done

mkdir -- "$work/product"
result=$work/product/vbmeta.img
"$tool" info_image --image "$auxiliary/vbmeta.img" > "$work/reference.txt"
grep -Eq '^Flags:[[:space:]]+3$' "$work/reference.txt"
rollback=$(sed -nE 's/^Rollback Index:[[:space:]]+([0-9]+)$/\1/p' "$work/reference.txt")
rollback_location=$(sed -nE 's/^Rollback Index Location:[[:space:]]+([0-9]+)$/\1/p' "$work/reference.txt")
[[ $rollback =~ ^[0-9]+$ && $rollback_location =~ ^[0-9]+$ ]]

descriptor_records() {
    awk -v names=",$1," -v select="$2" '
        function emit() { if (record && (index(names, "," partition ",") != 0) == select) print record }
        /^Descriptors:$/ { descriptors = 1; next }
        descriptors && /^    [^ ]/ { emit(); record = $0; partition = ""; next }
        descriptors && record {
            if ($1 == "Partition" && $2 == "Name:") partition = $3
            record = record "\034" $0
        }
        END { emit() }
    ' "$3" | sort
}

# A/B recovery uses one direct SHA-256 descriptor with slot suffixing enabled.
direct_recovery_fields() {
    local -a fields
    local size salt digest
    mapfile -t fields < <(descriptor_records recovery 1 "$1" | tr '\034' '\n')
    [[ ${#fields[@]} == 7 && ${fields[0]} == '    Hash descriptor:' ]]
    [[ ${fields[1]} =~ ^[[:space:]]+Image\ Size:[[:space:]]+([0-9]{1,9})\ bytes$ ]]
    size=${BASH_REMATCH[1]}
    [[ ${fields[2]} =~ ^[[:space:]]+Hash\ Algorithm:[[:space:]]+sha256$ &&
       ${fields[3]} =~ ^[[:space:]]+Partition\ Name:[[:space:]]+recovery$ &&
       ${fields[6]} =~ ^[[:space:]]+Flags:[[:space:]]+0$ ]]
    [[ ${fields[4]} =~ ^[[:space:]]+Salt:[[:space:]]+([0-9a-f]{64})$ ]]
    salt=${BASH_REMATCH[1]}
    [[ ${fields[5]} =~ ^[[:space:]]+Digest:[[:space:]]+([0-9a-f]{64})$ ]]
    digest=${BASH_REMATCH[1]}
    printf '%s\t%s\t%s\n' "$size" "$salt" "$digest"
}

prepare_recovery_leaf() {
    local receipt=$work/recovery-receipt.json stock_bytes recovery_bytes payload_bytes
    local kernel_source image_sha256 kernel_bytes ramdisk header_bytes maximum
    local descriptor_bytes descriptor_salt image_digest
    recovery_leaf=$work/product/recovery.img
    [[ -f $recovery_input/recovery.img && ! -L $recovery_input/recovery.img &&
       -f $recovery_input/receipt.json && ! -L $recovery_input/receipt.json &&
       $(stat -c %s -- "$recovery_input/receipt.json") -le 4096 ]]
    cp -- "$recovery_input/receipt.json" "$receipt"
    printf '%s  %s\n' "$recovery_receipt_sha256" "$receipt" | sha256sum -c --strict --quiet
    kernel_source=$(jq -er '.proof_source_commit | select(test("^[0-9a-f]{40}$"))' "$manifest")
    recovery_companion=$(jq -ec --arg release "$release" --arg source "$kernel_source" '
        select(.schema_version == 1 and .role == "recovery" and .avb_mode == "direct-hash-leaf" and
               .slot_avb_verified == false and .recovery_bytes == 104857600 and
               .kernel_release == $release and .kernel_source_commit == $source and
               all(.image_receipt_sha256, .image_sha256, .recovery_sha256; test("^[0-9a-f]{64}$")) and
               (.payload_bytes | type == "number" and . >= 8192 and . % 4096 == 0 and . < 104857600)) |
        {schema_version, role, avb_mode, slot_avb_verified, image_receipt_sha256, image_sha256,
         recovery_sha256, recovery_bytes, payload_bytes, kernel_release, kernel_source_commit}
    ' "$receipt")
    read -r recovery_bytes payload_bytes image_sha256 recovery_sha256 < <(
        jq -r '[.recovery_bytes,.payload_bytes,.image_sha256,.recovery_sha256] | @tsv' <<< "$recovery_companion"
    )
    if ! read -r stock_bytes _ _ < <(direct_recovery_fields "$work/reference.txt") ||
       [[ $stock_bytes != 20615168 ]]; then
        echo 'Unsupported AxionOS recovery descriptor in reference vbmeta' >&2
        return 1
    fi
    maximum=$("$tool" add_hash_footer --partition_size "$recovery_bytes" --calc_max_image_size)
    [[ $maximum =~ ^[0-9]{1,9}$ && $payload_bytes -le $maximum &&
       $(stat -c %s -- "$recovery_input/recovery.img") == "$recovery_bytes" ]]
    cp --reflink=auto --sparse=always -- "$recovery_input/recovery.img" "$recovery_leaf"
    printf '%s  %s\n' "$recovery_sha256" "$recovery_leaf" | sha256sum -c --strict --quiet
    [[ $(stat -c %s -- "$recovery_leaf") == "$recovery_bytes" && $(head -c8 -- "$recovery_leaf") == ANDROID! ]]
    read -r kernel_bytes ramdisk _ header_bytes < <(od -An --endian=little -j8 -N16 -tu4 -- "$recovery_leaf")
    [[ $kernel_bytes =~ ^[1-9][0-9]{0,8}$ && $ramdisk == 0 && $header_bytes == 1584 &&
       $(od -An --endian=little -j40 -N4 -tu4 -- "$recovery_leaf" | tr -d '[:space:]') == 4 &&
       $(od -An --endian=little -j1580 -N4 -tu4 -- "$recovery_leaf" | tr -d '[:space:]') == 0 ]]
    ((4096 + (kernel_bytes + 4095) / 4096 * 4096 == payload_bytes))
    image_digest=$(dd if="$recovery_leaf" iflag=skip_bytes,count_bytes skip=4096 count="$kernel_bytes" bs=1M status=none | sha256sum)
    [[ ${image_digest%% *} == "$image_sha256" ]]
    "$tool" info_image --image "$recovery_leaf" > "$work/recovery-leaf.txt"
    grep -Eq '^Footer version: +1\.0$' "$work/recovery-leaf.txt"
    grep -Eq "^Original image size: +$payload_bytes bytes$" "$work/recovery-leaf.txt"
    grep -Eq "^VBMeta offset: +$payload_bytes$" "$work/recovery-leaf.txt"
    grep -Eq '^Algorithm: +NONE$' "$work/recovery-leaf.txt"
    [[ $(descriptor_records recovery 0 "$work/recovery-leaf.txt" | wc -l) == 0 ]]
    read -r descriptor_bytes descriptor_salt _ < <(direct_recovery_fields "$work/recovery-leaf.txt")
    [[ $descriptor_bytes == "$payload_bytes" && $descriptor_salt == "$image_sha256" ]]
    "$tool" verify_image --image "$recovery_leaf"
    "$tool" extract_vbmeta_image --image "$recovery_leaf" --output "$work/recovery.descriptor"
    "$tool" info_image --image "$work/recovery.descriptor" > "$work/recovery-descriptor.txt"
    descriptor_records recovery 1 "$work/recovery-leaf.txt" > "$work/expected-recovery"
    descriptor_records '' 0 "$work/recovery-descriptor.txt" | cmp -- "$work/expected-recovery" -
}

verify_recovery_descriptor() {
    local size salt digest calculated
    descriptor_records recovery 1 "$work/result.txt" | cmp -- "$work/expected-recovery" -
    read -r size salt digest < <(direct_recovery_fields "$work/result.txt")
    calculated=$({ printf '%s' "$salt" | xxd -r -p; head -c "$size" -- "$recovery_leaf"; } | sha256sum)
    [[ ${calculated%% *} == "$digest" ]]
    printf '%s  %s\n' "$recovery_sha256" "$recovery_leaf" | sha256sum -c --strict --quiet
    recovery_companion=$(jq -c --arg leaf_receipt_sha256 "$recovery_receipt_sha256" '
        . + {$leaf_receipt_sha256, root_descriptor_verified:true}
    ' <<< "$recovery_companion")
}

# Extract the first descriptor from an unsigned logical partition's AVB0 header.
# Its verified build properties already exist in root vbmeta.
extract_hashtree() {
    local image=$1 sidecar=$2 auth aux start length tag bytes value
    "$tool" extract_vbmeta_image --image "$image" --output "$sidecar"
    [[ $(head -c 4 -- "$sidecar") == AVB0 && $(stat -c %s -- "$sidecar") -le 8192 ]]
    read -r auth aux < <(od -An -t u8 -j12 -N16 --endian=big -- "$sidecar")
    read -r start length < <(od -An -t u8 -j96 -N16 --endian=big -- "$sidecar")
    for value in "$auth" "$aux" "$start" "$length"; do [[ $value =~ ^[0-9]{1,4}$ ]]; done
    ((auth == 0 && 256 + aux == $(stat -c %s -- "$sidecar") && start <= aux &&
      length >= 16 && length <= aux - start))
    read -r tag bytes < <(od -An -t u8 -j "$((256 + start))" -N16 --endian=big -- "$sidecar")
    [[ $tag == 1 && $bytes =~ ^[0-9]{1,4}$ ]]
    ((bytes > 0 && bytes % 8 == 0 && bytes <= length - 16))
    printf '%016x' "$((16 + bytes))" | xxd -r -p |
        dd of="$sidecar" bs=1 seek=104 conv=notrunc status=none
}

# avbtool validates the Merkle tree. Compare the Reed-Solomon data independently.
verify_fec() {
    local image=$1 descriptor=$2 tree_offset tree_bytes fec_offset fec_bytes roots salt digest
    tr '\034' '\n' < "$descriptor" > "$work/verity-geometry"
    tree_offset=$(sed -nE 's/^ +Tree Offset: +([0-9]+)$/\1/p' "$work/verity-geometry")
    tree_bytes=$(sed -nE 's/^ +Tree Size: +([0-9]+) bytes$/\1/p' "$work/verity-geometry")
    fec_offset=$(sed -nE 's/^ +FEC offset: +([0-9]+)$/\1/p' "$work/verity-geometry")
    fec_bytes=$(sed -nE 's/^ +FEC size: +([0-9]+) bytes$/\1/p' "$work/verity-geometry")
    roots=$(sed -nE 's/^ +FEC num roots: +([0-9]+)$/\1/p' "$work/verity-geometry")
    salt=$(sed -nE 's/^ +Salt: +([a-f0-9]{64})$/\1/p' "$work/verity-geometry")
    digest=$(sed -nE 's/^ +Root Digest: +([a-f0-9]{64})$/\1/p' "$work/verity-geometry")
    [[ $tree_offset =~ ^[0-9]+$ && $tree_bytes =~ ^[0-9]+$ && $fec_bytes =~ ^[0-9]+$ &&
       $fec_offset =~ ^[0-9]+$ && $roots == 2 && $salt =~ ^[a-f0-9]{64}$ && $digest =~ ^[a-f0-9]{64}$ ]]
    ((tree_offset % 4096 == 0 && tree_bytes > 0 && fec_bytes > 0 && fec_offset == tree_offset + tree_bytes))
    truncate -s "$tree_bytes" "$work/verity-tree"
    truncate -s "$fec_bytes" "$work/verity-fec"
    "$verity" --no-superblock --format=1 --data-blocks="$((tree_offset / 4096))" \
        --data-block-size=4096 --hash-block-size=4096 --hash=sha256 --salt="$salt" \
        --fec-roots="$roots" --fec-device="$work/verity-fec" format "$image" "$work/verity-tree" > "$work/verity-format.log"
    [[ $(stat -c %s "$work/verity-tree") == "$tree_bytes" && $(stat -c %s "$work/verity-fec") == "$fec_bytes" ]]
    grep -Eq "^Root hash:[[:space:]]+$digest$" "$work/verity-format.log"
    dd if="$image" iflag=skip_bytes,count_bytes skip="$tree_offset" count="$tree_bytes" status=none |
        cmp "$work/verity-tree" -
    dd if="$image" iflag=skip_bytes,count_bytes skip="$fec_offset" count="$fec_bytes" status=none |
        cmp "$work/verity-fec" -
}

source "$here/axion-avb-signatures.sh"

qualify_logical_image() {
    local partition=$1 reference=$2 image=${3:-$logical/$1.img} expected=${4:-} capacity hash
    [[ -f $image && ! -L $image ]]
    capacity=$(jq -er --arg partition "$partition" '.logical_partition_bytes[$partition]' "$lock")
    [[ $(stat -c %s -- "$image") == "$capacity" ]]
    hash=$(sha256sum < "$image")
    if [[ -z $expected && -n $logical_manifest ]]; then
        expected=$(jq -er --arg name "$partition.img" '.images[$name].sha256 | select(test("^[a-f0-9]{64}$"))' "$logical_manifest")
    fi
    if [[ -n $expected ]]; then
        [[ ${hash%% *} == "$expected" ]]
    fi
    "$tool" info_image --image "$image" > "$work/$partition.txt"
    descriptor_records "$partition" 1 "$work/$partition.txt" > "$work/$partition.descriptor"
    [[ $(wc -l < "$work/$partition.descriptor") == 1 ]]
    grep -q '^[[:space:]]*Hashtree descriptor:' "$work/$partition.descriptor"
    grep -E "^[[:space:]]+Prop: com\\.android\\.build\\.$partition\\." "$reference" |
        sort > "$work/$partition.properties"
    descriptor_records "$partition" 0 "$work/$partition.txt" | cmp -- "$work/$partition.properties" -

    # Preserve the stock filesystem, hashtree and FEC geometry, including salt.
    descriptor_records "$partition" 1 "$reference" > "$work/$partition.reference"
    sed -E 's/(Root Digest:[[:space:]]+)[a-f0-9]{64}/\1/' "$work/$partition.descriptor" > "$work/new-geometry"
    sed -E 's/(Root Digest:[[:space:]]+)[a-f0-9]{64}/\1/' "$work/$partition.reference" |
        cmp -- "$work/new-geometry" -
    "$tool" verify_image --image "$image"
    verify_fec "$image" "$work/$partition.descriptor"
    extract_hashtree "$image" "$work/$partition.vbmeta"
    "$tool" info_image --image "$work/$partition.vbmeta" > "$work/$partition.extracted"
    descriptor_records "$partition" 1 "$work/$partition.extracted" | cmp -- "$work/$partition.descriptor" -
    [[ ! $(descriptor_records "$partition" 0 "$work/$partition.extracted") ]]
    logical_hashes=$(jq -c --arg name "$partition.img" --arg hash "${hash%% *}" \
        '. + {($name): $hash}' <<< "$logical_hashes")
}

qualify_lab_adb_product() {
    local receipt=$lab_adb_input/lab-adb-product.json image=$lab_adb_input/product.img
    local stock_hash props_hash image_hash owner_key_hash expected_root
    [[ -f $receipt && ! -L $receipt && $(stat -c %s -- "$receipt") -le 4096 ]]
    cp -- "$receipt" "$work/lab-adb-product.json"
    printf '%s  %s\n' "$lab_adb_receipt_sha256" "$work/lab-adb-product.json" |
        sha256sum --check --strict --quiet
    stock_hash=$(jq -er '.lab_adb_product_reference.product_sha256' "$lock")
    props_hash=$(jq -er '.lab_adb_product_reference.build_prop_sha256' "$lock")
    lab_adb_product=$(jq -ec --arg ota "$ota" --arg stock "$stock_hash" --arg receipt "$lab_adb_receipt_sha256" '
        select(.schema_version == 1 and .artifact_kind == "axionos-lab-adb-product" and .ota_sha256 == $ota and
            .activation == "keys-only" and .usb_enabled_by_companion == false and
            .stock_product_sha256 == $stock and .product_sha256 != $stock and
            all(.product_sha256, .product_verity_root_digest, .owner_public_key_sha256,
                .owner_public_key_input_sha256; test("^[a-f0-9]{64}$"))) |
        {schema_version, artifact_kind, ota_sha256, activation, usb_enabled_by_companion, stock_product_sha256,
         product_sha256, product_verity_root_digest, owner_public_key_sha256, owner_public_key_input_sha256,
         receipt_sha256:$receipt}
    ' "$work/lab-adb-product.json")
    image_hash=$(jq -er .product_sha256 <<< "$lab_adb_product")
    owner_key_hash=$(jq -er .owner_public_key_sha256 <<< "$lab_adb_product")
    expected_root=$(jq -er .product_verity_root_digest <<< "$lab_adb_product")
    qualify_logical_image product "$work/stock-system.txt" "$image" "$image_hash"
    tr '\034' '\n' < "$work/product.descriptor" | grep -Eq "^[[:space:]]+Root Digest:[[:space:]]+$expected_root$"
    debugfs -R "dump /etc/build.prop $work/lab-product-build.prop" "$image"
    debugfs -R "dump /etc/security/adb_keys $work/lab-product-adb_keys" "$image"
    printf '%s  %s\n' "$props_hash" "$work/lab-product-build.prop" "$owner_key_hash" "$work/lab-product-adb_keys" |
        sha256sum --check --strict --quiet
    debugfs -R "ea_get -f $work/lab-product-adb-label /etc/security/adb_keys security.selinux" "$image"
    printf 'u:object_r:adb_keys_file:s0\0' | cmp -- "$work/lab-product-adb-label" -
    debugfs -R 'stat /etc/security/adb_keys' "$image" > "$work/lab-product-adb-inode"
    grep -Eq 'Type: regular +Mode: +0644 ' "$work/lab-product-adb-inode"
    grep -Eq 'User: +0 +Group: +0 ' "$work/lab-product-adb-inode"
}

qualify_p3_ota_isolation() {
    local receipt=$p3_ota_input/p3-ota-isolation.json image=$p3_ota_input/system_ext.img
    local image_hash expected_root props_hash
    [[ -f $receipt && ! -L $receipt && $(stat -c %s -- "$receipt") -le 4096 ]]
    cp -- "$receipt" "$work/p3-ota-isolation.json"
    printf '%s  %s\n' "$p3_ota_receipt_sha256" "$work/p3-ota-isolation.json" |
        sha256sum --check --strict --quiet
    p3_ota_isolation=$(jq -ec --arg ota "$ota" --arg receipt "$p3_ota_receipt_sha256" --slurpfile lock "$lock" '
        $lock[0].p3_ota_isolation_reference as $stock |
        select(.schema_version == 1 and .artifact_kind == "axionos-p3-ota-isolated-system-ext" and
            .activation == "remove-stock-updater" and .ota_sha256 == $ota and
            .stock_system_ext_sha256 == $stock.system_ext_sha256 and .system_ext_sha256 != $stock.system_ext_sha256 and
            .removed_updater == {package:"org.lineageos.updater",apk_path:"/system_ext/priv-app/Updater/Updater.apk",
                                 apk_sha256:$stock.updater_sha256} and
            all(.system_ext_sha256, .system_ext_verity_root_digest; test("^[a-f0-9]{64}$"))) |
        {schema_version, artifact_kind, activation, ota_sha256, stock_system_ext_sha256, system_ext_sha256,
         system_ext_verity_root_digest, removed_updater, receipt_sha256:$receipt}
    ' "$work/p3-ota-isolation.json")
    image_hash=$(jq -er .system_ext_sha256 <<< "$p3_ota_isolation")
    expected_root=$(jq -er .system_ext_verity_root_digest <<< "$p3_ota_isolation")
    props_hash=$(jq -er .p3_ota_isolation_reference.build_prop_sha256 "$lock")
    qualify_logical_image system_ext "$work/stock-system.txt" "$image" "$image_hash"
    tr '\034' '\n' < "$work/system_ext.descriptor" | grep -Eq "^[[:space:]]+Root Digest:[[:space:]]+$expected_root$"
    debugfs -R "dump /etc/build.prop $work/p3-system-ext-build.prop" "$image"
    printf '%s  %s\n' "$props_hash" "$work/p3-system-ext-build.prop" | sha256sum --check --strict --quiet
    debugfs -R 'ls -p /priv-app/Updater' "$image" |
        awk -F/ '$2 > 0 {if ($6 == ".") dot++; else if ($6 == "..") parent++; else exit 1}
                  END {if (dot != 1 || parent != 1) exit 1}'
}

verify_late_modules() {
    local image=$logical/vendor_dlkm.img count records_hash load_hash digest module elf vermagic
    [[ -f $image && ! -L $image ]]
    count=$(jq -er '.module_count' <<< "$late_modules")
    records_hash=$(jq -er '.modules_sha256' <<< "$late_modules")
    load_hash=$(jq -er '.modules_load_sha256' <<< "$late_modules")
    debugfs -R "dump /lib/modules/modules.sha256 $work/late-modules.sha256" "$image"
    debugfs -R "dump /lib/modules/modules.load $work/late-modules.load" "$image"
    (( $(stat -c %s -- "$work/late-modules.sha256") <= 16384 &&
       $(stat -c %s -- "$work/late-modules.load") <= 8192 ))
    printf '%s  %s\n' "$records_hash" "$work/late-modules.sha256" "$load_hash" "$work/late-modules.load" |
        sha256sum --check --strict --quiet
    awk -v count="$count" '
        $0 !~ /^[a-f0-9]{64}  [A-Za-z0-9_.-]+\.ko$/ || seen[$2]++ { exit 1 }
        { print $2 }
        END { if (NR != count) exit 1 }
    ' "$work/late-modules.sha256" | sort > "$work/late-module-names"
    sort "$work/late-modules.load" | cmp -- "$work/late-module-names" -
    # debugfs can list old names in free directory entries with inode zero.
    debugfs -R 'ls -p /lib/modules' "$image" |
        awk -F / '$2 > 0 && $6 ~ /\.ko$/ { if ($3 != "100644" || $4 != 0 || $5 != 0) exit 1; print $6 }' |
        sort | cmp -- "$work/late-module-names" -
    while read -r digest module; do
        debugfs -R "dump /lib/modules/$module $work/$module" "$image"
        printf '%s  %s\n' "$digest" "$work/$module" | sha256sum --check --strict --quiet
        elf=$(readelf -hW "$work/$module")
        grep -Eq '^[[:space:]]*Machine:[[:space:]]+AArch64$' <<< "$elf"
        vermagic=$(modinfo -F vermagic "$work/$module")
        [[ ${vermagic%% *} == "$release" ]]
    done < "$work/late-modules.sha256"
}

verify_wireless_configuration() {
    local vendor=$logical/vendor.img path digest report
    local config=${lock%/*}/axion-uke-wireless-config.json
    jq -e '.wifi_service_mode == "native-nl80211"' <<< "$wireless_firmware" >/dev/null || {
        printf '%s\n' 'The vendor image requires the native nl80211 Wi-Fi configuration.' >&2
        return 1
    }
    jq -er '.remove | keys[]' "$config" > "$work/wireless-remove"
    while IFS= read -r path; do
        report=$(debugfs -R "stat /${path#vendor/}" "$vendor" 2>&1 | sed 's/[[:space:]]*$//')
        grep -Fxq -- "/${path#vendor/}: File not found by ext2_lookup" <<< "$report" || {
            printf 'Legacy Wi-Fi path remains in vendor.img: %s\n' "$path" >&2
            return 1
        }
    done < "$work/wireless-remove"
    jq -er '.preserve | to_entries[] | [.key,.value] | @tsv' "$config" > "$work/wireless-keep"
    while IFS=$'\t' read -r path digest; do
        debugfs -R "dump /${path#vendor/} $work/wireless-config-file" "$vendor"
        printf '%s  %s\n' "$digest" "$work/wireless-config-file" | sha256sum --check --strict --quiet || return 1
        rm -- "$work/wireless-config-file"
    done < "$work/wireless-keep"
}

verify_wireless_firmware() {
    local image=$logical/vendor_dlkm.img path digest bytes label
    [[ $system_companion != null && -f $image && ! -L $image ]]
    jq -e '.android_bootstrap.wireless_loader == "wpss-registration-v1"' "$manifest" >/dev/null
    jq -e '.activation == "firmware-readback-v1" and .preloaded_modules == ["qcom_pdr_msg","qmi_helpers"]' \
        <<< "$late_modules" >/dev/null
    wireless_firmware=$(jq -ec --slurpfile profile "$lock" '
        select(.boot_modules.wireless_loader == "wpss-registration-v1") |
        .wireless_firmware | select(.schema_version == 1 and
            (.inventory_sha256 | test("^[0-9a-f]{64}$")) and
            (.files | map(.path) | sort) == ($profile[0].wireless_firmware_paths | sort) and
            all(.files[]; (.sha256 | test("^[0-9a-f]{64}$")) and
                (.bytes | type == "number" and floor == . and . > 0)))
    ' "$logical_manifest")
    verify_wireless_configuration
    {
        for path in ath11k qca6750 regulatory.db regulatory.db.p7s; do
            printf '    mount none /vendor_dlkm/firmware/%s /vendor/firmware/uke-native/%s bind\n' "$path" "$path"
        done
        printf '%s\n' '    write /sys/module/firmware_class/parameters/path /vendor/firmware/uke-native' \
            '    exec_start vendor.senemos.native-hardware'
    } > "$work/wireless-init.expected"
    awk '
        /^[^[:space:]#]/ {post_fs = ($0 == "on post-fs")}
        post_fs && $0 == "    wait_for_prop vendor.senemos.boot_modules.ready 1" {
            matches++
            for (i = 0; i < 6; ++i) { if (getline != 1) exit 1; print }
        }
        END { if (matches != 1) exit 1 }
    ' "$work/late-loader.rc" | cmp -- "$work/wireless-init.expected" -
    for path in ath11k qca6750 regulatory.db regulatory.db.p7s; do
        label=$work/wireless-mountpoint.context
        debugfs -R "ea_get -f $label /firmware/uke-native/$path security.selinux" "$logical/vendor.img"
        printf 'u:object_r:vendor_uke_wireless_mountpoint:s0\0' | cmp -- - "$label"
        rm -- "$label"
    done
    while IFS=$'\t' read -r path digest bytes; do
        [[ $path =~ ^(ath11k/WCN6750/hw1\.0/(board|regdb)\.bin|qca6750/wpss\.(mdt|b[0-9]{2})|regulatory\.db(\.p7s)?)$ ]]
        debugfs -R "dump /firmware/$path $work/wireless-file" "$image"
        [[ $(stat -c %s -- "$work/wireless-file") == "$bytes" ]]
        printf '%s  %s\n' "$digest" "$work/wireless-file" | sha256sum --check --strict --quiet
        rm -- "$work/wireless-file"
    done < <(jq -er '.files[] | [.path,.sha256,.bytes] | @tsv' <<< "$wireless_firmware")
}

verify_turnip_binding() {
    local library_hash library_bytes init_hash angle_libraries library digest system_sha256
    [[ $system_companion != null && -f $logical/system.img && ! -L $logical/system.img ]]
    jq -e '.android_bootstrap.turnip_bind_probe == "readonly-inode-v1"' "$manifest" >/dev/null
    jq -e '.activation == "firmware-readback-v1"' <<< "$late_modules" >/dev/null
    turnip_storage=$(jq -ec '
        select(.boot_modules.turnip_bind_probe == "readonly-inode-v1" and
            (.boot_modules.turnip_init_sha256 | test("^[0-9a-f]{64}$")) and
            all(.graphics_userspace.inventory_sha256,.graphics_userspace.stage_sha256; test("^[0-9a-f]{64}$"))) |
        .images["vendor_dlkm.img"] as $image |
        .turnip_storage | select(.schema_version == 1 and .egl_provider == "system-angle-vulkan" and
            .sha256 == $image.sha256 and
            .verity_root_digest == $image.verity_root_digest and
            .source_path == "/vendor_dlkm/lib64/vulkan.freedreno.so" and
            .vendor_path == "/vendor/lib64/hw/vulkan.freedreno.so" and
            (.library_bytes | type == "number" and floor == . and . > 0) and
            all(.source_image_sha256,.sha256,.verity_root_digest,.library_sha256,.rpm_sha256;
                test("^[0-9a-f]{64}$")) and (.signing_key_fingerprint | test("^[0-9a-f]{40}$")))
    ' "$logical_manifest")
    read -r library_hash library_bytes < <(jq -er '[.library_sha256,.library_bytes] | @tsv' <<< "$turnip_storage")
    init_hash=$(jq -er '.boot_modules.turnip_init_sha256' "$logical_manifest")
    debugfs -R "dump /lib64/vulkan.freedreno.so $work/turnip.so" "$logical/vendor_dlkm.img"
    [[ $(stat -c %s -- "$work/turnip.so") == "$library_bytes" ]]
    printf '%s  %s\n' "$library_hash" "$work/turnip.so" | sha256sum --check --strict --quiet
    debugfs -R "ea_get -f $work/turnip.context /lib64/vulkan.freedreno.so security.selinux" "$logical/vendor_dlkm.img"
    printf 'u:object_r:same_process_hal_file:s0\0' | cmp -- - "$work/turnip.context"
    debugfs -R "dump /lib64/hw/vulkan.freedreno.so $work/turnip-mountpoint" "$logical/vendor.img"
    [[ -f $work/turnip-mountpoint && ! -s $work/turnip-mountpoint ]]
    debugfs -R "ea_get -f $work/turnip-mountpoint.context /lib64/hw/vulkan.freedreno.so security.selinux" "$logical/vendor.img"
    printf 'u:object_r:vendor_uke_vulkan_mountpoint_file:s0\0' | cmp -- - "$work/turnip-mountpoint.context"
    debugfs -R "dump /etc/init/init.qti.graphics.rc $work/turnip-init.rc" "$logical/vendor.img"
    printf '%s  %s\n' "$init_hash" "$work/turnip-init.rc" | sha256sum --check --strict --quiet
    grep -Fxq '    mount none /vendor_dlkm/lib64/vulkan.freedreno.so /vendor/lib64/hw/vulkan.freedreno.so bind' "$work/turnip-init.rc"
    grep -Fxq '    exec_start vendor.senemos.turnip-check' "$work/turnip-init.rc"
    awk '
        BEGIN {
            ready = "on fs && property:vendor.senemos.turnip.ready=1"
            fallback = "on fs && property:vendor.senemos.turnip.ready=0 && property:vendor.display.gpu_rendering="
            vulkan[ready] = "freedreno"
            vulkan[fallback "true"] = "adreno"
            vulkan[fallback "false"] = "pastel"
            egl[ready] = "angle"
            egl[fallback "true"] = "adreno"
            egl[fallback "false"] = "angle"
        }
        $1 == "on" || $1 == "service" {
            action = $0
            if (action in vulkan) actions[action]++
        }
        $1 == "setprop" && $2 == "ro.hardware.vulkan" {
            if (!(action in vulkan) || NF != 3 || $3 != vulkan[action]) exit 1
            vulkan_count[action]++
        }
        $1 == "setprop" && $2 == "ro.hardware.egl" {
            if (!(action in egl) || NF != 3 || $3 != egl[action]) exit 1
            egl_count[action]++
        }
        END {
            for (action in vulkan)
                if (actions[action] != 1 || vulkan_count[action] != 1 || egl_count[action] != 1) exit 1
        }
    ' "$work/turnip-init.rc"
    debugfs -R "dump /build.prop $work/turnip-build.prop" "$logical/vendor.img"
    grep -Fxq 'vendor.senemos.turnip.ready=0' "$work/turnip-build.prop"
    angle_libraries=$(jq -ec '
        .angle_system_libraries |
        select(keys == ["libEGL_angle.so","libGLESv1_CM_angle.so","libGLESv2_angle.so"] and
               all(.[]; test("^[0-9a-f]{64}$")))
    ' "$lock")
    while IFS=$'\t' read -r library digest; do
        [[ $library =~ ^lib(EGL|GLESv1_CM|GLESv2)_angle\.so$ && $digest =~ ^[0-9a-f]{64}$ ]]
        debugfs -R "dump /system/lib64/$library $work/$library" "$logical/system.img"
        printf '%s  %s\n' "$digest" "$work/$library" | sha256sum --check --strict --quiet
    done < <(jq -er 'to_entries[] | [.key,.value] | @tsv' <<< "$angle_libraries")
    system_sha256=$(jq -er '.system_sha256 | select(test("^[0-9a-f]{64}$"))' <<< "$system_companion")
    turnip_storage=$(jq -c --arg init_sha256 "$init_hash" --arg system_sha256 "$system_sha256" \
        --argjson angle_libraries "$angle_libraries" '. + {$init_sha256,$system_sha256,$angle_libraries}' <<< "$turnip_storage")
}

"$tool" add_hash_footer --partition_name boot --dynamic_partition_size --image "$boot" \
    --hash_algorithm sha256 --salt "$boot_hash" --do_not_append_vbmeta_image \
    --output_vbmeta_image "$work/boot.descriptor"
replaced=boot
includes=(--include_descriptors_from_image "$auxiliary/vbmeta.img"
          --include_descriptors_from_image "$work/boot.descriptor")
logical_hashes='{}'
lab_adb_product=null
p3_ota_isolation=null
recovery_companion=null
if [[ -n $recovery_input ]]; then
    if [[ $system_companion == null ]]; then
        verify_avb_rsa "$auxiliary/vbmeta.img" 4096 "$work/stock-root.avbpubkey"
    fi
    prepare_recovery_leaf
    replaced+=,recovery
    includes+=(--include_descriptors_from_image "$work/recovery.descriptor")
fi
"$tool" extract_public_key --key "$key" --output "$work/product/signing-key.avbpubkey"
if [[ $system_companion != null ]]; then
    system_hash=$(jq -er '.system_sha256' <<< "$system_companion")
    init_hash=$(jq -er '.init_sha256' <<< "$system_companion")
    [[ $system_hash != "$(jq -er '.system_companion_reference.system_sha256' "$lock")" &&
       $init_hash != "$(jq -er '.system_companion_reference.init_sha256' "$lock")" ]]
    [[ -f $logical/system.img && ! -L $logical/system.img ]]
    debugfs -R "dump /system/bin/init $work/system-init" "$logical/system.img"
    printf '%s  %s\n' "$init_hash" "$work/system-init" | sha256sum -c --strict --quiet
    readelf -hW "$work/system-init" > "$work/system-init.elf"
    grep -Eq '^[[:space:]]*Machine:[[:space:]]+AArch64$' "$work/system-init.elf"

    stock_child=$auxiliary/vbmeta_system.img
    verify_avb_rsa "$auxiliary/vbmeta.img" 4096 "$work/stock-root.avbpubkey"
    verify_avb_rsa "$stock_child" 2048 "$work/stock-system.avbpubkey"
    extract_system_chain_key "$auxiliary/vbmeta.img" 2048 "$work/stock-chain.avbpubkey" > "$work/chain-location"
    chain_location=$(<"$work/chain-location")
    cmp -- "$work/stock-chain.avbpubkey" "$work/stock-system.avbpubkey"
    [[ $(descriptor_records vbmeta_system 1 "$work/reference.txt" | wc -l) == 1 ]]
    "$tool" info_image --image "$stock_child" > "$work/stock-system.txt"
    grep -Eq '^Flags:[[:space:]]+0$' "$work/stock-system.txt"
    grep -Eq '^Rollback Index Location:[[:space:]]+0$' "$work/stock-system.txt"
    child_rollback=$(sed -nE 's/^Rollback Index:[[:space:]]+([0-9]+)$/\1/p' "$work/stock-system.txt")
    [[ $child_rollback =~ ^[0-9]+$ ]]
    qualify_logical_image system "$work/stock-system.txt"
    expected_root=$(jq -er '.images["system.img"].verity_root_digest | select(test("^[a-f0-9]{64}$"))' "$logical_manifest")
    tr '\034' '\n' < "$work/system.descriptor" | grep -Eq "^[[:space:]]+Root Digest:[[:space:]]+$expected_root$"
    if cmp -s -- "$work/system.reference" "$work/system.descriptor"; then
        echo 'Rebuilt AxionOS system requires a matching changed verity root' >&2
        exit 1
    fi
    changed_child_partitions=system
    system_descriptors=(--include_descriptors_from_image "$work/system.vbmeta")
    if [[ -n $lab_adb_input ]]; then
        qualify_lab_adb_product
        changed_child_partitions+=,product
        system_descriptors+=(--include_descriptors_from_image "$work/product.vbmeta")
    fi
    if [[ -n $p3_ota_input ]]; then
        qualify_p3_ota_isolation
        changed_child_partitions+=,system_ext
        system_descriptors+=(--include_descriptors_from_image "$work/system_ext.vbmeta")
    fi
    child=$work/product/vbmeta_system.img
    "$tool" make_vbmeta_image --output "$child" --algorithm SHA256_RSA4096 --key "$key" \
        --flags 0 --padding_size 4096 --rollback_index "$child_rollback" --rollback_index_location 0 \
        --include_descriptors_from_image "$stock_child" "${system_descriptors[@]}"
    [[ $(stat -c %s -- "$child") -le $(stat -c %s -- "$stock_child") ]]
    verify_avb_rsa "$child" 4096 "$work/new-system.avbpubkey"
    cmp -- "$work/product/signing-key.avbpubkey" "$work/new-system.avbpubkey"
    "$tool" info_image --image "$child" > "$work/new-system.txt"
    grep -Eq '^Flags:[[:space:]]+0$' "$work/new-system.txt"
    grep -Eq '^Rollback Index Location:[[:space:]]+0$' "$work/new-system.txt"
    grep -Eq "^Rollback Index:[[:space:]]+$child_rollback$" "$work/new-system.txt"
    descriptor_records "$changed_child_partitions" 0 "$work/stock-system.txt" > "$work/unchanged-system-descriptors"
    [[ -s $work/unchanged-system-descriptors ]]
    descriptor_records "$changed_child_partitions" 0 "$work/new-system.txt" | cmp -- "$work/unchanged-system-descriptors" -
    descriptor_records system 1 "$work/new-system.txt" | cmp -- "$work/system.descriptor" -
    if [[ $lab_adb_product != null ]]; then
        descriptor_records product 1 "$work/new-system.txt" | cmp -- "$work/product.descriptor" -
    fi
    if [[ $p3_ota_isolation != null ]]; then
        descriptor_records system_ext 1 "$work/new-system.txt" | cmp -- "$work/system_ext.descriptor" -
    fi

    # A later included descriptor replaces the same chain in avbtool.
    "$tool" make_vbmeta_image --output "$work/system-chain.vbmeta" --algorithm NONE \
        --chain_partition "vbmeta_system:$chain_location:$work/new-system.avbpubkey"
    "$tool" info_image --image "$work/system-chain.vbmeta" > "$work/system-chain.txt"
    replaced+=,vbmeta_system
    includes+=(--include_descriptors_from_image "$work/system-chain.vbmeta")
    child_hash=$(sha256sum < "$child")
    system_companion=$(jq -c --arg hash "${child_hash%% *}" --argjson index "$child_rollback" \
        --argjson location "$chain_location" --slurpfile lock "$lock" '
        . + {vbmeta_system_sha256:$hash, reference_vbmeta_system_sha256:$lock[0].files["vbmeta_system.img"],
             rollback_index:$index, rollback_index_location:$location}
    ' <<< "$system_companion")
fi
late_modules=null
wireless_firmware=null
wireless_requested=false
if [[ -n $logical_manifest ]] && jq -e 'has("wireless_firmware") or (.boot_modules // {} | has("wireless_loader"))' "$logical_manifest" >/dev/null; then
    wireless_requested=true
    jq -e 'has("late_modules")' "$logical_manifest" >/dev/null
fi
root_logical_partitions=(vendor odm)
if [[ -n $logical_manifest ]] && jq -e 'has("late_modules")' "$logical_manifest" >/dev/null; then
    late_modules=$(jq -ec --arg release "$release" --arg boot "$boot_hash" --arg inventory "$inventory_hash" \
        --slurpfile boot_manifest "$manifest" '
        .late_modules | select(.schema_version == 1 and .release_id == $release and .boot_sha256 == $boot and
            .module_inventory_sha256 == $inventory and
            (.module_count | type == "number" and floor == . and . >= 1 and . <= 64) and
            all(.modules_sha256, .modules_load_sha256; test("^[a-f0-9]{64}$"))) as $late |
        $late | {schema_version, release_id, boot_sha256, module_inventory_sha256,
                 modules_sha256, modules_load_sha256, module_count} |
        if ($late | has("activation") or has("module_certificate_sha256") or has("core_rpm_sha256") or
                    has("bundle_sha256") or has("firmware_manifest_sha256") or has("loader_init_sha256")) then
            ($late | select(.module_certificate_sha256 == $boot_manifest[0].module_certificate_sha256 and
                all(.module_certificate_sha256, .core_rpm_sha256, .bundle_sha256, .firmware_manifest_sha256;
                    test("^[a-f0-9]{64}$")) and
                ((.activation == "staged" and (has("loader_init_sha256") | not)) or
                 (.activation == "firmware-readback-v1" and
                  $boot_manifest[0].android_bootstrap.native_hardware_loader == .activation and
                  (.loader_init_sha256 | test("^[a-f0-9]{64}$"))))) |
                {module_certificate_sha256, core_rpm_sha256, bundle_sha256, firmware_manifest_sha256, activation} +
                (if .activation == "firmware-readback-v1" then {loader_init_sha256} else {} end)) as $producer |
            . + $producer
        else . end |
        if ($late | has("preloaded_modules")) then
            ($late.preloaded_modules | select(type == "array" and . == unique and
                (. - $boot_manifest[0].android_bootstrap.first_stage_module_names | length == 0))) as $preloaded_modules |
            . + {$preloaded_modules}
        else . end
    ' "$logical_manifest")
    if [[ $(jq -r '.activation // ""' <<< "$late_modules") == firmware-readback-v1 ]]; then
        loader_init_hash=$(jq -er .loader_init_sha256 <<< "$late_modules")
        [[ -f $logical/vendor.img && ! -L $logical/vendor.img ]]
        debugfs -R "dump /etc/init/hw/init.qti.kernel.rc $work/late-loader.rc" "$logical/vendor.img"
        printf '%s  %s\n' "$loader_init_hash" "$work/late-loader.rc" | sha256sum --check --strict --quiet
        grep -Fxq '    write /sys/module/firmware_class/parameters/path /vendor/firmware/uke-native' "$work/late-loader.rc"
        if "$wireless_requested"; then
            grep -Fxq 'service vendor.senemos.native-hardware /vendor/bin/vendor_modprobe.sh --load-native-wireless' "$work/late-loader.rc"
        else
            grep -Eq '^service [A-Za-z0-9_.-]+ /vendor/bin/vendor_modprobe\.sh --load-native-hardware$' "$work/late-loader.rc"
        fi
    fi
    root_logical_partitions+=(vendor_dlkm)
elif [[ -n $logical && ( -e $logical/vendor_dlkm.img || -L $logical/vendor_dlkm.img ) ]] ||
     { [[ -n $logical_manifest ]] && jq -e '.images | has("vendor_dlkm.img")' "$logical_manifest" >/dev/null; }; then
    echo 'A rebuilt AxionOS vendor_dlkm requires the matching signed kernel module inventory' >&2
    exit 1
fi
if [[ -n $logical ]]; then
    for partition in "${root_logical_partitions[@]}"; do
        qualify_logical_image "$partition" "$work/reference.txt"
        if [[ $partition == vendor_dlkm ]]; then verify_late_modules; fi
        replaced+=,$partition
        includes+=(--include_descriptors_from_image "$work/$partition.vbmeta")
    done
fi
if "$wireless_requested"; then verify_wireless_firmware; fi
turnip_storage=null
if [[ -n $logical_manifest ]] &&
    jq -e 'has("turnip_storage") or (.boot_modules // {} | has("turnip_bind_probe"))' "$logical_manifest" >/dev/null; then
    verify_turnip_binding
fi
"$tool" make_vbmeta_image --output "$result" --algorithm SHA256_RSA4096 --key "$key" \
    --flags 0 --padding_size 4096 --rollback_index "$rollback" --rollback_index_location "$rollback_location" \
    "${includes[@]}"
printf '%s  %s\n' "$boot_hash" "$boot" | sha256sum -c --strict --quiet
"$tool" info_image --image "$result" > "$work/result.txt"
"$tool" info_image --image "$work/boot.descriptor" > "$work/boot.txt"
grep -Eq '^Flags:[[:space:]]+0$' "$work/result.txt"
grep -Eq '^Algorithm:[[:space:]]+SHA256_RSA4096$' "$work/result.txt"
grep -Eq "^Rollback Index:[[:space:]]+$rollback$" "$work/result.txt"
grep -Eq "^Rollback Index Location:[[:space:]]+$rollback_location$" "$work/result.txt"

descriptor_records "$replaced" 0 "$work/reference.txt" > "$work/reference-descriptors"
[[ -s $work/reference-descriptors ]]
descriptor_records "$replaced" 0 "$work/result.txt" | cmp -- "$work/reference-descriptors" -
descriptor_records boot 1 "$work/boot.txt" > "$work/expected-boot"
[[ $(wc -l < "$work/expected-boot") == 1 ]]
descriptor_records boot 1 "$work/result.txt" | cmp -- "$work/expected-boot" -
if [[ -n $logical ]]; then
    for partition in "${root_logical_partitions[@]}"; do
        descriptor_records "$partition" 1 "$work/result.txt" | cmp -- "$work/$partition.descriptor" -
        hash=$(jq -er --arg name "$partition.img" '.[$name]' <<< "$logical_hashes")
        printf '%s  %s\n' "$hash" "$logical/$partition.img" | sha256sum -c --strict --quiet
    done
fi
verify_avb_rsa "$result" 4096 "$work/new-root.avbpubkey"
cmp -- "$work/product/signing-key.avbpubkey" "$work/new-root.avbpubkey"
if [[ -n $recovery_input ]]; then
    verify_recovery_descriptor
fi
if [[ $system_companion != null ]]; then
    extract_system_chain_key "$result" 4096 "$work/new-chain.avbpubkey" > "$work/new-chain-location"
    [[ $(<"$work/new-chain-location") == "$chain_location" ]]
    cmp -- "$work/new-system.avbpubkey" "$work/new-chain.avbpubkey"
    descriptor_records vbmeta_system 1 "$work/system-chain.txt" > "$work/expected-system-chain"
    descriptor_records vbmeta_system 1 "$work/result.txt" | cmp -- "$work/expected-system-chain" -
    printf '%s  %s\n' "$system_hash" "$logical/system.img" | sha256sum -c --strict --quiet
    if [[ $lab_adb_product != null ]]; then
        lab_product_hash=$(jq -er .product_sha256 <<< "$lab_adb_product")
        printf '%s  %s\n' "$lab_product_hash" "$lab_adb_input/product.img" | sha256sum --check --strict --quiet
    fi
    if [[ $p3_ota_isolation != null ]]; then
        p3_system_ext_hash=$(jq -er .system_ext_sha256 <<< "$p3_ota_isolation")
        printf '%s  %s\n' "$p3_system_ext_hash" "$p3_ota_input/system_ext.img" | sha256sum --check --strict --quiet
    fi
fi
jq -n --slurpfile lock "$lock" --arg boot_sha256 "$boot_hash" --argjson rollback_index "$rollback" \
    --argjson rollback_index_location "$rollback_location" --arg module_inventory_sha256 "$inventory_hash" \
    --argjson logical_images "$logical_hashes" --arg usb_udc "$boot_usb" \
    --arg boot_modules_helper_sha256 "$boot_modules" --argjson system_companion "$system_companion" \
    --argjson recovery_companion "$recovery_companion" --argjson late_modules "$late_modules" \
    --argjson metadata_key_init "$metadata_key_init" \
    --argjson turnip_storage "$turnip_storage" --argjson wireless_firmware "$wireless_firmware" \
    --argjson lab_adb_product "$lab_adb_product" --argjson p3_ota_isolation "$p3_ota_isolation" '
        {schema_version:1, proof_only:true, profile_id:$lock[0].profile_id, ota_sha256:$lock[0].ota_sha256,
         $boot_sha256, $module_inventory_sha256, vbmeta_flags:0, $rollback_index, $rollback_index_location,
         fixed_auxiliary:($lock[0].files | del(.["fstab.qcom"], .["vbmeta.img"])),
         reference_vbmeta_sha256:$lock[0].files["vbmeta.img"]}
        | if ($logical_images | length) > 0 then . + {$logical_images} else . end
        | if $usb_udc != "" then . + {$usb_udc} else . end
        | if $boot_modules_helper_sha256 != "" then . + {$boot_modules_helper_sha256} else . end
        | if $system_companion != null then del(.fixed_auxiliary["vbmeta_system.img"]) | . + {$system_companion} else . end
        | if $wireless_firmware != null then . + {$wireless_firmware} else . end
        | if $recovery_companion != null then . + {$recovery_companion} else . end
        | if $late_modules != null then . + {$late_modules} else . end
        | if $metadata_key_init != null then . + {$metadata_key_init} else . end
        | if $turnip_storage != null then . + {$turnip_storage} else . end
        | if $lab_adb_product != null then . + {$lab_adb_product} else . end
        | if $p3_ota_isolation != null then . + {$p3_ota_isolation} else . end
    ' > "$work/product/avb-receipt.json"
(
    cd -- "$work/product"
    artifacts=(vbmeta.img signing-key.avbpubkey avb-receipt.json)
    if [[ $system_companion != null ]]; then artifacts+=(vbmeta_system.img); fi
    if [[ -n $recovery_input ]]; then artifacts+=(recovery.img); fi
    sha256sum "${artifacts[@]}" > SHA256SUMS
)
mv -T --no-clobber -- "$work/product" "$output"
test ! -e "$work/product"
