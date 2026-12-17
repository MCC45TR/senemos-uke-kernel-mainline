#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 2 ]] || { echo "Usage: ${0##*/} DISPATCHER NEW_OUTPUT" >&2; exit 2; }
dispatcher=$(realpath -e -- "$1")
mkdir -- "$2"
cd -- "$2"

blocks=sys/class/block
disk=sys/devices/platform/1d84000.ufshc/host0/target0:0:0/0:0:0:0/block/sda
mkdir -p -- "$blocks" "$disk"
make_partition() {
    local number=$1 label=$2 start=$3 size=$4
    local path=$disk/sda$number
    mkdir -- "$path"
    ln -s -- "../../${path#sys/}" "$blocks/sda$number"
    printf '%s\n' "$number" > "$path/partition"
    printf '%s\n' "$start" > "$path/start"
    printf '%s\n' "$size" > "$path/size"
    printf 'MAJOR=8\nMINOR=%s\nPARTNAME=%s\n' "$number" "$label" > "$path/uevent"
}
make_partition 1 linux 2048 262144
make_partition 2 userdata 264192 262144
make_partition 3 metadata 526336 131072
make_partition 4 super 657408 524288
make_partition 5 persist 1181696 16384
crypto=$disk/queue/crypto
mkdir -p "$crypto/modes"
printf 'supported\n' > "$crypto/hw_wrapped_keys"
printf '64\n' > "$crypto/num_keyslots"
printf '64\n' > "$crypto/max_dun_bits"
printf '0x1fe00\n' > "$crypto/modes/AES-256-XTS"

truncate -s 64M fedora userdata metadata
mkfs.ext4 -q -L UKE_LINUX fedora
mkfs.f2fs -q -f metadata
check=("$dispatcher" --check-android-storage sys fedora userdata metadata)
"${check[@]}"

reject() {
    local name=$1 message=$2
    if "${check[@]}" > "$name.log" 2>&1; then
        printf 'Accepted unsafe Android storage case %s\n' "$name" >&2
        exit 1
    fi
    grep -Fq -- "$message" "$name.log"
}

# A software fallback and the module setting cannot establish that
# userdata itself supports the Android wrapped-key profile.
mv "$crypto/hw_wrapped_keys" saved
printf 'supported\n' > "$crypto/raw_keys"
reject raw-only 'hw_wrapped_keys'
mv saved "$crypto/hw_wrapped_keys"
for field in hw_wrapped_keys num_keyslots max_dun_bits modes/AES-256-XTS; do
    mv "$crypto/$field" saved
    case "$field" in
        hw_wrapped_keys) printf 'unsupported\n';;
        num_keyslots) printf '0\n';;
        max_dun_bits) printf '32\n';;
        modes/*) printf '0x1ee00\n';;
    esac > "$crypto/$field"
    reject "incompatible-${field##*/}" "$field"
    cat saved saved > "$crypto/$field"
    reject "repeated-${field##*/}" "$field"
    mv saved "$crypto/$field"
done
for bad in '-1' '64garbage' '4294967296' '0x40'; do
    printf '%s\n' "$bad" > "$crypto/max_dun_bits"
    reject "invalid-dun-$bad" 'max_dun_bits'
done
printf '64\n' > "$crypto/max_dun_bits"
"${check[@]}"
mv -- "$blocks/sda1" linux-link
reject missing-fedora 'separate linux, userdata, metadata, super and persist partitions are required'
mv -- linux-link "$blocks/sda1"
mv -- "$blocks/sda5" persist-link
reject missing-persist 'separate linux, userdata, metadata, super and persist partitions are required'
mv -- persist-link "$blocks/sda5"
printf '1181695\n' > "$disk/sda5/start"
reject persist-overlap 'partition roles overlap'
printf '1181696\n' > "$disk/sda5/start"
printf '2049\n' > "$disk/sda2/start"
reject overlap 'partition roles overlap'
printf '264192\n' > "$disk/sda2/start"
make_partition 6 linux 1198080 262144
reject duplicate 'ambiguous or non-Uke partition: linux'
unlink -- "$blocks/sda6"
mv -- "$disk/sda4" sys
ln -sfn -- ../../sda4 "$blocks/sda4"
reject foreign-controller 'ambiguous or non-Uke partition: super'
mv -- sys/sda4 "$disk"
ln -sfn -- "../../${disk#sys/}/sda4" "$blocks/sda4"

for offset in 0 16384 32768 65536 131072 262144 524288 1048576 2097152 4194304; do
    if ((offset == 0)); then header=LUKS; else header=SKUL; fi
    for device in userdata metadata; do
        printf '%s\xba\xbe' "$header" | dd of="$device" bs=1 seek="$offset" conv=notrunc status=none
        reject "encrypted-$device-$offset" 'Android storage contains a LUKS header'
        dd if=/dev/zero of="$device" bs=1 count=6 seek="$offset" conv=notrunc status=none
    done
done
"${check[@]}"

mkfs.ext4 -q -F -L UKE_LINUX userdata
reject fedora-userdata 'userdata has an existing Linux filesystem signature'
truncate -s 0 userdata
truncate -s 64M userdata
mkfs.f2fs -q -f -l UKE_LINUX userdata
reject f2fs-fedora-userdata 'userdata contains a UKE_LINUX F2FS volume'
mkfs.f2fs -q -f -l androiddata userdata
"${check[@]}"

truncate -s 0 metadata
truncate -s 64M metadata
mkfs.ext4 -q -F metadata
reject ext4-metadata 'metadata is missing the required F2FS filesystem signature'
mkfs.f2fs -q -f -l UKE_LINUX metadata
reject f2fs-fedora-metadata 'metadata contains a UKE_LINUX F2FS volume'
mkfs.f2fs -q -f metadata
mkfs.ext4 -q -F -L other fedora
reject unprovisioned-fedora 'linux is missing the provisioned Fedora root signature'
