#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC fixtures for the shared kernel. Call only from a fresh private work directory.
shared_machine(){
    : "${qemu:?}"
    local prop p r
    options=(-cpu max -smp 2 -m 2G -accel tcg -nodefaults -no-reboot -nic none -display none -monitor none -serial stdio)
    machine=virt,gic-version=3,virtio-mmio-transports=1
    "$qemu" -machine "$machine,dumpdtb=virt.dtb" "${options[@]}"
    [[ $(fdtget virt.dtb /usb@1d84000 compatible) == generic-xhci &&
       $(fdtget -tx virt.dtb /flash@0 reg) == '0 0 0 800000 0 800000 0 800000' &&
       $(fdtget -tx virt.dtb /usb@1d84000 reg) == '0 1d84000 0 4000' &&
       $(fdtget -tx virt.dtb /usb@1d84000 interrupts) == '0 10 4' &&
       $(fdtget -tx virt.dtb /memory@40000000 reg) == '0 40000000 0 80000000' ]]
    # A synthetic controller name only. The guest still runs the generic xHCI driver.
    dtc -q -I dtb -O dts virt.dtb |awk '
        $1=="usb@1d84000" && $2=="{" {
            print "soc { compatible = \"simple-bus\"; #address-cells = <2>; #size-cells = <2>; ranges;"
            $1="ufshc@1d84000"; inside=1
        }
        { print }
        inside && /^[[:space:]]*};$/ { print "};";inside=0;n++ }
        END { if(n!=1 || inside)exit 1 }' |dtc -q -I dts -O dtb -o host.dtb
    for prop in interrupts reg compatible;do
        [[ $(fdtget virt.dtb /usb@1d84000 "$prop") == "$(fdtget host.dtb /soc/ufshc@1d84000 "$prop")" ]]
    done
    fdtput -t s host.dtb / compatible xiaomi,uke qcom,sm7675 qcom,cliffs linux,dummy-virt
    # Reproduce the Uke no-map layout in guest memory only.
    fdtput -c host.dtb /reserved-memory
    for p in '#address-cells' '#size-cells';do fdtput -t x host.dtb /reserved-memory "$p" 2;done
    fdtput host.dtb /reserved-memory ranges
    r=/reserved-memory/ramoops_region
    fdtput -c host.dtb "$r"
    fdtput -t s host.dtb "$r" compatible ramoops
    fdtput -t x host.dtb "$r" reg 0 a7000000 0 400000
    fdtput host.dtb "$r" no-map
    for p in record-size pmsg-size;do fdtput -t x host.dtb "$r" "$p" 100000;done
    fdtput -t x host.dtb "$r" console-size 200000
    fdtput -t x host.dtb "$r" mem-type 0
    fdtput -t x host.dtb "$r" max-reason 2
}
shared_disk(){
    : "${disk:?}" "${here:?}"
    local p ids
    local slot=$1 expected=$2
    [[ $slot == a || $slot == b ]]
    # The known Fedora test disk has a 7 GiB ext4 filesystem at 12 GiB.
    # Keep only that filesystem in a private reflink. Never pass the input to QEMU.
    sfdisk --sector-size 4096 -J "$disk"|jq -e '
        [.partitiontable.partitions[]|select(.name=="linux")|[.start,.size]]==[[3145728,1835008]]' >/dev/null
    stat -c '%d:%i:%s:%y:%z' "$disk" >before
    cp --reflink=always "$disk" guest.raw
    [[ ! guest.raw -ef "$disk" && -f guest.raw ]]
    chmod 600 guest.raw
    fallocate --punch-hole -o 0 -l 12G guest.raw
    fallocate --punch-hole -o 19G -l 1G guest.raw
    truncate -s 32G guest.raw
    read_root(){ dd if=guest.raw bs=4M skip=3072 count=1792 status=none; }
    [[ $(read_root|sha256sum|cut -d' ' -f1) == "$expected" ]]
    # Sizes below are in 4096-byte sectors. The caller may populate Android leaves.
    sfdisk -q --sector-size 4096 --no-reread --no-tell-kernel --wipe-partitions never guest.raw <<GPT
label: gpt
size=24576,name=boot_a
size=6144,name=dtbo_a
size=2048,name=init_boot_a
size=16384,name=metadata
size=25600,name=recovery_a
size=2752512,name=super
size=32,name=vbmeta_a
size=32,name=vbmeta_system_a
size=24576,name=vendor_boot_a
size=24576,name=boot_b
size=6144,name=dtbo_b
size=2048,name=init_boot_b
size=25600,name=recovery_b
size=32,name=vbmeta_b
size=32,name=vbmeta_system_b
size=24576,name=vendor_boot_b
size=1024,name=misc
size=8192,name=persist
size=1024,name=uke_boot_state
size=8,name=ssd
start=3145728,size=1835008,name=linux
start=4980736,size=3145728,name=userdata
size=8192,name=modem_$slot
size=8192,name=dsp_$slot
size=8192,name=bluetooth_$slot
size=8192,name=qmcs
size=8192,name=spunvm
GPT
    sfdisk -J --sector-size 4096 guest.raw >layout
    part(){ jq -er --arg p "$1" --arg k "$2" '.partitiontable.partitions[]|select(.name==$p)|.[$k]' layout; }
    [[ $(part linux start) == 3145728 && $(part linux size) == 1835008 && $(part uke_boot_state size) == 1024 ]]
    "${CXX:-g++}" -std=c++20 -Wall -Werror "$here/android17-penguin-state.cpp" -o seed
    ids=()
    for p in uke_boot_state linux userdata super;do ids+=("$(part "$p" uuid|tr '[:upper:]' '[:lower:]')");done
    ./seed "${ids[@]}" "$(uuidgen)"
    dd if=state of=guest.raw bs=4096 conv=notrunc seek="$(part uke_boot_state start)" status=none
}
check_route(){
    # An extra probe, an early guard or a selector out of order invalidates
    # the attempt, even when a later subsequence looks correct.
    awk '/^uke-(shared-boot|boot-selector|android-first-stage|root-guard)$/ {print}' "$1" |
        cmp -s - <(printf '%s\n' uke-shared-boot uke-boot-selector uke-boot-selector \
            uke-android-first-stage uke-boot-selector uke-root-guard)
}

# Diagnostic only, after the trusted journal check failed. Compare bytes
# without printing a console, accepting a marker or inferring authorship.
guest_archive_matches_field(){
    local count
    local -a query=(--file="$1" --quiet --no-pager --all _TRANSPORT=journal _UID=0 _GID=0
        --grep='^PStore console-ramoops-0 ')
    [[ -s $1 && -s $2 && $(stat -c%s "$2") -le 2097152 ]] || return 1
    count=$(journalctl "${query[@]}" -o json --output-fields=_UID |wc -l) || return 1
    [[ $count == 1 ]] || return 1
    # journalctl -o cat appends a newline to the binary FILE field.
    journalctl "${query[@]}" -o cat --output-fields=FILE |
        cmp -s - <(cat -- "$2" && printf '\n')
}
