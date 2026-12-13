# SPDX-License-Identifier: MIT
set -euo pipefail
export LC_ALL=C
shopt -s nullglob
[[ $EUID == 0 && $(uname -m) == aarch64 && $(uname -r) == "$release" ]]
grep -zxq xiaomi,uke /proc/device-tree/compatible
grep -zxq qcom,sm7675 /proc/device-tree/compatible
[[ $(getenforce) == Enforcing && $(systemctl is-system-running) == running ]]
systemctl is-active --quiet uke-charge-protection.service
[[ ! -e /run/systemd/shutdown/scheduled ]]
if pgrep -x 'dnf|dnf5|rpm|fastboot' >/dev/null; then exit 12; fi
ukectl update status --json | jq -e --arg k "$release" '
    .complete and .running_kernel==$k and .current_slot==.next_boot_slot and
    (.current_slot=="a" or .current_slot=="b") and .pending_slot_switch==false and
    .kernel_approval.running_kernel_approved and .kernel_approval.accepted_kernel_verified and
    .kernel_approval.accepted_kernel==$k and .kernel_approval.candidate_kernel==null
' >/dev/null
base=/usr/lib/modules/$release
[[ $(rpm -qf --qf '%{NAME} %{VERSION}-%{RELEASE} %{ARCH}' "$base/config") == \
   "senemos-uke-linux-kernel-mainline-unstable-core ${release%-unstable}.fc46 aarch64" ]]
printf 'profile=%s release=%s\n' "$profile" "$release"
failed=0
for symbol in "${options[@]}"; do
    if ! grep -Fxq "$symbol" "$base/config"; then
        printf 'Missing %s\n' "$symbol"
        failed=1
    fi
done
for module in "${modules[@]}"; do
    paths=("$base/kernel/$module" "$base/kernel/$module.zst" "$base/kernel/$module.xz")
    matched=0
    for file in "${paths[@]}"; do
        [[ -f $file && ! -L $file ]] || continue
        [[ $(modinfo -F vermagic "$file") == "$release "* ]]
        [[ -n $(modinfo -F signer "$file") && $(modinfo -F sig_id "$file") == PKCS#7 ]]
        ((++matched))
    done
    if (( matched != 1 )); then
        printf 'Wrong module count %s %d\n' "$module" "$matched"
        failed=1
    fi
done
printf 'Examined %d options and %d additional modules\n' "${#options[@]}" "${#modules[@]}"
if [[ $profile == candidate ]]; then
    for attribute in uke_oem_charge_pump_snapshot uke_oem_fg1_snapshot; do
        files=(/sys/bus/auxiliary/devices/*/"$attribute")
        if (( ${#files[@]} != 1 )) || [[ $(stat -c '%u:%a' "${files[0]}") != 0:400 ]]; then
            printf 'Missing or unexpected attribute mode %s\n' "$attribute"
            failed=1
        fi
    done
    [[ -d /sys/bus/hid/drivers/xiaomi ]]
fi
# Compare the fitted board's minimum binding inventory. Auxiliary clients may
# have additional instances after DSP startup. No device identifiers are saved.
links=(/sys/bus/*/devices/*/driver)
(( ${#links[@]} ))
if ! readlink -- "${links[@]}" | awk -F/ '
    BEGIN {
        n=split("ufshcd-qcom ath11k qcom_cliffs_cdsp_pas qcom,fastrpc dwc3-qcom uke-audioreach-card fs19xx panel-xiaomi-o82 msm_dsi msm-dp-display adreno uke-memlat qcom-spmi-adc5-gen3 generic-adc-thermal nt36532-uke-touch qcom-smp2p-switch qcom-camss-sm7675 uke-ov08d10 uke-ov13b10 qcom_stats qcom_battmgr.pmic_glink_power_supply", d, " ")
        minimum["fs19xx"]=4; minimum["msm_dsi"]=2
        minimum["generic-adc-thermal"]=10; minimum["qcom-smp2p-switch"]=2
    }
    { observed[$NF]++ }
    END {
        for (i=1;i<=n;i++) {
            name=d[i]; want=minimum[name] ? minimum[name] : 1
            printf "%s %d/%d\n",name,observed[name],want
            if (observed[name]<want) failed=1
        }
        exit failed
    }'; then failed=1; fi
if ((failed)); then exit 1; fi
printf 'Inventory passed. Physical behavior requires separate tests.\n'
