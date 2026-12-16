#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Prepare private, pinned storage sources in the Android checkout.
set -Eeuo pipefail
export LC_ALL=C
umask 077
here=$(cd -- "$(dirname -- "$0")" && pwd)
profile=$here/storage.json
pin=82828bfb9413bd97e366e14976870d674116ece3d7439688eccec9c57bde6256
common=device/xiaomi/sm8635-common
vendor=vendor/xiaomi/sm8635-common
dest=device/uke/senemos-storage
[[ -d .repo && -d device/uke && ! -L device && ! -L device/uke && ! -L $dest ]]
tmp=$(mktemp -d device/uke/.storage.XXXXXXXX)
trap 'find "$tmp" -depth -delete' EXIT
sha256sum --check --strict --quiet - <<SUM
$pin  $profile
281104d4cd77fe4bf7b28454c917048dbe71b109aecc82cd172cfaa15a86e694  $vendor/sm8635-common-vendor.mk
SUM

# Bind every copied init and shell input, including unchanged files.
awk '$1 ~ /:.*[.](rc|sh)$/ {split($1,a,":");print a[1]}' "$vendor/sm8635-common-vendor.mk" |
    sort -u > "$tmp/inputs"
[[ $(wc -l < "$tmp/inputs") == 96 ]]
while read -r src; do
    [[ $src == "$vendor/proprietary/"* && -f $src && $(realpath -e "$src") == "$PWD/$src" &&
       $(stat -c%s "$src") -le 262144 ]]
    (cd "$vendor/proprietary"; sha256sum "${src#"$vendor/proprietary/"}")
done < "$tmp/inputs" > "$tmp/inventory"
[[ $(sha256sum < "$tmp/inventory" | cut -d' ' -f1) == "$(jq -er .second_stage.init_inventory_sha256 "$profile")" ]] ||
    { echo 'Unexpected vendor init inventory' >&2; exit 1; }
input=$tmp/input
charger=vendor/etc/charger_fw_fstab.qti
install -Dm600 "$common/fstab.qcom" "$input/fstab.qcom"
install -Dm600 "$common/fstab.qcom" "$input/vendor/etc/fstab.qcom"
install -Dm600 "$vendor/proprietary/$charger" "$input/$charger"
cmp "$common/charger_fstab.qti" "$input/$charger"
while read -r path; do
    install -Dm600 "$vendor/proprietary/$path" "$input/$path"
done < <(jq -r '.second_stage.source|keys[]' "$profile")
bash "$here/../../initramfs/android/android17-storage.sh" prepare "$profile" "$pin" "$input" "$tmp/ready"
if [[ -e $dest ]]; then
    diff -qr --no-dereference "$tmp/ready" "$dest"
else
    mv -Tn "$tmp/ready" "$dest"
    [[ ! -e $tmp/ready ]]
fi
(cd "$dest"; sha256sum --check --strict --quiet SHA256SUMS)
echo 'Verified Uke storage sources'
