#!/usr/bin/env bash
set -euo pipefail

test "$(uname -m)" = aarch64
tr '\000' '\n' < /proc/device-tree/compatible | grep -Fx xiaomi,uke >/dev/null

case $# in
    1)
        boot=$(</proc/sys/kernel/random/boot_id)
        online=$(</sys/devices/system/cpu/online)
        release=$(uname -r)
        output=$1
        source=live-kernel-journal
        ;;
    4)
        [[ $1 == --retained && $2 =~ ^[a-f0-9]{32}$ && $3 =~ ^[0-9]+\.[0-9]+\.[0-9]+-[A-Za-z0-9._-]+$ ]] || exit 64
        boot=$2
        online=unknown
        release=$3
        output=$4
        source=retained-kernel-journal
        ;;
    *)
        echo 'Usage: collect-uke-el-entry.sh [--retained BOOT_ID EXPECTED_RELEASE] NEW_DIRECTORY' >&2
        exit 64
        ;;
esac

umask 077
mkdir -- "$output"
here=$(cd -- "$(dirname -- "$0")" && pwd -P)
journalctl -k --boot="$boot" --output=cat --no-pager \
    --grep='^Linux version |^UKE_EL_ENTRY|^smp: Brought up |^CPU: (All CPU\(s\) started|CPUs started in inconsistent modes)' |
    awk '/^Linux version / { if (++releases<=2) print; next }
         /^smp: Brought up / { if (!done && ++startup<=2) print; next }
         /^CPU:/ { if (++summaries<=2) print; done=1 }
         /^UKE_EL_ENTRY/ && !done { if (++count<=9) print }' > "$output/entry.log"

if [[ $source == live-kernel-journal ]]; then
    test "$(</proc/sys/kernel/random/boot_id)" = "$boot"
    test "$(</sys/devices/system/cpu/online)" = "$online"
    test "$(uname -r)" = "$release"
else
    test "$(awk '/^Linux version / {print $3}' "$output/entry.log")" = "$release"
fi

# Hash the kernel's UUID representation in both modes so the digest joins
# the same boot even when journalctl supplied the compact ID.
id=${boot//-/}
digest=$(printf '%s-%s-%s-%s-%s\n' "${id:0:8}" "${id:8:4}" "${id:12:4}" \
    "${id:16:4}" "${id:20:12}" | sha256sum)
startup_count=$(awk '/^smp: Brought up [0-9]+ nodes?, [1-8] CPUs?$/ {count=$6; seen++}
    END {if (seen==1) print count; else print "null"}' "$output/entry.log")
bash "$here/parse-uke-el-entry.sh" "${digest%% *}" "$online" "$output/entry.log" |
    jq --arg release "$release" --arg source "$source" --argjson startup "$startup_count" \
        '. + {kernel_release: $release, evidence_source: $source, startup_online_count: $startup}' \
    > "$output/entry.json"
