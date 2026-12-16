#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Called from host.sh in the Android checkout after validating both source trees.
set -Eeuo pipefail
umask 077
export LC_ALL=C
here=$(cd -- "$(dirname -- "$0")" && pwd)
msm=$here/../msm
device=device/xiaomi/uke
common=device/xiaomi/sm8635-common
dest=device/uke/senemos
extra=vendor/extra/BoardConfigExtra.mk
[[ -d .repo && ! -L device && ! -L device/uke && ! -L vendor && ! -L vendor/extra ]]
sha256sum --check --strict --quiet - <<'SUM'
b78456b16eca217a1082125ab9eb2861b4e3a5e14ee6816365425565f1714926  device/xiaomi/sm8635-common/common.mk
4278c08e44e64f56f842dc09be0dc02ad45d7966769a905e445065f58b6bb9ca  device/xiaomi/uke/device.mk
44d10305ab2fcebebb780721e0c0b71a5ee9b7e368b1b34dc94812123d15eba1  device/xiaomi/sm8635-common/configs/vintf/manifest.xml
88e21878fb5a5ae352360791f7de9b20e9b0b4a4b3d32593332c87ed48ff1a76  device/xiaomi/uke/configs/properties/system.prop
eed032692919ba41146e77418d786d34935966ad8dd0f02ff4a0487b41b8b05c  device/xiaomi/uke/configs/properties/odm.prop
SUM
mkdir -p device/uke vendor/extra
tmp=$(mktemp -d device/uke/.product.XXXXXXXX)
trap 'if [[ -d $tmp ]]; then find "$tmp" -depth -delete; fi' EXIT
install -m600 -t "$tmp" "$here"/product/{*.mk,odm.prop}
install -Dm600 "$msm/product.mk" "$tmp/msm/product.mk"
for dir in sepolicy mesa-sepolicy; do
    install -Dm600 -t "$tmp/msm/$dir" "$msm/$dir/"*
done

# Retain the Android product graph and its original relative source paths.
# Expand the common vendor list here so filtering happens on the entries,
# never on an unresolved inherit-product marker.
sed -e '1i LOCAL_PATH := device/xiaomi/uke' \
    -e 's|device/xiaomi/sm8635-common/common\.mk|device/uke/senemos/common.mk|' \
    "$device/device.mk" > "$tmp/uke.mk"
sed -e '1i LOCAL_PATH := device/xiaomi/sm8635-common' \
    -e 's|^$(call inherit-product, \(vendor/xiaomi/sm8635-common/sm8635-common-vendor\.mk\))$|include \1|' \
    "$common/common.mk" > "$tmp/common.mk"
grep -Fxq 'include vendor/xiaomi/sm8635-common/sm8635-common-vendor.mk' "$tmp/common.mk"
printf '\ninclude device/uke/senemos/graphics.mk\n' >> "$tmp/common.mk"
storage=device/uke/senemos-storage
{
    printf 'PRODUCT_COPY_FILES := $(subst device/xiaomi/sm8635-common/fstab.qcom:,%s/first_stage_ramdisk/fstab.qcom:,$(PRODUCT_COPY_FILES))\n' "$storage"
    jq -er '.second_stage.product | keys[]' "$here/storage.json" | while read -r path; do
        printf 'PRODUCT_COPY_FILES := $(subst vendor/xiaomi/sm8635-common/proprietary/%s:,%s/%s:,$(PRODUCT_COPY_FILES))\n' "$path" "$storage" "$path"
    done
} >> "$tmp/common.mk"

# The removed composer supplied this optional Xiaomi extension. Check that
# the remaining HAL nodes survive the conversion byte for byte.
manifest=$common/configs/vintf/manifest.xml
hal='hal[name="vendor.xiaomi.hardware.display.mihwcextension"]'
[[ $(xmllint --nonet --xpath "count(/manifest/$hal)" "$manifest") == 1 ]]
awk '
    /<hal / { inside=1; block=""; drop=0 }
    inside { block=block $0 ORS }
    !inside { print }
    /<name>vendor[.]xiaomi[.]hardware[.]display[.]mihwcextension<\/name>/ { drop=1 }
    /<\/hal>/ { if (!drop) printf "%s", block; inside=0 }
    END { if (inside) exit 1 }
' "$manifest" > "$tmp/manifest.xml"
xmllint --nonet --noout "$tmp/manifest.xml"
cmp <(xmllint --nonet --xpath '/manifest/hal[not(name="vendor.xiaomi.hardware.display.mihwcextension")]' "$manifest") \
    <(xmllint --nonet --xpath '/manifest/hal' "$tmp/manifest.xml")
[[ $(xmllint --nonet --xpath "count(/manifest/$hal)" "$tmp/manifest.xml") == 0 ]]

# Existing board hooks and product files belong to the checkout owner.
[[ ! -L $extra && ! -L $dest ]]
if [[ -e $extra ]]; then cmp "$here/BoardConfigExtra.mk" "$extra"; fi
if [[ -e $dest ]]; then
    diff -r --no-dereference "$tmp" "$dest"
else
    mv -Tn "$tmp" "$dest"
    [[ ! -d $tmp ]]
fi
if [[ ! -e $extra ]]; then
    (set -o noclobber; cat "$here/BoardConfigExtra.mk" > "$extra")
fi
cmp "$here/BoardConfigExtra.mk" "$extra"
