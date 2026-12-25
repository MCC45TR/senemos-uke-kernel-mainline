#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Send over an existing authenticated root shell. No files are created on target.
set -euo pipefail
export LC_ALL=C
cd /sys/firmware/devicetree/base
grep -zFxq xiaomi,uke compatible
grep -zFxq qcom,sm7675 compatible
kernel=$(uname -r)
boot=$(sha256sum /proc/sys/kernel/random/boot_id | cut -c1-16)
soc=$(cat /sys/devices/soc0/soc_id)
panel=$(tr '\0 ' '\n' <chosen/bootargs | grep '^msm_drm.dsi_display0=')
[[ $panel =~ ^msm_drm.dsi_display0=qcom,mdss_dsi_o82_(36_02_0a|42_02_0b)_dualdsi_dsc_vid:?$ ]]
splash=$(od -An -v -tx1 reserved-memory/splash_region/reg | tr -d ' \n')
[[ $splash =~ ^[0-9a-f]{32}$ ]]
printf 'uke-abl-v1\t%s\t%s\t%s\t%s\t%s\n' "$kernel" "$boot" "$soc" "$panel" "$splash"
# Classify the two scalar selectors only. Do not copy arbitrary boot data.
sku() {
    awk -v key="$1" '
        $1 == key { n++; if (NF != 3 || $2 != "=" || $3 != "\"ukepgl\"") other++ }
        END { if (n > 1 || other) exit 1; print n ? "ukepgl" : "-" }
    ' /proc/bootconfig
}
hardware=$(sku androidboot.hardware.sku)
product=$(sku androidboot.product.hardware.sku)
[[ $hardware == ukepgl || $product == ukepgl ]]
printf 'sku\t%s\t%s\n' "$hardware" "$product"
for compat in qcom,scm-v1.1 qcom,gunyah-hypervisor qcom,gh-watchdog qcom,gunyah-vm-id-1.0 gunyah-resource-manager; do
    grep -aFq "$compat" /sys/firmware/fdt
done
# Include compatible nodes without a bus device, including disabled providers.
count=0
while IFS= read -r -d '' property; do
    node=${property%/compatible}
    path=${node#.}
    path=${path:-/}
    mapfile -d '' -t list <"$property"
    [[ ${#list[@]} -gt 0 ]] || continue
    status=okay
    if [[ -f $node/status ]]; then IFS= read -r -d '' status <"$node/status"; fi
    gpio=-
    case "$path" in
        /hall-lid|/hall-tablet-mode)
            if [[ -f $node/state-gpios ]]; then
                gpio=$(od -An -v -tx1 -j4 -N8 "$node/state-gpios" | tr -d ' \n')
            fi ;;
    esac
    printf -v compat '%s|' "${list[@]}"
    printf 'node\t%s\t%s\t%s\t%s\n' "$path" "${compat%|}" "$status" "$gpio"
    ((++count))
done < <(find . -name compatible -type f -print0)
links=(/sys/bus/*/devices/*/of_node)
mapfile -d '' nodes < <(realpath -ez -- "${links[@]}")
[[ ${#nodes[@]} -eq ${#links[@]} ]]
drivers=()
bound=()
for i in "${!links[@]}"; do
    device=${links[i]%/of_node}
    if [[ -L $device/driver ]]; then
        drivers+=("$device/driver")
        bound+=("$i")
    fi
done
mapfile -d '' names < <(realpath -ez -- "${drivers[@]}")
[[ ${#names[@]} -eq ${#drivers[@]} ]]
declare -a binding=()
for j in "${!names[@]}"; do binding[bound[j]]=${names[j]##*/}; done
for i in "${!links[@]}"; do
    node=${nodes[i]}
    [[ $node == "$PWD/"* && ${links[i]} -ef $node ]] || exit 1
    device=${links[i]%/of_node}
    bus=${device#/sys/bus/}
    bus=${bus%%/*}
    driver=${binding[i]:--}
    if [[ $driver == - ]]; then
        [[ ! -L $device/driver ]] || exit 1
    else
        [[ $device/driver -ef /sys/bus/$bus/drivers/$driver ]] || exit 1
    fi
    [[ -f $node/compatible ]] || continue
    printf 'device\t%s\t%s\t%s\n' "${node#"$PWD"}" "$bus" "$driver"
    ((++count))
done
[[ $(sha256sum /proc/sys/kernel/random/boot_id | cut -c1-16) == "$boot" ]]
printf 'end\t%s\t%s\n' "$boot" "$count"
