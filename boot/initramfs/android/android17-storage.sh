#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC only. Stage product sources or read the matching unmounted ext4 images.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 5 && ($1 == prepare || $1 == verify-images || $1 == first-stage) ]] || {
    echo "Usage: $0 prepare|verify-images|first-stage PROFILE PROFILE_SHA256 INPUT_DIRECTORY NEW_OUTPUT" >&2
    exit 2
}
mode=$1 profile=$2 pin=$3 input=$(realpath -e -- "$4") out=$5
[[ -d $input && ! -e $out && ! -L $out && $pin =~ ^[0-9a-f]{64}$ ]]
work=$(mktemp -d -- "$out.work.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
result=$work/result
mkdir "$result"
fail() { echo "$*" >&2; exit 1; }
digest() { sha256sum < "$1" | cut -d' ' -f1; }
verify() {
    [[ $2 =~ ^[0-9a-f]{64}$ && $(digest "$1") == "$2" ]] || fail "Unexpected digest for $(basename "$1")"
}
copy_input() {
    local name=$1 target=$2 expected=$3
    [[ $(realpath -e -- "$input/$name") == "$input/$name" && -f $input/$name &&
        -s $input/$name && $(stat -c%s "$input/$name") -le 262144 ]] || fail "Invalid input $name"
    cp -- "$input/$name" "$target"
    verify "$target" "$expected"
}
[[ -f $profile && ! -L $profile && $(stat -c%s "$profile") -le 65536 ]]
cp -- "$profile" "$work/profile.json"
profile=$work/profile.json
verify "$profile" "$pin"
jq -es 'length==1 and (.[0] | .schema_version==1 and .device=="uke" and .android_api==37)' "$profile" >/dev/null
value() { jq -er "$1" "$profile"; }
early_hash=$(value '.first_stage_fstab_sha256')
source_hash=$(value '.files["fstab.qcom"]')
files=(init.qcom.rc init.target.rc)
policy=$(value '.second_stage.policy // "legacy"')
case $policy in
    legacy) prefix=vendor/etc/init/hw/ ;;
    uke-lineage24-v1)
        prefix=
        files=(odm/etc/init/init.{awinic,cirrus,foursemi,sia91xx}.rc
               odm/etc/init/vendor.xiaomi.hw.touchfeature-service.rc
               vendor/etc/init/feature_enabler_client.rc
               vendor/etc/init/hw/init.{qcom,qti.kernel,target}.rc
               vendor/etc/init/init.vendor.sensors.rc)
        jq -e --args '.second_stage | (.source|keys)==$ARGS.positional and
            (.product|keys)==$ARGS.positional' "${files[@]}" < "$profile" >/dev/null
        ;;
    *) fail "Unsupported storage policy" ;;
esac
if [[ $mode != verify-images ]]; then
    copy_input fstab.qcom "$work/fstab.qcom" "$source_hash"
    mkdir "$result/first_stage_ramdisk"
    early=$result/first_stage_ramdisk/fstab.qcom
    sed -E -e '/^system[[:space:]]+\/system[[:space:]]/s/,avb_keys=[^,[:space:]]+$//' \
        -e 's/,formattable(,|$)/\1/g' \
        -e '\|/mnt/vendor/persist[[:space:]]| {s/noatime,nosuid,nodev,barrier=1/ro,noload,noatime,nosuid,nodev/;s/wait,check$/wait/;}' \
        "$work/fstab.qcom" > "$early"
    [[ $(digest "$early") == "$early_hash" ]] || fail 'Unexpected first-stage fstab'
fi

# The producer keeps the firmware-only charger path. Never alter services
# or redirect private calibration writes to a writable replacement tree.
check_vendor() {
    local etc=$1/vendor/etc name
    local -a scripts=()
    verify "$etc/fstab.qcom" "$early_hash"
    verify "$etc/charger_fw_fstab.qti" "$(value '.second_stage["charger_fw_fstab.qti"]')"
    awk 'NF && $1 !~ /^#/ {
        if (NF != 5 || $1 != "/dev/block/bootdevice/by-name/modem" || $2 != "/vendor/firmware_mnt" ||
            $3 != "vfat" || $4 !~ /^ro,/ || $4 ~ /,rw(,|$)/ || $5 != "wait,slotselect") bad=1
        rows++
    } END {exit bad || rows != 1}' "$etc/charger_fw_fstab.qti" || fail "Unexpected charger mount policy"
    for name in "${files[@]}"; do
        verify "$1/$prefix$name" "$(value ".second_stage.product[\"$name\"]")"
        scripts+=("$1/$prefix$name")
    done
    awk -v policy="$policy" '
        FNR==1 {trigger=""}
        /^[ \t]*(#|$)/ {next}
        $0 ~ /[ \t](\/mnt\/vendor)?\/persist([\/ \t]|$)/ {bad=1}
        policy!="legacy" && /\/(rescue|logfs|dev\/block\/sd[a-z][0-9]+)([\/ \t]|$)/ {bad=1}
        $1=="on" {trigger=$2}
        $1=="mount_all" {
            if (NF!=3) bad=1
            if ($2=="/vendor/etc/fstab.qcom" && trigger=="fs" && $3=="--early") early++
            else if ($2=="/vendor/etc/fstab.qcom" && trigger=="late-fs" && $3=="--late") late++
            else if ($2=="/vendor/etc/charger_fw_fstab.qti" && trigger=="init" && $3=="--early") charger++
            else bad=1
        }
        END {exit bad || early!=1 || late!=1 || charger!=1}
    ' "${scripts[@]}" || fail "Unexpected vendor init storage commands"
}

if [[ $mode == prepare ]]; then
    etc=$result/vendor/etc
    mkdir -p "$etc/init/hw"
    copy_input vendor/etc/fstab.qcom "$work/vendor-fstab" "$source_hash"
    cmp "$work/fstab.qcom" "$work/vendor-fstab"
    cp -- "$early" "$etc/fstab.qcom"
    copy_input vendor/etc/charger_fw_fstab.qti "$etc/charger_fw_fstab.qti" "$(value '.second_stage["charger_fw_fstab.qti"]')"
    outputs=(first_stage_ramdisk/fstab.qcom vendor/etc/{fstab.qcom,charger_fw_fstab.qti})
    for name in "${files[@]}"; do
        path=$prefix$name
        outputs+=("$path")
        mkdir -p "$result/${path%/*}"
        copy_input "$path" "$work/source" "$(value ".second_stage.source[\"$name\"]")"
        if [[ $policy == uke-lineage24-v1 ]]; then
            awk -f "$(dirname -- "$0")/android17-lineage-storage.awk" "$work/source" > "$result/$path"
            continue
        fi
        awk '
            $1 ~ /^(chmod|chown|restorecon_recursive|mkdir)$/ &&
            $0 ~ /[ \t](\/mnt\/vendor)?\/persist([\/ \t]|$)/ {next}
            {print}
        ' "$work/source" > "$result/$path"
    done
    check_vendor "$result"
    (cd "$result"; chmod 0644 "${outputs[@]}"; sha256sum "${outputs[@]}" > SHA256SUMS)
fi

# Keep a single read-only file description for hashing and every debugfs
# query. Inputs must be immutable, final raw logical images, never devices.
read_ext() {
    local command=$1 destination=$2
    (ulimit -f 512; debugfs -R "$command" /proc/self/fd/8) > "$destination" 2>"$work/ext.log"
    if grep -qv '^debugfs [0-9]' "$work/ext.log"; then fail "Cannot read $part $command"; fi
}
extract() {
    local path=$1 dest=$2
    read_ext "stat $path" "$work/stat"
    grep -Eq '^Inode: +[0-9]+ +Type: regular +Mode: +0644 ' "$work/stat" || fail "Invalid mode for $path"
    grep -Eq '^User: +0 +Group: +0 ' "$work/stat" || fail "Invalid owner for $path"
    read_ext "cat $path" "$dest"
}
if [[ $mode == verify-images ]]; then
    etc=$work/vendor/etc
    mkdir -p "$etc/init/hw"
    for part in vendor odm; do
        image=$input/$part.img
        [[ -f $image && ! -L $image && -s $image && $(stat -c%s "$image") -le 4294967296 ]] ||
            fail "Expected raw $part.img"
        exec 8< "$image"
        verify /proc/self/fd/8 "$(value ".logical_partitions.$part")"
        read_ext 'ls -p /etc' "$work/list"
        # AOSP checks ODM before vendor. Do not accept an unreviewed
        # alternate fstab or another boot property suffix on this product.
        awk -F/ -v part="$part" '
            $6=="." && $3 ~ /^04/ {dir++}
            $6 ~ /^fstab[.]/ {if (part!="vendor" || $6!="fstab.qcom") bad=1; tables++}
            END {exit bad || dir!=1 || tables!=(part=="vendor" ? 1 : 0)}
        ' "$work/list" || fail "Unexpected $part fstab selection"
        if [[ $part == vendor ]]; then
            for name in fstab.qcom charger_fw_fstab.qti; do
                extract "/etc/$name" "$etc/$name"
            done
        fi
        for name in "${files[@]}"; do
            path=$prefix$name
            [[ $path == "$part/"* ]] || continue
            mkdir -p "$work/${path%/*}"
            extract "/${path#*/}" "$work/$path"
        done
        exec 8<&-
    done
    check_vendor "$work"
    jq -e --arg pin "$pin" '{
        schema_version:1, scope:"uke-android17-vendor-storage", profile_sha256:$pin,
        vendor_sha256:.logical_partitions.vendor, odm_sha256:.logical_partitions.odm,
        fstab_sha256:.first_stage_fstab_sha256, init_sha256:.second_stage.product,
        charger_fstab_sha256:.second_stage["charger_fw_fstab.qti"]
    }' "$profile" > "$result/vendor-storage.json"
fi
mv -nT -- "$result" "$out"
[[ ! -e $result ]]
