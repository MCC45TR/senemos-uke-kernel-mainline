#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Use existing source packages to test the final Linux tree independently.
set -euo pipefail
ulimit -c 0
here=$(dirname "$(realpath -e "$0")")
root=$(realpath -e "$1")
inputs=$(realpath -e "$2")
(cd "$inputs"; sha256sum --strict -c "$here/driver-inputs.sha256")
scratch=$(mktemp -d)
trap 'rm -rf -- "$scratch"' EXIT
cd "$scratch"
mkdir suite
while read -r digest archive; do
    dir=suite/${archive%.tar.xz}
    mkdir "$dir"
    tar --no-same-owner -xJf "$inputs/$archive" -C "$dir"
done < "$here/driver-inputs.sha256"
(cd suite; git apply --whitespace=error "$here/driver-tests.patch")
export CC=gcc LC_ALL=C
iris=$root/drivers/media/platform/qcom/iris
out=$PWD/suite-out
mkdir -p "$out"
fail=0
run() {
 local tag=$1
 shift
 if bash "$@" >"$out/$tag.log" 2>&1; then
 echo "pass $tag"; tail -2 "$out/$tag.log" |cut -c1-129
 else echo "FAIL $tag";head -6 "$out/$tag.log"|cut -c1-175; fail=1; fi
}
for name in uke-camss-ipp-exposure-timing-737 uke-camss-sf-icc-737 uke-typec-detach-738 uke-dp-hpd-stability-738 uke-iris-ddr-continuity-738; do
 d=$PWD/suite/$name/$name
 case "$name" in
 *ipp-*) run ipp "$d/check.sh" "$root" "$d/fixture.c";;
 *icc*) run icc "$d/check.sh" "$root" "$d";;
 *typec*) run unplug "$d/check.sh" "$root/drivers/soc/qcom/pmic_glink_altmode.c";;
 *hpd*) run hpd "$d/check-hpd-probe.sh" "$root/drivers/gpu/drm/display/drm_bridge_connector.c";;
 *ddr*) run ddr "$d/test-ddr-hold.sh" "$root";;
 esac
done
for d in "$PWD"/suite/uke-camss-{port*,vfe*}; do run "${d##*/}" "$d"/check*.sh "$root" "$d"; done
run qc10c suite/uke-iris-qc*/check-negotiation.sh "$iris/iris_venc.c" "$iris/iris_buffer.c"
run slices suite/uke-iris-au*/check-iris-au-slices.sh "$iris"
run layers suite/uke-iris-live*/iris-live-layer-count-contract.sh "$iris"
d=$PWD/suite/uke-dp-hbr3-usb-pcs73543
run fallback "$d/check-fallback.sh" "$root" "$d/test-fallback.c" "$out" gcc
run aux "$d/check-idle-aux.sh" "$root" "$d/test-idle-aux.c" "$out" gcc
run training "$d/check-training.sh" "$root/drivers/gpu/drm/msm/dp/dp_ctrl.c" "$out" gcc
run pcs "$d/check-usb-pcs.sh" "$root/drivers/phy/qualcomm/phy-qcom-qmp-combo.c" "$out" gcc
for name in uke-audioreach-compressed-map-738 uke-audioreach-compressed-stereo-738;do
 d=$PWD/suite/$name/$name
 run "$name" "$d/check-layout.sh" "$root" "$d"
done
run pcm suite/uke-q6apm-playback735/tests/q6apm-playback-queue.sh "$root/sound/soc/qcom/qdsp6/q6apm-dai.c"
exit "$fail"
