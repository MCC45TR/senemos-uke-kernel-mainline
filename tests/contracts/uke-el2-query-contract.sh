#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail

if [[ $# != 1 || ! -f $1/drivers/firmware/qcom/qcom_scm.c ]]; then
    echo 'Usage: uke-el2-query-contract.sh LINUX_7_3_6_SOURCE' >&2
    exit 64
fi

here=$(cd -- "$(dirname -- "$0")" && pwd -P)
patch="$here/../../kernel/patches/boot/uke-el2-observation/0002-qcom-scm-observe-uke-el2-advertisement.patch"
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
mkdir -p "$work/drivers/firmware/qcom"
files=(drivers/firmware/qcom/Kconfig drivers/firmware/qcom/qcom_scm.c)
for file in "${files[@]}"; do cp -- "$1/$file" "$work/$file"; done
(
    cd "$work"
    git apply --check --whitespace=error "$patch"
    git apply --whitespace=error "$patch"
    awk '
        /^struct uke_el2_query \{/ { emit=1 }
        emit { print }
        /^};$/ && emit { exit }
    ' drivers/firmware/qcom/qcom_scm.c > observation.inc
    printf '%s\n' 'struct qcom_scm { struct device *dev; struct uke_el2_query uke_el2_query; };' >> observation.inc
    awk '
        /^static int qcom_scm_query_availability\(/ { emit=1 }
        /^static bool __qcom_scm_is_call_available\(/ && emit { exit }
        emit { print }
    ' drivers/firmware/qcom/qcom_scm.c >> observation.inc
    awk '
        /^static const char \*uke_el2_availability\(/ { emit=1 }
        /^#endif$/ && emit { exit }
        emit { print }
    ' drivers/firmware/qcom/qcom_scm.c >> observation.inc
    "${CC:-cc}" -std=c17 -Wall -Wextra -Werror -Wno-unused-parameter -I "$work" \
        "$here/../fixtures/uke-el2-query.c" -o query-fixture
    ./query-fixture
    git apply --reverse --whitespace=error "$patch"
)
for file in "${files[@]}"; do cmp -- "$1/$file" "$work/$file"; done

"${CXX:-c++}" -std=c++20 -Wall -Wextra -Werror \
    "$here/../fixtures/uke-el2-query-initramfs.cpp" -o "$work/query-initramfs"
pattern="$work/platform/*/uke_el2_query"
"$work/query-initramfs" "$pattern" | grep -Fx 'UKE_EL2_INITRAMFS query_snapshot=unavailable'
mkdir -p "$work/platform/provider-a" "$work/platform/provider-b"
snapshot="$work/platform/provider-a/uke_el2_query"
cat > "$snapshot" <<'QUERY'
mode=query-only
phase=qcom-scm-probe
target=0x02000121
convention=smc64
transport=0
availability=advertised
current_el=1
boot_hyp_available=0
exit_requested=0
result0=0x1
result1=0x0
result2=0x0
QUERY
{ printf '%s\n' 'UKE_EL2_INITRAMFS query_snapshot=read'; cat "$snapshot"; } > "$work/expected-query"
"$work/query-initramfs" "$pattern" | cmp - "$work/expected-query"
sed -i 's/^exit_requested=0$/exit_requested=1/' "$snapshot"
"$work/query-initramfs" "$pattern" | grep -Fx 'UKE_EL2_INITRAMFS query_snapshot=invalid'
sed -i 's/^exit_requested=1$/exit_requested=0/' "$snapshot"
cp -- "$snapshot" "$work/platform/provider-b/uke_el2_query"
"$work/query-initramfs" "$pattern" | grep -Fx 'UKE_EL2_INITRAMFS query_snapshot=unavailable'
"$work/query-initramfs" "$snapshot" | cmp - "$work/expected-query"
printf '%600s\n' 'oversized' >> "$snapshot"
"$work/query-initramfs" "$snapshot" | grep -Fx 'UKE_EL2_INITRAMFS query_snapshot=invalid'
