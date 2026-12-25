#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Check all required driver links on the baseline and on each candidate.
set -euo pipefail
export LC_ALL=C
umask 077
[[ $# == 2 || ( $# == 3 && $3 =~ ^7[.]3[.][89]-[1-9][0-9]*-unstable$ ) ]]
release=${3:-7.3.8-38-unstable}
baseline=1
if (( $#==3 )); then baseline=0; fi
here=$(dirname "$(realpath -e "$0")")
graph=$(realpath -e "$1")
live=$(realpath -e "$2")
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
cd "$tmp"
compare() {
    awk -v release="$release" -v baseline="$1" -f "$here/pc-abl-compare.awk" \
        "$here/pc-abl-drivers.tsv" "$graph" "$2" >out 2>err
}
refused=0
reject() {
    if compare "$1" "$2"; then echo "Unexpected match for $3" >&2; exit 1; fi
    grep -Fq "$3" err
    ((++refused))
}
compare "$baseline" "$live"
# Independently check every required driver, including multiple clients of one OF node.
while IFS=$'\t' read -r node bus driver; do
    awk -F '\t' -v OFS='\t' -v n="$node" -v b="$bus" -v d="$driver" \
        '$1=="device" && $2==n && $3==b && $4==d {$4="-"} {print}' "$live" >bad
    reject "$baseline" bad "required $bus driver $driver"
done <"$here/pc-abl-drivers.tsv"
# Preserve the complete early projection up to the two fitted SKU changes.
original=$graph
for edit in '/^early\s*\/hall-lid\s/d' '/^early\s*\/hall-lid\s/s/okay/disabled/' '/^early\s*\/hall-lid\s/s/0000006300000001/0000006400000001/'; do
    sed "$edit" "$original" >changed
    graph=$tmp/changed
    reject "$baseline" "$live" "unexpected SKU transition"
done
graph=$original
for column in 3 5 6;do
    awk -F '\t' -v OFS='\t' -v col="$column" 'NR==1 { $col="invalid-identity" } {print}' "$live" >bad
    reject "$baseline" bad "target identity"
done
if (( !baseline )); then
    [[ $refused == 110 ]]
    echo "ABL candidate passed with 104 binding removals and six projection or identity errors rejected"
    exit 0
fi
reject 0 "$live" "ADSP sleep client"
sed '$d' "$live" >bad
reject 1 bad "incomplete capture"
sed '1s/7\.3\.8-38/7.3.8-39/' "$live" >bad
reject 1 bad "target identity"
sed '2s/ukepgl/unknown/g' "$live" >bad
reject 1 bad "SKU"
sed '$s/^end\t[^\t]*/end\t0000000000000000/' "$live" >bad
reject 1 bad "capture continuity"
sed '/^node\s*\/hall-lid\s/s/0000006300000001/0000006400000001/' "$live" >bad
reject 1 bad "GPIO mismatch"
sed '/^node.*ntag@57\s/s/okay/disabled/' "$live" >bad
reject 1 bad "node mismatch"
sed '/^node.*scm-v1.1|/s/scm-v1.1/scm-v1.2/' "$live" >bad
reject 1 bad "node mismatch"
sed '/^node.*qcom,gh-watchdog\s/d' "$live" >bad
reject 1 bad "firmware-provided node"
# A model of the pending deltas must satisfy the strict comparator.
sed -e '/^node\s*\/hall-tablet-mode\s/s/-$/0000006400000001/' \
    -e '/^device.*qcom,smp2p_sleepstate\s/s/-$/uke-adsp-sleepstate/' "$live" >no-ocp
reject 0 no-ocp "OCP history driver"
sed '/^device.*regulator-ocp-notifier\s/s/-$/uke-ocp/' no-ocp >model
reject 0 model "POCO motor template"
sed '/^device.*vibrator@df00\s/s/-$/unexpected/' "$live" >bad
reject 1 bad "POCO motor template"
sed '/^node.*vibrator@df00\s/s/okay/disabled/' model >disabled
reject 0 disabled "POCO motor template"
awk -F '\t' -v OFS='\t' '
    $1=="device" && $2 ~ /vibrator@df00$/ {next}
    $1=="end" {$3--}
    {print}' disabled >candidate
compare 0 candidate
sed '/^node.*vibrator@df00\s/s/qpnp-vibrator-ldo/other/' candidate >bad
reject 0 bad "POCO motor template"
[[ $refused == 124 ]]
echo "ABL baseline and synthetic candidate passed with $refused rejection cases"
