#!/usr/bin/bash
set -Eeuo pipefail
kernel=$(realpath -e "${1:?prepared kernel tree}")
out=$(realpath -e "${2:?linked kernel output}")
for object in drivers/gpu/drm/panel/panel-xiaomi-o82.o drivers/iio/common/uke-ssc/uke-ssc-iio.o arch/arm64/kernel/uke-abl.o; do
    llvm-readelf -h "$out/$object" | grep -F AArch64
done
llvm-nm "$out/drivers/gpu/drm/panel/panel-xiaomi-o82.o" > "$kernel/native-generated/o82-ambient-symbols.txt"
for symbol in o82_ambient_work factory_icc_read factory_icc_p3_d65_read fwnode_iio_channel_get_by_name drm_atomic_commit; do
    rg "[[:blank:]]$symbol$" "$kernel/native-generated/o82-ambient-symbols.txt"
done
grep -aqF 'uke-ssc-front-color' "$out/drivers/iio/common/uke-ssc/uke-ssc-iio.o"
grep -aqF 'xiaomi,ambient-color-input' "$out/arch/arm64/kernel/uke-abl.o"
grep -aqF 'xiaomi,ambient-color-input' "$out/arch/arm64/boot/Image"
# The original native preset path owns the DSI EDID at runtime.
llvm-nm --defined-only "$out/drivers/gpu/drm/msm/msm.ko" > "$kernel/native-generated/o82-dpu-symbols.txt"
rg '[[:blank:]]dpu_o82_color_connectors_init$' "$kernel/native-generated/o82-dpu-symbols.txt"
grep -aqF 'O82 built-in Display P3 D65 EDID available' "$out/drivers/gpu/drm/msm/msm.ko"
grep -aqF 'xiaomi,builtin-p3-edid' "$out/drivers/gpu/drm/msm/msm.ko"
