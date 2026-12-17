#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Host fixture for the private tmpfs prepared before systemd execs Android init.
set -Eeuo pipefail
[[ $# == 4 ]]
generator=$(realpath -e -- "$1")
dispatcher=$(realpath -e -- "$2")
init=$(realpath -e -- "$3")
work=$(realpath -m -- "$4")
mkdir -m 700 -- "$work"
cd "$work"
ln -s "$init" init-fixture
printf 'Android fixture\n' > payload
cat > android.list <<'EOF'
dir /dev 0755 0 0
file /init init-fixture 0750 0 0
file /target payload 0644 0 0 /target-alias
EOF
make_manifest() {
    "$generator" -t 0 "$1" | gzip -n > "$2.gz"
    printf 'uke-android-first-stage 1\n7.3.8-31-unstable\n%s %s %s\n8192 %064d\n' \
        "$(stat -c %s "$2.gz")" "$(gzip -dc "$2.gz" | wc -c)" "$(sha256sum < "$2.gz" | cut -d ' ' -f 1)" 0 > "$2.manifest"
}
make_manifest android.list android
sed 's/init-fixture 0750/init-fixture 0777/' android.list > writable-init.list
make_manifest writable-init.list writable

[[ $("$dispatcher" --check-android-slot-fixture 'androidboot.slot_suffix=_b rw' '') == _b ]]
[[ $("$dispatcher" --check-android-slot-fixture '' $'androidboot.slot_suffix = "_b"\n') == _b ]]
if "$dispatcher" --check-android-slot-fixture 'androidboot.slot_suffix=_a' 'androidboot.slot_suffix = "_b"'; then exit 1; fi
if "$dispatcher" --check-android-slot-fixture '' $'androidboot.slot_suffix = "_b"\nandroidboot.slot_suffix = "_b"\n'; then exit 1; fi
"$dispatcher" --check-shared-handoff-fixture 'root=PARTLABEL=linux senemos.boot=shared-v1 senemos.android_handoff=valid'
for cmdline in \
    'root=PARTLABEL=linux senemos.boot=shared-v1' \
    'root=PARTLABEL=linux senemos.android_handoff=valid' \
    'senemos.boot=shared-v1 senemos.android_handoff=valid senemos.android_handoff=valid' \
    'senemos.boot=shared-v1 senemos.android_handoff=valid senemos.boot=unexpected'; do
    if "$dispatcher" --check-shared-handoff-fixture "$cmdline"; then exit 1; fi
done

unshare -Ur -m --propagation private bash -Eeuo pipefail -c '
    "$1" --stage-android-fixture android.manifest android.gz "$PWD/android-root"
    mountpoint -q android-root
    [[ $(findmnt -nro FSTYPE -M android-root) == tmpfs ]]
    [[ $(stat -c "%u:%g:%a" android-root/init) == 0:0:750 ]]
    for path in dev proc sys run; do [[ -d android-root/$path && ! -L android-root/$path ]]; done
    cmp init-fixture android-root/init
    cmp payload android-root/target
    [[ $(stat -c %i android-root/target) == "$(stat -c %i android-root/target-alias)" ]]
    if "$1" --stage-android-fixture android.manifest android.gz "$PWD/android-root"; then exit 1; fi
    umount android-root
    if "$1" --stage-android-fixture writable.manifest writable.gz "$PWD/writable-root"; then exit 1; fi
    [[ ! -e writable-root ]]
' bash "$dispatcher"
printf '%s\n' 'Systemd Android tmpfs staging, init mode, hardlinks, cleanup and slot disagreement passed'

# Check the exact set of partition names Android init requests before
# switching PID 1. A legacy UFS path handoff has no boot partition UUID.
uuid=10000000-0000-4000-8000-0000000000ab
other=20000000-0000-4000-8000-0000000000cd
scan=("$dispatcher" --check-android-partitions-fixture sys)
mkdir -p sys/class/block
n=0
for label in linux userdata metadata super persist vbmeta_system_a vbmeta_a boot_a dtbo_a init_boot_a recovery_a vendor_boot_a boot_b misc modem_a dsp_a bluetooth_a qmcs spunvm ssd; do
    ((++n))
    dir=sys/devices/1d84000.ufshc/block/sda/sda$n
    mkdir -p "$dir"
    ln -s "$PWD/$dir" "sys/class/block/sda$n"
    echo "$n" > "$dir/partition"
    echo $((n*2048)) > "$dir/start"
    echo 2048 > "$dir/size"
    printf 'PARTNAME=%s\nMAJOR=8\nMINOR=%d\n' "$label" "$n" > "$dir/uevent"
done
echo "PARTUUID=$uuid" >> sys/class/block/sda8/uevent
echo "PARTUUID=$other" >> sys/class/block/sda13/uevent
crypto=sys/devices/1d84000.ufshc/block/sda/queue/crypto
mkdir -p "$crypto/modes"
printf 'supported\n' > "$crypto/hw_wrapped_keys"
printf '64\n' > "$crypto/max_dun_bits"
printf '64\n' > "$crypto/num_keyslots"
printf '0x1fe00\n' > "$crypto/modes/AES-256-XTS"
slot=androidboot.slot_suffix=_a
id=androidboot.boot_part_uuid
controller=androidboot.boot_devices=soc/1d84000.ufshc
alias_arg=androidboot.bootdevice=1d84000.ufshc
platform="$slot $controller $alias_arg"
"${scan[@]}" "$platform" ''
"${scan[@]}" "$slot $alias_arg" 'androidboot.boot_device = "soc/1d84000.ufshc"'
"${scan[@]}" "$slot $alias_arg $id=$uuid" "$id = \"$uuid\""
"${scan[@]}" "$slot $alias_arg" "$id = \"$uuid\""
refuse() {
    if "${scan[@]}" "$1" "$2" >err 2>&1; then echo 'Incorrect first-stage admission' >&2; exit 1; fi
    grep -Fq "$3" err
}
refuse "$slot $id=${uuid^^}" '' 'lowercase Linux PARTUUID'
refuse "$slot $id=$other" '' 'another partition'
refuse "$slot $id=$uuid" "$id = \"$other\"" 'conflicting Android boot properties'
refuse "$slot" "$id = \"\"" 'empty or repeated Android boot property'
refuse "$slot $id=$uuid $id=$uuid" '' 'empty or repeated Android boot property'
refuse "$slot $id=00000000-0000-0000-0000-000000000000" '' 'lowercase Linux PARTUUID'
refuse "$slot $id=30000000-0000-4000-8000-0000000000ef" '' 'absent from partition events'
refuse 'androidboot.slot_suffix=_b' '' 'required shared Android storage'
refuse "$slot $id=$uuid" '' 'vendor bootdevice alias'
refuse "$slot $id=$uuid androidboot.bootdevice=other" '' 'vendor bootdevice alias'
refuse "$slot $id=$uuid $alias_arg androidboot.boot_devices=soc/other" '' 'Uke UFS controller'
refuse "$slot $controller" '' 'vendor bootdevice alias'
refuse "$slot $alias_arg" '' 'Uke UFS controller'
refuse "$slot $alias_arg androidboot.boot_devices=soc/other" '' 'Uke UFS controller'
refuse "$platform" 'androidboot.boot_device = "other"' 'conflicting Android boot controllers'
for n in {6..12} {14..20}; do
    mv "sys/class/block/sda$n" detached
    refuse "$slot" '' 'required shared Android storage'
    mv detached "sys/class/block/sda$n"
done
# The vendor listener and writable FAT volumes must not overlap Fedora.
for n in 18 19 20; do
    echo 2048 > "sys/class/block/sda$n/start"
    refuse "$platform" '' 'partition roles overlap'
    echo $((n*2048)) > "sys/class/block/sda$n/start"
done
sed -i 's/PARTNAME=modem_a/PARTNAME=modem_b/' sys/class/block/sda15/uevent
refuse "$platform" '' 'required shared Android storage'
sed -i 's/PARTNAME=modem_b/PARTNAME=modem_a/' sys/class/block/sda15/uevent
# The fitted layout groups the slot images separately from super and
# vbmeta_system. A UUID still takes precedence when both fields exist.
mkdir -p sys/devices/1d84000.ufshc/block/sde
for n in {7..12}; do
    mv "sys/devices/1d84000.ufshc/block/sda/sda$n" "sys/devices/1d84000.ufshc/block/sde/sde$n"
    unlink "sys/class/block/sda$n"
    ln -s "$PWD/sys/devices/1d84000.ufshc/block/sde/sde$n" "sys/class/block/sde$n"
done
"${scan[@]}" "$platform" ''
refuse "$slot $id=$uuid" '' 'other UFS logical units'
# Follow userdata to its own LU even if the original queue is capable.
mv sys/devices/1d84000.ufshc/block/{sda/sda2,sde/sde2}
unlink sys/class/block/sda2
ln -s "$PWD/sys/devices/1d84000.ufshc/block/sde/sde2" sys/class/block/sde2
refuse "$platform" '' 'hw_wrapped_keys'
mv sys/devices/1d84000.ufshc/block/{sde/sde2,sda/sda2}
unlink sys/class/block/sde2
ln -s "$PWD/sys/devices/1d84000.ufshc/block/sda/sda2" sys/class/block/sda2
"${scan[@]}" "$platform" ''
refuse "$platform" "$id = \"$uuid\"" 'other UFS logical units'
sed -i "s/$other/$uuid/" sys/class/block/sda13/uevent
refuse "$slot $id=$uuid" '' 'ambiguous or belongs to another partition'
echo 'Android controller, split UFS, misc and exact PARTUUID checks passed'
