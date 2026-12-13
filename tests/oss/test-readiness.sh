#!/usr/bin/bash
# SPDX-License-Identifier: MIT
# Exercise the post-identity inventory against an isolated model on the host.
set -euo pipefail
export LC_ALL=C
umask 077
cd "$(dirname "$0")"
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
release=7.3.8-36-unstable
for mode in parent candidate; do
    bash readiness.sh emit "$mode" "$release" > "$work/$mode"
    bash -n "$work/$mode"
done
for bad in '7.3.8-0-unstable' '7.3.8-36' '7.3.8-36-unstable ' '7.3.8-36-unstable;false'; do
    if bash readiness.sh emit candidate "$bad" > "$work/bad"; then exit 1; fi
    [[ ! -s $work/bad ]]
done
if bash readiness.sh emit other "$release" >/dev/null; then exit 1; fi
grep -c '^CONFIG_' "$work/candidate" | grep -Fxq 29
grep -c '^CONFIG_' "$work/parent" | grep -Fxq 15
sed '/^# SPDX-License-Identifier:/,$d' "$work/candidate" > "$work/values"
cat > "$work/check" <<'MOCK'
set -euo pipefail
shopt -s nullglob
source ./values
base=$PWD/test
modinfo() {
    case $2 in
        vermagic) echo "${abi:-$release} SMP" ;;
        signer) echo "${cert-default}" ;;
        sig_id) echo "${kind:-PKCS#7}" ;;
        *) exit 9 ;;
    esac
}
stat() { echo "${mode:-0:400}"; }
MOCK
sed -n '/^printf .*profile=/,$p' device.inc |sed 's|/sys/bus/|test/bus/|g' >> "$work/check"
cd "$work"
source ./values
[[ ${#modules[@]} == 7 ]]
mkdir -p test/bus/{auxiliary/devices/pmic,hid/drivers/xiaomi}
touch test/bus/auxiliary/devices/pmic/uke_oem_{charge_pump,fg1}_snapshot
for module in "${modules[@]}"; do
    mkdir -p "test/kernel/${module%/*}"
    touch "test/kernel/$module.zst"
done
printf '%s\n' "${options[@]}" > test/config
while read -r driver n; do
    for ((i=0; i<n; ++i)); do
        d=test/bus/mock/devices/$driver-$i
        mkdir -p "$d"
        ln -s "../../drivers/$driver" "$d/driver"
    done
done <<'BINDINGS'
ufshcd-qcom 1
ath11k 1
qcom_cliffs_cdsp_pas 1
qcom,fastrpc 1
dwc3-qcom 1
uke-audioreach-card 1
fs19xx 4
panel-xiaomi-o82 1
msm_dsi 2
msm-dp-display 1
adreno 1
uke-memlat 1
qcom-spmi-adc5-gen3 1
generic-adc-thermal 10
nt36532-uke-touch 1
qcom-smp2p-switch 2
qcom-camss-sm7675 1
uke-ov08d10 1
uke-ov13b10 1
qcom_stats 1
qcom_battmgr.pmic_glink_power_supply 1
BINDINGS
pass() { bash ./check >out; grep -q '^Inventory passed' out; }
reject() { if env "$@" bash ./check >out; then exit 1; fi; }
pass
reject abi=wrong
reject cert=
reject kind=invalid
reject mode=0:644
reject mode=123:400
mv test/bus/auxiliary/devices/pmic/uke_oem_fg1_snapshot fg1
reject
mv fg1 test/bus/auxiliary/devices/pmic/uke_oem_fg1_snapshot
mv test/bus/hid/drivers/xiaomi hid
reject
mv hid test/bus/hid/drivers/xiaomi
for f in test/bus/mock/devices/*-0/driver; do
    mv "$f" held
    reject
    mv held "$f"
done
for module in "${modules[@]}"; do
    f=test/kernel/$module.zst
    mv "$f" held
    reject
    mv held "$f"
    cp "$f" "test/kernel/$module"
    reject
    unlink "test/kernel/$module"
done
for symbol in "${options[@]}";do
    mv test/config complete
    grep -Fxv "$symbol" complete > test/config
    reject
    mv complete test/config
done
pass
echo 'PASS inventory model, binding counts, configuration, modules, modes and identity arguments'
