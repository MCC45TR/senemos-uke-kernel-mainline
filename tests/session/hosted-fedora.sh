#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC only. All checkpolicy queries use the temporary, offline database.
set -euo pipefail
export LC_ALL=C
umask 077
if (( $# != 1 )) && ! [[ $# == 5 && $2 == --vm ]]; then
    echo "Usage: $0 FEDORA_TARGETED_POLICY_35 [--vm IMAGE GEN_INIT_CPIO STATIC_PROBE]" >&2
    exit 2
fi
tests=$(cd "$(dirname "$0")" && pwd)
src=$tests/../../boot/session
tmp=$(realpath -e "$(mktemp -d)")
trap 'find "$tmp" -depth -delete' EXIT
checkpolicy -b -M -C -o "$tmp/base.cil" "$1"
grep -Fxq '(policycap nnp_nosuid_transition)' "$tmp/base.cil"
"${SECILC:-secilc}" -M true -c 35 -o "$tmp/combined" -f /dev/null \
    "$tmp/base.cil" "$src/hosted.cil"
checkpolicy -b -M -C -o "$tmp/result.cil" "$tmp/combined"
grep -Fxq '(policycap nnp_nosuid_transition)' "$tmp/result.cil"
if grep -q '^(typepermissive uke_android_' "$tmp/result.cil"; then
    echo "Permissive Android domain" >&2
    exit 1
fi

# Resolve SIDs from contexts instead of assuming a fixed initial SID count.
# checkpolicy -d commands used here are 2 (context), 3 (transition), 0 (AV).
declare -A sid
names=(init apexd apexd_exec servicemanager servicemanager_exec)
for name in "${names[@]}"; do
    role=system_r
    if [[ $name == *_exec ]]; then role=object_r; fi
    label="system_u:${role}:uke_android_${name}_t:s0"
    grep -Fq "\"$label\"" "$src/android/hosted-policy.hpp"
    printf '2\n%s\n' "$label"
done >"$tmp/contexts"
names+=(policy disk host kernel)
printf '2\n%s\n' system_u:object_r:security_t:s0 system_u:object_r:fixed_disk_device_t:s0 \
    system_u:system_r:init_t:s0 system_u:system_r:kernel_t:s0 >>"$tmp/contexts"
query() {
    { cat "$tmp/contexts" "$@"; echo q; } | checkpolicy -b -M -d "$tmp/combined"
}
query >"$tmp/lookup"
mapfile -t ids < <(sed -nE 's/^sid ([1-9][0-9]*)$/\1/p' "$tmp/lookup")
[[ ${#ids[@]} == "${#names[@]}" ]]
[[ $(printf '%s\n' "${ids[@]}" | sort -u | wc -l) == "${#names[@]}" ]]
for i in "${!names[@]}"; do sid[${names[i]}]=${ids[i]}; done

expected=()
requests=()
request() {
    local command=$1 from=$2 to=$3 class=$4 result=$5
    printf '%s\n%s\n%s\n%s\n' "$command" "${sid[$from]}" "${sid[$to]}" "$class" >>"$tmp/queries"
    requests+=("$from -> $to ($class)")
    expected+=("$result")
}
for service in apexd servicemanager; do
    exe=${service}_exec
    request 3 init "$exe" process "sid ${sid[$service]}"
    request 0 init "$service" process 'allowed { transition }'
    request 0 init "$service" process2 'allowed { nnp_transition nosuid_transition }'
    request 0 "$service" init fd 'allowed { use }'
    request 0 init "$exe" file 'allowed { read getattr map execute open }'
    request 0 "$service" "$exe" file 'allowed { read getattr map execute open entrypoint }'
done
request 0 apexd servicemanager_exec file 'allowed { }'
request 0 servicemanager apexd_exec file 'allowed { }'
for subject in init apexd servicemanager; do
    request 0 "$subject" policy security 'allowed { }'
    request 0 "$subject" policy file 'allowed { }'
    request 0 "$subject" disk blk_file 'allowed { }'
    request 0 "$subject" host process 'allowed { }'
    request 0 "$subject" kernel process 'allowed { }'
done
query "$tmp/queries" >"$tmp/answers"
mapfile -t answers < <(grep -E '^(sid |allowed )' "$tmp/answers")
[[ ${#answers[@]} == $((${#ids[@]} + ${#expected[@]})) ]]
for i in "${!ids[@]}"; do [[ ${answers[i]} == "sid ${ids[i]}" ]]; done
for i in "${!expected[@]}"; do
    observed=${answers[i+${#ids[@]}]}
    printf '%s %s\n' "${requests[i]}" "$observed"
    if [[ $observed != "${expected[i]}" ]]; then
        echo "Expected ${expected[i]}" >&2
        exit 1
    fi
done
echo "PASS Fedora offline transitions and access checks (${#expected[@]})"

if (( $# == 1 )); then exit 0; fi
image=$(realpath -e "$3")
gen=$(realpath -e "$4")
cp "$5" "$tmp/init"
qemu=$(realpath -e "$(command -v "${QEMU_SYSTEM_AARCH64:-qemu-system-aarch64}")")
"${SECILC:-secilc}" -M true -c 35 -o "$tmp/policy" -f /dev/null \
    "$tmp/base.cil" "$src/hosted.cil" "$tests/hosted-vm.cil"
cd "$tmp"
cat >manifest <<'EOF'
dir /dev 0755 0 0
nod /dev/console 0600 0 0 c 5 1
dir /sys 0755 0 0
dir /proc 0755 0 0
dir /selinux 0700 0 0
dir /svc 0755 0 0
file /init init 0755 0 0
file /entry init 0755 0 0
file /svc/apexd init 0755 0 0
file /svc/servicemanager init 0755 0 0
file /svc/unlabelled init 0755 0 0
file /policy policy 0400 0 0
EOF
"$gen" manifest >initrd
timeout -k 3 60 "$qemu" -machine virt,gic-version=3 -cpu max -smp 2 -m 1024M -accel tcg \
    -nodefaults -no-reboot -nic none -display none -monitor none -serial stdio \
    -kernel "$image" -initrd initrd \
    -append 'console=ttyAMA0 rdinit=/init enforcing=1 selinux=1 panic=-1' 2>&1 | tee serial
grep -qF 'PASS hosted enforcing transitions with NNP and nosuid' serial
grep -qF 'reboot: Power down' serial
