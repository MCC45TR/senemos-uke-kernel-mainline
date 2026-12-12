#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
[[ $# == 1 ]]
root=$(realpath -e -- "$1")
cd "$(dirname "$0")"
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
function check_source() {
    "${CC:-gcc}" -std=gnu11 -O2 -Wall -Werror -UNDEBUG -fsanitize="${SANITIZE:-undefined}" \
        -fno-sanitize-recover=all "$tmp/$1.c" -o "$tmp/$1"
    "$tmp/$1"
}
{
    cat dp.h
    sed -n '/^static ssize_t uke_dp_stream_state_show(/,/^}/p' "$root/drivers/gpu/drm/msm/dp/dp_display.c"
    cat dp.inc
} > "$tmp/dp.c"
check_source dp
{
    cat gem.h
    awk '/^static (void|int|struct page \*\*) ?(sync_for_device|sync_for_cpu|get_pages|put_pages)\(/ {keep=1}
        keep {print}
        keep && /^}/ {keep=0; n++}
        END {if (n!=4) exit 1}' "$root/drivers/gpu/drm/msm/msm_gem.c"
    cat gem.inc
} > "$tmp/gem.c"
check_source gem
# Extend the pinned provider fixture in a temporary tree. The original
# exercises the parent implementation during native-profile preparation.
fixture=native-profile/tests/memlat-lifecycle-contract.sh
(cd "$root"; sha256sum --quiet --strict -c "$OLDPWD/fixture.sha256")
mkdir -p "$tmp"/{tests,src/power}
cp -- "$root"/drivers/soc/qcom/uke-memlat-policy.h "$tmp/src/power/"
awk '
    /^static bool cancel_delayed_work_sync\(/ {
        while ((getline s < "hotplug.inc") > 0) print s
        hotplug++; next
    }
    /puts\("Actual Uke MEMLAT:/ {
        while ((getline s < "interleave.inc") > 0) print s
        cases++
    }
    {print}
    END {if(hotplug!=1 || cases!=1)exit 1}
' "$root/$fixture" > "$tmp/tests/lifecycle.sh"
UKE_MEMLAT_SOURCE="$root/drivers/soc/qcom/uke-memlat.c" SANITIZE="${MEMLAT_SANITIZE:-1}" \
    CC="${CC:-gcc}" bash "$tmp/tests/lifecycle.sh"
{
    cat adc.h
    awk '/^static int adc5_gen3_(read_voltage_data|do_conversion)\(/ {keep=1}
        keep {print}
        keep && /^}/ {keep=0; n++}
        END {if(n!=2) exit 1}' "$root/drivers/iio/adc/qcom-spmi-adc5-gen3.c"
    cat adc.inc
} > "$tmp/adc.c"
check_source adc
