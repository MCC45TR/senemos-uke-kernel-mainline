#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C

inputs=$(realpath -e "$1")
receipt=$(realpath -m "$2")
# The staged source RPM is 332 MB, and the Linux archive expands to 1.61 GiB.
# The two compressed inputs are released as their verified contents are consumed.
df -Pk . | awk 'NR==2 {printf "Worker free space: %s KiB\n", $4; if ($4<2752512) {print "Need 2.625 GiB for source, objects and reserve" > "/dev/stderr"; exit 1}}'
df -Pi . | awk 'NR==2 {printf "Worker free inodes: %s of %s\n", $4, $2; if ($2>0 && $4<120000) {print "Need 120000 inodes for source, objects and reserve" > "/dev/stderr"; exit 1}}'
mkdir -p work/{trust,linux,out}
work=$(realpath work)
base=https://download.copr.fedorainfracloud.org/results/mcc45tr/uke-linux-unstable
family=senemos-uke-linux-kernel-mainline-unstable
rpm=$family-7.3.6-50.fc46.src.rpm
key=2204a661ea630a5303500085538797e72a3e4eca

curl -qfsSL --proto '=https' --retry 3 --retry-all-errors --retry-delay 5 \
    --max-time 240 --max-filesize 400000000 \
    "$base/fedora-rawhide-aarch64/11409382-$family/$rpm" -o "$work/$rpm"
read -r digest < "$inputs/parent.sha256"
printf '%s  %s\n' "$digest" "$work/$rpm" | sha256sum -c --strict
curl -qfsSL --proto '=https' --max-time 20 --max-filesize 16384 \
    "$base/pubkey.gpg" -o "$work/key.gpg"
fingerprint=$(gpg --batch --with-colons --show-keys "$work/key.gpg" |
    awk -F: '$1=="fpr" && !seen++ {print tolower($10)}')
[[ $fingerprint == "$key" ]]
rpmkeys --dbpath "$work/trust" --import "$work/key.gpg"
rpmkeys --dbpath "$work/trust" -Kv "$work/$rpm" > "$work/parent-signatures"
[[ $(grep -Fc "key fingerprint: $key: OK" "$work/parent-signatures") == 2 ]]

archive=linux-7.3.6.tar.xz
rpm2cpio "$work/$rpm" | cpio --quiet -i --to-stdout "./$archive" > "$work/$archive"
unlink -- "$work/$rpm"
read -r digest < "$inputs/source.sha256"
printf '%s  %s\n' "$digest" "$work/$archive" | sha256sum -c --strict
tar -xJf "$work/$archive" --strip-components=1 -C "$work/linux"
unlink -- "$work/$archive"
cd "$work/linux"
patch=$inputs/uke-o82-scanout-vma-retention.patch
sha256sum -c --strict "$inputs/preimage.sha256" | tee "$receipt"
git apply --check --whitespace=error "$patch"
git apply --whitespace=error "$patch"
unwind=$inputs/uke-msm-framebuffer-prepare-unwind.patch
git apply --check --whitespace=error "$unwind"
git apply --whitespace=error "$unwind"
sha256sum -c --strict "$inputs/postimage.sha256" | tee -a "$receipt"

bash "$inputs/test-o82-scanout-vma.sh" drivers/gpu/drm/msm/msm_fb.c "$work/fixtures" | tee -a "$receipt"

cp "$inputs/parent.config" "$work/out/.config"
scripts/config --file "$work/out/.config" --set-str INITRAMFS_SOURCE '' \
    --set-str MODULE_SIG_KEY certs/signing_key.pem --set-str SYSTEM_TRUSTED_KEYS '' \
    --set-str SYSTEM_REVOCATION_KEYS ''
make -s O="$work/out" ARCH=arm64 LLVM=1 LLVM_IAS=1 -j4 olddefconfig prepare modules_prepare
grep -Fxq CONFIG_DRM_MSM=m "$work/out/.config"
grep -Fxq CONFIG_OF=y "$work/out/.config"
object=drivers/gpu/drm/msm/msm_fb.o
dpu=drivers/gpu/drm/msm/disp/dpu1/dpu_plane.o
jobs=("$object" "$dpu"
    drivers/gpu/drm/msm/disp/dpu1/dpu_encoder.o
    drivers/gpu/drm/msm/disp/dpu1/dpu_encoder_phys_wb.o
    drivers/gpu/drm/msm/disp/dpu1/dpu_writeback.o)
make -s O="$work/out" ARCH=arm64 LLVM=1 LLVM_IAS=1 W=1 -j4 "${jobs[@]}"
for selected in "${jobs[@]}"; do
    llvm-readelf -h "$work/out/$selected" | grep -F AArch64 | tee -a "$receipt"
done
llvm-nm --undefined-only "$work/out/$dpu" > "$work/dpu-symbols"
grep -Eq ' U msm_framebuffer_prepare_scanout$' "$work/dpu-symbols"
llvm-nm "$work/out/$object" > "$work/symbols"
grep -Eq ' [tT] msm_framebuffer_destroy$' "$work/symbols"
grep -Eq ' [bB] uke_o82_scanout_vma$' "$work/symbols"
(cd "$work/out"; sha256sum "${jobs[@]}") | tee -a "$receipt"

git apply --reverse --check --whitespace=error "$unwind"
git apply --reverse --whitespace=error "$unwind"
git apply --reverse --check --whitespace=error "$patch"
git apply --reverse --whitespace=error "$patch"
sha256sum -c --strict "$inputs/preimage.sha256" | tee -a "$receipt"
printf '%s\n' 'Native Uke scanout VMA and framebuffer unwind source and ARM64 objects passed.' | tee -a "$receipt"
