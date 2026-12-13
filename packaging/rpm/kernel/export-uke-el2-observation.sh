#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
export LC_ALL=C

[[ $# -ge 7 ]]
export_dir=$(realpath -m -- "$1")
profile=$2
shift 2
tree=$(realpath -e -- "$1")
out=$(realpath -m -- "$2")
release=$4
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../../.." && pwd -P)
test ! -e "$export_dir"
bash "$root/tools/build/with-uke-el2-observation.sh" "$profile" "$@"
(cd "$out" && sha256sum --strict -c uke-el2-link.sha256)
test "$(<"$out/include/config/kernel.release")" = "$release"
test ! -e "$out/certs/signing_key.pem"

module_dir="$out/boot-modules/lib/modules/$release"
dtb="$out/arch/arm64/boot/dts/qcom/sm7675-xiaomi-uke.dtb"
test -s "$module_dir/modules.dep" && test -s "$dtb"
bash "$tree/native-profile/tests/kernel-module-signatures-contract.sh" \
    "$tree" "$out/boot-modules/lib/modules/$release" "$out/module-signing.x509"
fdtget "$dtb" / compatible | tr ' ' '\n' | grep -Fx xiaomi,uke
test "$release" = "$(sed -n 's/^kernel_release=//p' "$out/boot-manifest")"

boot_images=("$out/linux.img" "$out/userdata.img")
if [[ $profile == *-diskless ]]; then
    boot_images=("$out/linux.img")
fi
mkdir -- "$export_dir"
install -m0644 "$out/arch/arm64/boot/Image" "$dtb" "$out/Module.symvers" "$out/System.map" \
    "$out/module-signing.x509" "$out/boot-initramfs.cpio.gz" "$out/boot-manifest" \
    "$out/uke-el2-link.sha256" "${boot_images[@]}" "$export_dir/"
install -m0644 "$out/.config" "$export_dir/config"
tar --sort=name -C "$out/boot-modules" -cf - "lib/modules/$release" |
    zstd -q -T2 -o "$export_dir/modules.tar.zst"
cat > "$export_dir/el2-build.json" <<EOF
{"schema_version":1,"board":"uke","soc":"SM7675","profile":"$profile","kernel_release":"$release","parent_release":"7.3.6-31-unstable","parent_copr":11403457,"parent_srpm_sha256":"e1e38b9cd5e5fff6316e2fa16d2af188beb6977cb7f76fa3aacc2fad52ca59a5","firmware_exit_requested":false,"physical_qualification":"pending"}
EOF
(cd "$export_dir" && sha256sum -- * > SHA256SUMS)
exit 42
