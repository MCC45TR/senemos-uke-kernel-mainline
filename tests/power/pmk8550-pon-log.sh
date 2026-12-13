#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Copyright (c) 2020-2021, The Linux Foundation. All rights reserved.
# Copyright (c) 2022-2024, Qualcomm Innovation Center, Inc. All rights reserved.
# On-demand host diagnostic using the tablet's existing NVMEM providers.
# Format and event values follow Xiaomi's GPL-2.0-only pmic-pon-log.c:
# https://github.com/MiCode/Xiaomi_Kernel_OpenSource/blob/5712080a4b0c0b1a879e6d145c601c649ddaddfd/drivers/soc/qcom/pmic-pon-log.c
set -euo pipefail
export LC_ALL=C

if (( $# == 0 )); then
    printf 'Usage: %s ssh [options] user@uke\n' "$0" >&2
    exit 2
fi

snapshot=$("$@" 'bash -s' <<'REMOTE'
set -euo pipefail
export LC_ALL=C

fail() { printf '%s\n' "$1" >&2; exit 1; }
dt=/sys/firmware/devicetree/base
log=$dt/soc/pmic-pon-log
hex() { od -An -v -tx1 "$1" | tr -d ' \n'; }

tr '\0' '\n' < "$dt/compatible" | grep -Fxq xiaomi,uke || fail 'Expected xiaomi,uke.'
tr '\0' '\n' < "$dt/compatible" | grep -Fxq qcom,sm7675 || fail 'Expected qcom,sm7675.'
tr '\0' '\n' < "$log/compatible" | grep -Fxq qcom,pmic-pon-log || fail 'Missing PMIC PON log node.'
[[ $(tr '\0' '\n' < "$log/nvmem-names") == $'pon_log0\npon_log1' ]] || fail 'Unexpected PON bank order.'
phandles=$(hex "$log/nvmem")
[[ $phandles =~ ^[0-9a-f]{16}$ && ${phandles:0:8} != "${phandles:8:8}" ]] || fail 'Invalid PON bank references.'

bank0= bank1=
for device in /sys/bus/nvmem/devices/spmi_sdam*; do
    [[ -r $device/of_node/phandle && -r $device/nvmem ]] || continue
    node=$(realpath "$device/of_node")
    [[ $node == "$dt"/soc/qcom,spmi@*/qcom,pmk8550@0/sdam@* ]] || continue
    case $(hex "$node/phandle") in
        "${phandles:0:8}") [[ ! $bank0 ]] || fail 'Duplicate PON bank 0.'; bank0=$device/nvmem ;;
        "${phandles:8:8}") [[ ! $bank1 ]] || fail 'Duplicate PON bank 1.'; bank1=$device/nvmem ;;
    esac
done
[[ $bank0 && $bank1 ]] || fail 'PMK8550 PON NVMEM providers unavailable.'
[[ $(stat -Lc %s "$bank0") == 192 && $(stat -Lc %s "$bank1") == 192 ]] || fail 'Unexpected PON bank size.'

bytes() {
    dd if="$1" skip="$2" count="$3" bs="$3" iflag=skip_bytes,count_bytes status=none |
        od -An -v -tu1 -w"$3"
}

boot=$(< /proc/sys/kernel/random/boot_id)
header=$(bytes "$bank0" 69 3)
read -r extra_banks push_address push_bank <<< "$header"
[[ $extra_banks == 0 || $extra_banks == 1 ]] || fail 'Invalid PON bank count.'
[[ $push_address =~ ^[0-9]+$ && $push_bank =~ ^[0-9]+$ ]] || fail 'Short PON header.'
(( push_address >= 75 && push_address <= 191 && push_bank <= extra_banks )) || fail 'Invalid PON write pointer.'

fifo0=$(bytes "$bank0" 75 117)
fifo1=
if (( extra_banks )); then
    fifo1=$(bytes "$bank1" 75 117)
fi
[[ $header == "$(bytes "$bank0" 69 3)" ]] || fail 'PON write pointer moved during the read.'
[[ $boot == "$(< /proc/sys/kernel/random/boot_id)" ]] || fail 'Boot changed during the read.'
printf '%s\n' "$(uname -r)" "$header" "$fifo0" "$fifo1"
REMOTE
)

printf '%s\n' "$snapshot" | awk '
function fail(message) {
    print message > "/dev/stderr"
    bad = 1
    exit 1
}

function flags(value, names, result, bit, weight) {
    weight = 1
    for (bit = 1; bit <= 8; bit++) {
        if (int(value / weight) % 2)
            result = result (result ? "," : "") names[bit]
        weight *= 2
    }
    return result ? result : "none"
}

BEGIN {
    split("FAULT PON POFF ON RESET OFF FAULT WARM_RESET", states)
    split("PON_TRIGGER OTP_COPY_COMPLETE TRIM_COMPLETE XVLO_CHECK_COMPLETE PMIC_CHECK_COMPLETE RESET_TRIGGER RESET_TYPE WARM_RESET_COUNT FAULT_REASON_1_2 FAULT_REASON_3 PBS_PC_DURING_FAULT FUNDAMENTAL_RESET PON_SEQ_START PON_SUCCESS WAITING_ON_PS_HOLD", events)
    split("GP_FAULT0 GP_FAULT1 GP_FAULT2 GP_FAULT3 MBG_FAULT OVLO UVLO AVDD_RB", fault1)
    split("bit0 bit1 PMIC_RB FAULT_N FAULT_WATCHDOG PBS_NACK RESTART_PON OVERTEMP_STAGE3", fault2)
    split("GP_FAULT4 GP_FAULT5 GP_FAULT6 GP_FAULT7 GP_FAULT8 GP_FAULT9 GP_FAULT10 GP_FAULT11", fault3)
    split("bit0 bit1 bit2 bit3 FAULT_N FAULT_WATCHDOG PBS_NACK KPDPWR_OR_RESIN", s3)
    split("bit0 bit1 bit2 bit3 bit4 bit5 XVDD DVDD", pbl)
    reset[1] = "WARM_RESET"; reset[4] = "SHUTDOWN"; reset[7] = "HARD_RESET"
    pon["0084"] = "PS_HOLD"; pon["0085"] = "HARD_RESET"; pon["0086"] = "RESIN_N"
    pon["0087"] = "KPDPWR_N"; pon["0621"] = "RTC_ALARM"; pon["0640"] = "SMPL"
    pon["0202"] = pon["18a0"] = pon["2763"] = pon["31c2"] = pon["71c2"] = pon["8732"] = "USB_CHARGER"
    trigger["0080"] = "KPDPWR_N_S2"; trigger["0081"] = "RESIN_N_S2"; trigger["0082"] = "KPDPWR_AND_RESIN_S2"
    trigger["0083"] = "PMIC_WATCHDOG_S2"; trigger["0084"] = "PS_HOLD"; trigger["0085"] = "SW_RESET"
    trigger["0086"] = "RESIN_N_DEBOUNCE"; trigger["0087"] = "KPDPWR_N_DEBOUNCE"
    trigger["21e3"] = "PMIC_SID2_BCL_ALARM"; trigger["31f5"] = "PMIC_SID3_BCL_ALARM"
    trigger["11d0"] = "PMIC_SID1_OCP"; trigger["21d0"] = "PMIC_SID2_OCP"
    trigger["41d0"] = "PMIC_SID4_OCP"; trigger["51d0"] = "PMIC_SID5_OCP"
}

NR == 1 {
    if ($0 !~ /^[[:alnum:]_.+-]+$/) fail("Invalid kernel release in snapshot.")
    kernel = $0
    next
}

NR == 2 {
    if (NF != 3 || $1 !~ /^[01]$/ || $2 !~ /^[0-9]+$/ || $2 < 75 || $2 > 191 ||
        $3 !~ /^[01]$/ || $3 > $1)
        fail("Invalid PON snapshot header.")
    extra_banks = $1
    capacity = 117 * (extra_banks + 1)
    entries = int(capacity / 4)
    next_write = 117 * $3 + $2 - 75
    next
}

{
    if (NR > 4 || NF != ((NR == 3 || extra_banks) ? 117 : 0)) fail("Short or oversized PON FIFO read.")
    for (i = 1; i <= NF; i++) {
        if ($i !~ /^[0-9]+$/ || $i > 255) fail("Invalid PON FIFO byte.")
        fifo[count++] = $i + 0
    }
}

END {
    if (bad) exit 1
    if (NR < 3 || count != capacity) fail("Incomplete PON snapshot.")

    printf "PMK8550 PON log on Linux %s, oldest first\n", kernel
    printf "PON FIFO cursor: bank=%d address=%d capacity_bytes=%d\n",
        int(next_write / 117), next_write % 117 + 75, capacity
    first = (next_write + capacity - entries * 4) % capacity
    for (i = 0; i < entries; i++) {
        offset = (first + i * 4) % capacity
        state = fifo[offset]
        event = fifo[(offset + 1) % capacity]
        hi = fifo[(offset + 2) % capacity]
        lo = fifo[(offset + 3) % capacity]
        if (!(state || event || hi || lo)) continue

        data = hi * 256 + lo
        code = sprintf("%04x", data)
        label = event in events ? events[event] : sprintf("event_%02x", event)
        detail = ""
        if (event == 1 && code in pon) detail = pon[code]
        if (event == 6 && code in trigger) detail = trigger[code]
        if (event == 7 && lo in reset) detail = reset[lo]
        if (event == 8) detail = data
        if (event == 9 || (event >= 16 && event <= 28))
            detail = "reason1=" flags(lo, fault1) " reason2=" flags(hi, fault2)
        if (event >= 16 && event <= 28) label = sprintf("PMIC_SID%d_FAULT", event - 15)
        if (event == 10) detail = "reason3=" flags(lo, fault3)
        if (event == 12) detail = "pbl=" flags(hi, pbl) " s3=" flags(lo, s3)
        if (event == 32) label = "PMIC_VREG_READY_CHECK"
        printf "%02d %-10s %-22s 0x%s%s%s\n", ++reported,
            state + 1 in states ? states[state + 1] : sprintf("state_%02x", state),
            label, code, length(detail) ? " " : "", detail
    }
    printf "Events decoded: %d\n", reported
}'
