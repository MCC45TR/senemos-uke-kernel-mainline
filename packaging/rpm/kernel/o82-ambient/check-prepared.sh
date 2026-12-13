#!/usr/bin/bash
set -Eeuo pipefail
export LC_ALL=C
assets=$O82_AMBIENT_ASSETS
config=$O82_AMBIENT_CONFIG
report=$O82_AMBIENT_REPORT
top=$O82_AMBIENT_PARENT
printf '%s  %s\n' \
    a406c4d173723b3631e7b5fc0970322b62b539d599f5e061b463f8e58c797b12 drivers/iio/common/uke-ssc/uke-ssc-iio.c \
    125c312d2827f51e41257de37f13b09fbaf19e4717a2f45ec54a68c7eb31c292 drivers/gpu/drm/panel/panel-xiaomi-o82.c |
    sha256sum -c --strict
bash "$assets/apply.sh" "$PWD"
! rg -q 'drm_property_blob_get\(' drivers/gpu/drm/panel/panel-xiaomi-o82-ambient.h
out=$top/check-out
mkdir "$out"
bash "$assets/check-math.sh" "$PWD" "$out/math" | tee "$out/math.txt"
bash "$assets/check-dt.sh" "$PWD" "$out/dt" | tee "$out/dt.txt"
bash "$assets/check-icc.sh" "$PWD" "$out/icc" | tee "$out/icc.txt"
cp "$config" "$out/.config"
scripts/config --file "$out/.config" --set-str INITRAMFS_SOURCE '' --set-str MODULE_SIG_KEY certs/signing_key.pem \
    --set-str SYSTEM_TRUSTED_KEYS '' --set-str SYSTEM_REVOCATION_KEYS ''
make -s O="$out" ARCH=arm64 LLVM=1 LLVM_IAS=1 -j4 olddefconfig prepare modules_prepare
objects=(drivers/gpu/drm/panel/panel-xiaomi-o82.o drivers/iio/common/uke-ssc/uke-ssc-iio.o
         drivers/iio/common/uke-ssc/uke-ssc-protocol.o arch/arm64/kernel/uke-abl.o)
make -s O="$out" ARCH=arm64 LLVM=1 LLVM_IAS=1 -j4 "${objects[@]}"
for object in "${objects[@]}"; do
    llvm-readelf -h "$out/$object" | grep -F AArch64
done
llvm-nm "$out/${objects[0]}" > "$out/panel-symbols.txt"
for symbol in o82_ambient_work fwnode_iio_channel_get_by_name drm_atomic_commit; do
    rg "[[:blank:]]$symbol$" "$out/panel-symbols.txt"
done
bash "$assets/apply.sh" "$PWD" --reverse
{
    cat "$top/parent-signatures.txt" "$out/math.txt" "$out/dt.txt" "$out/icc.txt"
    (cd "$out"; sha256sum "${objects[@]}")
    printf '%s\n' 'Signed cumulative source replay and O82 panel, SSC and boot DT AArch64 objects passed.'
} > "$report"
