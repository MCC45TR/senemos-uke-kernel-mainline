#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# On-demand host probe for the Uke UFS runtime suspend and read path.
set -euo pipefail

trace_mode=0
if [[ ${1:-} == --hibern8-trace ]]; then
    trace_mode=1
    shift
fi
if (( $# == 0 )); then
    printf 'Usage: %s ssh [options] user@uke\n' "$0" >&2
    printf '       %s --hibern8-trace ssh [options] user@uke sudo -n\n' "$0" >&2
    exit 2
fi

"$@" "bash -s -- $trace_mode" <<'REMOTE'
set -euo pipefail
export LC_ALL=C
trace_mode=$1

fail() { printf '%s\n' "$1" >&2; exit 1; }

controller=1d84000.ufshc
ufs=/sys/bus/platform/devices/$controller
freq=/sys/class/devfreq/$controller
dt=/sys/firmware/devicetree/base
tr '\0' '\n' < "$dt/compatible" | grep -Fxq xiaomi,uke || fail 'Expected xiaomi,uke.'
tr '\0' '\n' < "$dt/compatible" | grep -Fxq qcom,sm7675 || fail 'Expected qcom,sm7675.'
[[ $(realpath "$ufs/driver") == /sys/bus/platform/drivers/ufshcd-qcom ]] || fail 'Qualcomm UFS driver unavailable.'
[[ $(<"$freq/name") == "$controller" ]] || fail 'UFS devfreq instance unavailable.'

sample=
for file in /usr/lib64/libLLVM.so.*; do
    [[ -f $file && -r $file ]] || continue
    if (( $(stat -Lc %s "$file") >= 16 * 1024 * 1024 )); then
        sample=$(realpath "$file")
        break
    fi
done
[[ $sample ]] || fail 'No readable system library of at least 16 MiB.'
mount=$(findmnt -nro SOURCE,OPTIONS -T "$sample")
read -r source options <<< "$mount"
[[ $source == /dev/* && ,$options, == *,noatime,* ]] || fail 'Expected a direct block device on a noatime mount.'
block=$(realpath "$source")
[[ -b $block ]] || fail 'Sample mount source is not a block device.'
block_path=$(realpath "/sys/class/block/${block##*/}")
ufs_path=$(realpath "$ufs")
[[ $block_path == "$ufs_path"/* ]] || fail 'Sample does not reside on the Uke UFS controller.'

snapshot() {
    printf '%s\t%s\t%s\t%s' "$(<"$ufs/power/runtime_status")" "$(<"$ufs/power_info/link_state")" \
        "$(<"$ufs/power_info/gear")" "$(<"$freq/cur_freq")"
}

sleeping() { [[ $1 == $'suspended\tHIBERN8\t'* ]]; }

wait_for_hibern8() {
    local attempt current
    for ((attempt = 0; attempt < 50; attempt++)); do
        current=$(snapshot)
        if sleeping "$current"; then
            printf '%s' "$current"
            return
        fi
        sleep 0.2
    done
    printf 'UFS did not reach runtime suspend with HIBERN8. Last sample %s\n' "$current" >&2
    return 1
}

read_blocks() {
    local blocks=$1 offset=$2 marker=${3:-} result
    local -a read_command=(dd if="$sample" of=/dev/null bs=4096 skip="$offset" count="$blocks" iflag=direct)
    if [[ $marker ]]; then
        read_command=(bash -c 'printf "uke-ufs-dd %s\n" "$BASHPID" >"$1" || exit; shift; exec "$@"' \
            bash "$marker" "${read_command[@]}")
    fi
    if ! result=$(timeout 6 "${read_command[@]}" 2>&1); then
        printf '%s\n' "$result" >&2
        return 1
    fi
    [[ $result == "$blocks+0 records in"$'\n'* ]] || fail 'Short direct read.'
    printf '# %s\n' "${result##*$'\n'}"
}

read_load() {
    local index pid status=0
    local -a readers=()
    for index in 0 1 2 3; do
        read_blocks 1024 "$((index * 1024))" &
        readers+=("$!")
    done
    for pid in "${readers[@]}"; do
        wait "$pid" || status=1
    done
    return "$status"
}

trace_dev_number() {
    local major minor
    IFS=: read -r major minor < "$1/dev"
    printf '%d' "$(( (major << 20) | minor ))"
}

remove_trace_instance() {
    printf '0\n' > "$trace_instance/tracing_on"
    rmdir -- "$trace_instance"
}

validate_trace() {
    # Require a single bio from the marked dd before runtime resume and exit.
    # Extra activity before exit can make a different I/O the wake trigger.
    awk -v controller="$controller" '
        /tracing_mark_write: uke-ufs-window-begin$/ { begun++; next }
        /tracing_mark_write: uke-ufs-dd [0-9]+$/ { if (begun == 1) pid = $NF; next }
        /block_bio_queue:/ && !exits {
            bios++
            if ($1 == "dd-" pid && $(NF-4) ~ /^R/ && $(NF-1) == 8) read_queued = 1
        }
        /rpm_resume:/ && !exits { resumes++; if (read_queued) resumed = 1 }
        /ufshcd_profile_hibern8:/ && index($0, controller ": exit:") {
            exits++
            if (resumed && $(NF-3) > 0 && $NF == 0) duration = $(NF-3)
        }
        /tracing_mark_write: uke-ufs-window-end$/ { if (exits == 1) ended++ }
        END {
            if (begun != 1 || !pid || bios != 1 || resumes != 1 || exits != 1 || !ended || !duration) exit 1
            printf "# Hibern8 driver exit %s us\n", duration
        }
    ' <<< "$1"
}

trace_hibern8() {
    local tracefs=/sys/kernel/tracing device_dev disk_dev attempt valid=0 current captured event
    (( EUID == 0 )) || fail 'Hibern8 trace needs a root SSH command.'
    [[ $(findmnt -nro FSTYPE -T "$tracefs") == tracefs ]] || fail 'Tracefs is unavailable.'
    device_dev=$(trace_dev_number "$block_path")
    disk_dev=$device_dev
    if [[ -f $block_path/partition ]]; then
        disk_dev=$(trace_dev_number "${block_path%/*}")
    fi

    trace_instance=$tracefs/instances/uke-ufs-hibern8-$$
    mkdir -- "$trace_instance"
    trap remove_trace_instance EXIT
    trap 'exit 130' INT
    trap 'exit 143' TERM HUP
    printf '0\n' > "$trace_instance/tracing_on"
    printf '16\n' > "$trace_instance/buffer_size_kb"
    printf 'mono\n' > "$trace_instance/trace_clock"
    printf 'dev == %s || dev == %s\n' "$device_dev" "$disk_dev" > "$trace_instance/events/block/block_bio_queue/filter"
    printf 'name == "%s"\n' "$controller" > "$trace_instance/events/rpm/rpm_resume/filter"
    printf 'dev_name == "%s"\n' "$controller" > "$trace_instance/events/ufs/ufshcd_profile_hibern8/filter"
    for event in block/block_bio_queue rpm/rpm_resume ufs/ufshcd_profile_hibern8; do
        printf '1\n' > "$trace_instance/events/$event/enable"
    done

    for ((attempt = 1; attempt <= 6 && valid < 3; attempt++)); do
        wait_for_hibern8 >/dev/null
        : > "$trace_instance/trace"
        printf '1\n' > "$trace_instance/tracing_on"
        printf 'uke-ufs-window-begin\n' > "$trace_instance/trace_marker"
        current=$(snapshot)
        if ! sleeping "$current"; then
            printf '0\n' > "$trace_instance/tracing_on"
            printf '# Trial %s discarded. UFS woke before the read.\n' "$attempt"
            continue
        fi
        printf 'trace-pre\t%s\n' "$current"
        read_blocks 1 0 "$trace_instance/trace_marker"
        printf 'uke-ufs-window-end\n' > "$trace_instance/trace_marker"
        printf '0\n' > "$trace_instance/tracing_on"
        captured=$(< "$trace_instance/trace")
        printf '%s\n' "$captured"
        if awk -F: '/^(overrun|commit overrun|dropped events):/ && $2 != 0 { exit 1 }' \
            "$trace_instance"/per_cpu/cpu*/stats && validate_trace "$captured"; then
            valid=$((valid + 1))
        else
            printf '# Trial %s discarded. Trace loss or ambiguous read attribution.\n' "$attempt"
        fi
    done
    (( valid == 3 )) || fail 'Fewer than three attributable Hibern8 exits.'
    current=$(wait_for_hibern8)
    printf 'trace-after\t%s\n' "$current"
}

boot=$(< /proc/sys/kernel/random/boot_id)
dd --version >/dev/null
timeout --version >/dev/null
printf '# Linux %s, direct reads from %s\n' "$(uname -r)" "${sample##*/}"
printf 'phase\truntime_pm\tlink\tgear\tclock_hz\n'
if (( trace_mode )); then
    trace_hibern8
    [[ $boot == "$(< /proc/sys/kernel/random/boot_id)" ]] || fail 'Boot changed during the probe.'
    exit
fi
before=$(wait_for_hibern8)
printf 'before\t%s\n' "$before"

active_before=$(<"$ufs/power/runtime_active_time")
for ((sample_number = 0; sample_number < 5; sample_number++)); do
    current=$(snapshot)
    sleeping "$current" || fail 'UFS woke during passive sampling.'
    max_rx=$(<"$ufs/power_info/max_gear_rx")
    max_tx=$(<"$ufs/power_info/max_gear_tx")
    printf 'passive\t%s\n' "$current"
    sleep 0.1
done
active_after=$(<"$ufs/power/runtime_active_time")
[[ $active_before == "$active_after" ]] || fail 'UFS accumulated active time during passive sampling.'
printf '# Cached maximum gear RX=%s TX=%s, runtime active time %s -> %s ms\n' \
    "$max_rx" "$max_tx" "$active_before" "$active_after"

current=$(snapshot)
sleeping "$current" || fail 'UFS woke before the first direct read.'
printf 'first-read-pre\t%s\n' "$current"
read_blocks 1 0
printf 'first-read-post\t%s\n' "$(snapshot)"

read_load &
reader=$!
for ((sample_number = 0; sample_number < 40; sample_number++)); do
    printf 'load\t%s\n' "$(snapshot)"
    kill -0 "$reader" 2>/dev/null || break
    sleep 0.02
done
wait "$reader"

after=$(wait_for_hibern8)
[[ $boot == "$(< /proc/sys/kernel/random/boot_id)" ]] || fail 'Boot changed during the probe.'
printf 'after\t%s\n' "$after"
REMOTE
