#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC only. All checkpolicy queries use the temporary, offline database.
set -euo pipefail
export LC_ALL=C
umask 077
if (( $# != 1 )) && ! [[ "${2:-}" == --vm && ( $# == 6 ||
        ( "${7:-}" == --bionic && ( $# == 9 || ( $# == 12 && "${10:-}" == --services ) ) ) ) ]]; then
    echo "Usage: $0 FEDORA_TARGETED_POLICY_35 [--vm IMAGE GEN_INIT_CPIO STATIC_PROBE STATIC_QUERY [--bionic TEST SYSTEM_IMG [--services PROJECTS PATCH]]]" >&2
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
sed -n '/^(classorder /s/))$/ service_manager))/p' "$tmp/base.cil" >"$tmp/order"
grep '^(classorder ' "$tmp/result.cil" | cmp - "$tmp/order"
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
    grep -Fq "\"$label\"" "$src/policy-query.hpp"
    printf '2\n%s\n' "$label"
done >"$tmp/contexts"
names+=(policy disk host kernel)
printf '2\n%s\n' system_u:object_r:security_t:s0 system_u:object_r:fixed_disk_device_t:s0 \
    system_u:system_r:init_t:s0 system_u:system_r:kernel_t:s0 >>"$tmp/contexts"
names+=(query query_exec)
printf '2\n%s\n' system_u:system_r:uke_android_query_t:s0 \
    system_u:object_r:uke_android_query_exec_t:s0 >>"$tmp/contexts"
names+=(registry)
printf '2\n%s\n' system_u:object_r:uke_android_manager_service_t:s0 >>"$tmp/contexts"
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
request 0 query policy security 'allowed { compute_av compute_create }'
request 0 query disk blk_file 'allowed { }'
request 0 servicemanager registry service_manager 'allowed { add }'
request 0 init registry service_manager 'allowed { find }'
request 0 apexd registry service_manager 'allowed { }'
for subject in init apexd servicemanager; do
    request 0 "$subject" query process 'allowed { }'
    request 0 "$subject" query_exec file 'allowed { }'
    request 0 "$subject" policy security 'allowed { }'
    if [[ $subject == servicemanager ]]; then
        request 0 "$subject" policy file 'allowed { read getattr map open }'
    else
        request 0 "$subject" policy file 'allowed { read getattr open }'
    fi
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
cp "$6" "$tmp/query"
if (( $# == 12 )); then
    projects=$(realpath -e "${11}")
    patch=$(realpath -e "${12}")
fi
if (( $# >= 9 )); then
    cp "$8" "$tmp/bionic"
    system=$(realpath -e "$9")
fi
qemu=$(realpath -e "$(command -v "${QEMU_SYSTEM_AARCH64:-qemu-system-aarch64}")")
compiler=$(realpath -e "$(command -v "${SECILC:-secilc}")")
sed '/uke_android_init_t uke_android_servicemanager_t (process2/s/nnp_transition nosuid_transition/nnp_transition/' \
    "$src/hosted.cil" >"$tmp/denied.cil"
if cmp -s "$src/hosted.cil" "$tmp/denied.cil"; then exit 1; fi
cd "$tmp"
cat >manifest <<'EOF'
dir /dev 0755 0 0
nod /dev/console 0600 0 0 c 5 1
nod /dev/null 0666 0 0 c 1 3
dir /sys 0755 0 0
dir /proc 0755 0 0
dir /usr 0755 0 0
dir /usr/libexec 0755 0 0
dir /svc 0755 0 0
file /init init 0755 0 0
file /entry init 0755 0 0
file /usr/libexec/uke-android-policy-query query 0755 0 0
file /svc/apexd init 0755 0 0
file /svc/servicemanager init 0755 0 0
file /svc/unlabelled init 0755 0 0
file /policy policy 0400 0 0
EOF
if (( $# >= 9 )); then
    cat >>manifest <<'EOF'
dir /system 0755 0 0
dir /system/bin 0755 0 0
dir /system/bin/bootstrap 0755 0 0
dir /system/lib64 0755 0 0
file /bionic bionic 0755 0 0
EOF
    for file in bin/apexd bin/servicemanager bin/bootstrap/linker64 \
                lib64/bootstrap/{libc,libm,libdl,libdl_android}.so \
                lib64/{libc++,libselinux,liblog,libpcre2,libpackagelistparser}.so; do
        name=${file##*/}
        debugfs -R "dump /system/$file $name" "$system"
        case $file in
            bin/bootstrap/*) echo "file /system/$file $name 0755 0 0" ;;
            bin/*) echo "file /system/$file $name 0755 0 2000" ;;
            *) echo "file /system/lib64/$name $name 0644 0 0" ;;
        esac >>manifest
    done
    sha256sum --strict -c "$tests/hosted-bionic.sha256"
    if (( $# == 12 )); then
        bash "$tests/hosted-services.sh" "$projects" "$patch" "$system"
    fi
fi
run_vm() {
    "$compiler" -M true -c 35 -o policy -f /dev/null base.cil "$1" "$tests/hosted-vm.cil"
    "$gen" manifest >initrd
    timeout -k 3 60 "$qemu" -machine virt,gic-version=3 -cpu max -smp 2 -m 1024M -accel tcg \
        -nodefaults -no-reboot -nic none -display none -monitor none -serial stdio \
        -kernel "$image" -initrd initrd \
        -append 'console=ttyAMA0 rdinit=/init enforcing=1 selinux=1 panic=-1' 2>&1 | tee serial
    grep -qF 'reboot: Power down' serial
}
run_vm "$src/hosted.cil"
grep -qF 'PASS confined query helper' serial
grep -qF 'PASS hosted enforcing transitions with NNP and nosuid' serial
if (( $# == 12 )); then
    grep -qF 'PASS real PenguinOS servicemanager replied to Binder PING_TRANSACTION' serial
    grep -qF 'PASS servicemanager refused missing and stale registration decisions' serial
    grep -qF 'PASS checkService returned manager handle and null for missing' serial
    grep -qF 'OBSERVED real apexd waiting for absent loop-control' serial
fi
if (( $# >= 9 )); then
    grep -qF 'PASS PenguinOS Bionic reads enforcing view, classes and service labels' serial
    grep -qF 'PASS mapped Bionic PID 1 received live create and access decisions' serial
    grep -qF 'PASS refused out-of-order, stale, disconnected and repeated policy requests' serial
    grep -qF 'PASS mapped PID 1 refuses incomplete policy view' serial
    grep -qF 'PASS hosted gate still requires live create and access decisions' serial
fi
run_vm denied.cil
grep -qF 'REFUSED hosted kernel policy before service exec' serial
if grep -Fq 'exec /svc/' serial; then exit 1; fi
echo "PASS missing servicemanager nosuid transition refused before either exec"
cp "$src/hosted.cil" excess.cil
echo '(allow uke_android_apexd_t uke_android_servicemanager_exec_t (file (execute)))' >>excess.cil
run_vm excess.cil
grep -qF 'REFUSED hosted kernel policy before service exec' serial
if grep -Fq 'exec /svc/' serial; then exit 1; fi
echo "PASS unexpected cross-service access refused before either exec"
sed '/^(allow uke_android_servicemanager_t uke_android_manager_service_t (service_manager (add)))/d' \
    "$src/hosted.cil" >no-registration.cil
cp "$src/hosted.cil" extra-registration.cil
echo '(allow uke_android_init_t uke_android_manager_service_t (service_manager (add)))' >>extra-registration.cil
for policy in no-registration.cil extra-registration.cil; do
    run_vm "$policy"
    grep -qF 'REFUSED hosted kernel policy before service exec' serial
    if grep -Fq 'exec /svc/' serial; then exit 1; fi
    echo "PASS refused $policy before service execution"
done
