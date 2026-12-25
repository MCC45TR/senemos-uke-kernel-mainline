#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Emit an auditable read-only check for an authenticated tablet shell.
set -euo pipefail
here=$(dirname "$(realpath -e "$0")")
test "$(grep -c '^+[[:space:]]\+RECORD([a-z]' "$here/change.patch")" = 35
cat <<'DEVICE'
set -euo pipefail
export LC_ALL=C
root=/mnt/vendor/persist
api=/sys/firmware/uke_persist
test "$(uname -m)" = aarch64
for id in xiaomi,uke qcom,sm7675; do grep -zxq "$id" /proc/device-tree/compatible; done
test "$(id -u)" = 0
test "$(getenforce)" = Enforcing
ukectl update status --json | jq -e --arg k "$(uname -r)" '
  .kernel_approval.running_kernel_approved and .kernel_approval.accepted_kernel == $k and
  .kernel_approval.phase == "stable" and .current_slot == .next_boot_slot and
  .current_slot == .gpt_selected_slot and .issues == []' >/dev/null
findmnt -n -M "$root" -t ext4 -O ro,noexec,nodev,nosuid,norecovery >/dev/null
test "$(findmnt -nr -M "$root" -o SOURCE)" = "$(readlink -e /dev/disk/by-partlabel/persist)"
test "$(blockdev --getsize64 /dev/disk/by-partlabel/persist)" = 33554432
boot=$(cat /proc/sys/kernel/random/boot_id)
seen=0
empty=0
bytes=0
verified=0
while read -r name path limit; do
    case "$limit" in
        SZ_*K) amount=${limit#SZ_}; amount=$((${amount%K} * 1024));;
        *) amount=$limit;;
    esac
    if [[ $path == latest ]]; then
        mapfile -t logs < <(find "$root/stability" -maxdepth 1 -type f -printf '%f\n' |
          grep -E '^abnormal_poweroff_[0-9]{4}-[0-9]{2}-[0-9]{2}-[0-9]{2}:[0-9]{2}:[0-9]{2}\.txt$' |sort)
        path="stability/${logs[-1]}"
    fi
    original=$root/$path
    test "$(realpath -e "$original")" = "$original"
    test -f "$original"
    test "$(stat -c %h "$original")" = 1
    size=$(stat -c %s "$original")
    (( size <= amount ))
    if (( !size )); then empty=$((empty+1)); fi
    if [[ -d $api ]]; then
        test "$(stat -c %u:%a "$api/$name")" = 0:400
        cat "$api/$name" | cmp -s - "$original"
        verified=$((verified+1))
    fi
    seen=$((seen+1))
    bytes=$((bytes+size))
done <<'RECORDS'
DEVICE
sed -nE 's/^\+[[:space:]]+RECORD\(([a-z0-9_]+), "([^"]+)", ([A-Z0-9_]+)\),$/\1 \2 \3/p;
         s/^\+[[:space:]]+RECORD\((last_abnormal_poweroff), NULL, ([A-Z0-9_]+)\),$/\1 latest \2/p' "$here/change.patch"
cat <<'DEVICE'
RECORDS
test "$seen" = 35
test "$boot" = "$(cat /proc/sys/kernel/random/boot_id)"
printf 'Source records %d, bytes %d, empty %d, kernel matches %d\n' "$seen" "$bytes" "$empty" "$verified"
if (( verified != seen )); then echo 'Physical kernel acceptance pending'; exit 3; fi
DEVICE
