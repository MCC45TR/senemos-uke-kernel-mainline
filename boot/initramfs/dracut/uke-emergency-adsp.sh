#!/usr/bin/bash
# SPDX-License-Identifier: MIT
set -euo pipefail
umask 077

adsp_refuse() { printf 'Uke emergency USB: %s\n' "$*" >&2; return 1; }

boot_slot() {
    local word slot=''
    local -a words
    read -r -a words <<< "$1"
    for word in "${words[@]}"; do
        case $word in
            androidboot.slot_suffix=_a|androidboot.slot_suffix=_b)
                [[ -z $slot ]] || return 1
                slot=${word##*_};;
            androidboot.slot_suffix=*) return 1;;
        esac
    done
    printf '%s\n' "$slot"
}

bootconfig_slot() {
    local key value slot=''
    while IFS='=' read -r key value; do
        [[ ${key//[[:space:]]/} == androidboot.slot_suffix ]] || continue
        [[ -z $slot ]] || return 1
        case ${value//[[:space:]]/} in
            '"_a"') slot=a;;
            '"_b"') slot=b;;
            *) return 1;;
        esac
    done
    printf '%s\n' "$slot"
}

running_boot_slot() {
    local cmdline dt='' config='' selected chosen=/sys/firmware/devicetree/base/chosen/bootargs
    cmdline=$(boot_slot "$(< /proc/cmdline)") || return 1
    if [[ -r $chosen ]]; then
        dt=$(boot_slot "$(tr -d '\000' < "$chosen")") || return 1
    fi
    if [[ -r /proc/bootconfig ]]; then
        config=$(bootconfig_slot < /proc/bootconfig) || return 1
    fi
    selected=${cmdline:-${dt:-$config}}
    [[ ( -z $dt || $dt == "$selected" ) && ( -z $config || $config == "$selected" ) ]] || return 1
    printf '%s\n' "$selected"
}

modem_device() {
    local label=$1 metadata node selected='' dev major minor
    for metadata in /sys/class/block/*/uevent; do
        [[ -r $metadata ]] && grep -Fxq "PARTNAME=$label" "$metadata" || continue
        [[ -z $selected ]] || return 1
        selected=${metadata%/uevent}
    done
    [[ -n $selected ]] || return 1
    node=$(readlink -e "$selected") || return 1
    [[ $node == /sys/devices/platform/soc/1d84000.ufshc/*/block/*/* && -r $node/partition ]] || return 1
    [[ $(readlink -e /sys/devices/platform/soc/1d84000.ufshc/driver) == \
       /sys/bus/platform/drivers/ufshcd-qcom ]] || return 1
    dev=/dev/${node##*/}
    [[ -b $dev ]] || return 1
    read -r major minor < <(stat -Lc '%t %T' "$dev")
    [[ $((16#$major)):$((16#$minor)) == "$(< "$node/dev")" ]] || return 1
    printf '%s\n' "$dev"
}

stage_adsp() {
    local firmware=$1 output=$2 manifest=$3 name bytes hash source count=0 total=0
    while read -r hash bytes name; do
        [[ $hash =~ ^[a-f0-9]{64}$ && $bytes =~ ^[1-9][0-9]{0,7}$ &&
           $name =~ ^adsp(_dtb)?[.](mdt|b[0-9][0-9])$ ]] || return 1
        source=$firmware/$name
        [[ -f $source && ! -L $source && $(stat -c %s "$source") == "$bytes" ]] || return 1
        ((count+=1, total+=bytes))
        ((count <= 56 && total <= 25829350)) || return 1
        # Hash the bytes that will be visible to PAS. The other bank is only read.
        if [[ -n $output ]]; then
            [[ ! -e $output/$name ]] || return 1
            install -m644 -- "$source" "$output/$name" || return 1
            source=$output/$name
        fi
        printf '%s  %s\n' "$hash" "$source" | sha256sum --check --strict --status || return 1
    done < "$manifest"
    [[ $count == 56 && $total == 25829350 ]]
}

read_modem_adsp() (
    local device=$1 output=$2 manifest=$3 directory
    directory=$(mktemp -d /run/uke-emergency-modem.XXXXXXXX)
    trap "rmdir -- '$directory'" EXIT
    mount -t vfat -o ro,nosuid,nodev,noexec,umask=0077 -- "$device" "$directory" || exit 1
    trap "umount -- '$directory'; rmdir -- '$directory'" EXIT
    stage_adsp "$directory/image/adsp" "$output" "$manifest" || exit 1
    umount -- "$directory" || exit 1
    trap "rmdir -- '$directory'" EXIT
)

main() {
    local manifest=/usr/libexec/senemos-uke/emergency-adsp.sha256
    local compatible=/sys/firmware/devicetree/base/compatible
    local slot device other staged state attempt
    [[ -r $compatible ]] || return 0
    tr '\000' '\n' < "$compatible" | grep -Fxq xiaomi,uke || return 0
    tr '\000' '\n' < "$compatible" | grep -Fxq qcom,sm7675 || return 0
    [[ ! -e /sys/module/qcom_q6v5_pas ]] || return 0
    slot=$(running_boot_slot) || { adsp_refuse 'ambiguous boot slot'; return 1; }
    # When the bootloader omits the slot, both banks must carry the same admitted cohort.
    device=$(modem_device "modem_${slot:-a}") || { adsp_refuse 'selected physical modem partition unavailable'; return 1; }
    staged=$(mktemp -d /usr/lib/.uke-emergency-adsp.XXXXXXXX)
    trap "find '$staged' -depth -delete" EXIT
    if [[ -z $slot ]]; then
        other=$(modem_device modem_b) || { adsp_refuse 'boot slot is unknown and the second modem bank is unavailable'; return 1; }
        [[ $device != "$other" ]] && read_modem_adsp "$other" '' "$manifest" ||
            { adsp_refuse 'boot slot is unknown and the second modem bank does not match'; return 1; }
    fi
    read_modem_adsp "$device" "$staged" "$manifest" ||
        { adsp_refuse 'the selected OEM ADSP firmware could not be verified'; return 1; }
    [[ ! -L /usr/lib/firmware ]] || { adsp_refuse 'unexpected initramfs firmware path'; return 1; }
    [[ ! -L /usr/lib/firmware/updates ]] || { adsp_refuse 'unexpected initramfs firmware update path'; return 1; }
    mkdir -p /usr/lib/firmware
    chmod 755 "$staged"
    mv -T -- "$staged" /usr/lib/firmware/updates
    trap - EXIT
    # The initramfs install rule blocks every ordinary PAS modprobe until here.
    modprobe --ignore-install qcom_q6v5_pas
    for ((attempt=0; attempt<10; attempt++)); do
        for state in /sys/class/remoteproc/remoteproc*/state; do
            [[ -r $state && $(< "${state%/state}/name") == adsp ]] || continue
            [[ $(< "$state") == running && -d /sys/class/typec/port0 ]] || continue
            printf 'Uke emergency USB: ADSP and the Type-C port are ready\n'
            return 0
        done
        sleep 0.5
    done
    adsp_refuse 'ADSP or the Type-C port did not become ready'
}

if [[ ${BASH_SOURCE[0]} == "$0" ]]; then main "$@"; fi
