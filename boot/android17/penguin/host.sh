#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Private Ubuntu build host only. Senemos itself is always compiled on the PC.
set -Eeuo pipefail
die() { echo "$*" >&2; exit 1; }
umask 077
export LC_ALL=C GIT_TERMINAL_PROMPT=0
here=$(cd -- "$(dirname -- "$0")" && pwd)
lineage=$here/../lineage
[[ $# == 2 && $EUID != 0 && $(uname -sm) == 'Linux x86_64' ]] ||
    { echo "Usage: $0 {device|check|build} ANDROID_ROOT" >&2;exit 2; }
cd -- "$2"
[[ $PWD != *[[:space:]]* && -d .repo && ! -L .repo ]]
exec 8>.repo/uke-penguin.lock
flock -n 8
[[ $(git -C .repo/manifests rev-parse HEAD) == 0f475831881a4ecf0b451ac96fd0477c1d8fd30a ]]
[[ $(git -C .repo/repo rev-parse HEAD) == 16f1a021f00cb62b8cc8b46e60b4a62060a37dac ]]
[[ -z $(git -C .repo/manifests status --porcelain) ]]
[[ $(git config -f .repo/manifests.git/config --get repo.git-lfs) == true ]]
[[ $(git -C vendor/aospa rev-parse HEAD) == b82a87cf6a1a0b4aa504719f333858943f7623ee ]]
[[ $(git -C build/make rev-parse HEAD) == ee6852fc0bdd9aa9673d89221b33f02af6576693 ]]
[[ $(git -C device/qcom/common rev-parse HEAD) == 7090e854b0e6d9182fe37b715f79c6ad433b12f3 ]]
[[ $(git -C system/core rev-parse HEAD) == 9fe2ca4189502bb312bbcf173daed60e28619083 ]]
[[ -d .repo/local_manifests && ! -L .repo/local_manifests ]]
# The source probe used the Lineage device pins, never its build overrides.
cmp <(sed '/extend-project/d' "$lineage/uke.xml") .repo/local_manifests/uke.xml
extra=.repo/local_manifests/pineapple.xml
if [[ $1 == device && ! -e $extra && ! -L $extra ]]; then
    (set -o noclobber;cat "$here/pineapple.xml" > "$extra")
fi
cmp "$extra" "$here/pineapple.xml"
[[ $(find .repo/local_manifests -maxdepth 1 -name '*.xml' |wc -l) == 2 ]]
mapfile -t projects < <(sed -n 's/.*path="\([^"]*\)".*revision="\([a-f0-9]\{40\}\)".*/\1 \2/p' .repo/local_manifests/{uke,pineapple}.xml |grep -v '^device/xiaomi/uke-kernel ')
[[ ${#projects[@]} == 13 ]]
if [[ $1 == device ]];then
    repo sync --no-manifest-update --no-tags -c --no-clone-bundle --retry-fetches=4 --optimized-fetch -j3 "${projects[@]%% *}"
elif [[ $1 != check && $1 != build ]];then exit 2;fi
for project in "${projects[@]}";do
    path=${project% *}
    [[ $(git -C "$path" rev-parse HEAD) == "${project#* }" ]] || { echo "Unexpected $path" >&2;exit 1; }
    git -C "$path" diff --quiet HEAD --
done
[[ ! -e device/xiaomi/uke-kernel && ! -L device/xiaomi/uke-kernel ]]
bash "$here/stage.sh"
bash "$lineage/storage.sh"
cmp "$lineage/../msm/Android.bp.in" vendor/uke/mesa/Android.bp
(cd vendor/uke/mesa;sha256sum --strict --quiet -c "$lineage/../msm/mesa.sha256")
if [[ $1 == device ]];then exit 0;fi
resolved=.repo/uke-penguin-upstream.xml
[[ -s $resolved ]]
repo manifest --no-local-manifests -r | cmp "$resolved" -
[[ $(xmllint --nonet --xpath 'count(/manifest/project)' "$resolved") == 1113 ]]
(( $(df -B1 --output=avail . |tail -1) >= 250000000000 ))
[[ -z ${OUT_DIR:-} && -z ${OUT_DIR_COMMON_BASE:-} ]]
export OUT_DIR=$PWD/out/uke-penguin
export TARGET_PRODUCT=aospa_uke_senemos TARGET_RELEASE=cp2a TARGET_BUILD_VARIANT=userdebug
export TARGET_BUILD_TYPE=release SKIP_KERNEL_BUILD=true
# Use the local Ninja executor on standalone Linux build hosts.
export SOONG_NINJA=ninja
unset INLINE_KERNEL_BUILDING TARGET_BUILD_APPS TARGET_BUILD_UNBUNDLED TARGET_PREBUILT_KERNEL
# Kati locates a single BoardConfig.mk by device. Temporarily substitute
# the reviewed board in this dedicated checkout and restore on every exit.
board=device/xiaomi/uke/BoardConfig.mk
overlay=device/uke/penguin/board.mk
[[ -f $board && ! -L $board && -f $overlay && ! -L $overlay ]]
# full_base inherits gralloc.default again, independently of Xiaomi.
# Drop just that fallback in this checkout for the duration of the build.
base=build/make/target/product/base_vendor.mk
[[ -f $base && ! -L $base ]]
echo "4c50d88bf3e5b616383bc8a6b43dfe4fc909ed1139f2d6abb53463bbb9125529  $base" | sha256sum --strict -c -
save=$(mktemp -d .repo/uke-board.XXXXXXXX)
cp -p "$board" "$save/board"
cp -p "$base" "$save/base"
sed '/^    gralloc\.default \\$/d' "$base" >"$save/filtered"
! grep -Fq gralloc.default "$save/filtered" || die "Unrecognized vendor package list"
restore_file(){
    local target=$1 original=$2 replacement=$3
    if cmp -s "$target" "$replacement"; then
        mv -fT "$original" "$target"
    elif cmp -s "$target" "$original"; then
        rm "$original"
    else
        echo "Unexpected change to $target. Original retained in $save" >&2
        return 1
    fi
}
restore(){
    local failed=0
    restore_file "$board" "$save/board" "$overlay" || failed=1
    restore_file "$base" "$save/base" "$save/filtered" || failed=1
    (( failed == 0 )) || exit 1
    rm -f "$save/filtered" "$save/new" "$save/vendor"
    rmdir "$save"
}
trap restore EXIT
cp "$overlay" "$save/new"
cp "$save/filtered" "$save/vendor"
mv -fT "$save/new" "$board"
mv -fT "$save/vendor" "$base"
soong=build/soong/soong_ui.bash
verify=(bash "$lineage/verify-product.sh" --penguin)
vars=$("${verify[@]}" --vars)
"$soong" --dumpvars-mode --vars="$vars" > .repo/uke-penguin.vars
"${verify[@]}" .repo/uke-penguin.vars
if [[ $1 == check ]]; then exit 0; fi
# First isolate early Android userspace. Never call the distro's kernel,
# signing, packaging, OTA or fastboot entry points.
"$soong" --make-mode -j48 init_first_stage init_second_stage
"$soong" --make-mode -j48 systemimage systemextimage productimage \
    com.android.hardware.graphics.composer.drm_hwcomposer \
    android.hardware.graphics.allocator-service.minigbm mapper.minigbm gralloc.minigbm \
    libgallium_dri libEGL_mesa libGLESv1_CM_mesa libGLESv2_mesa vulkan.freedreno
(cd "$OUT_DIR/target/product/uke"
graphics=(vendor/apex/com.android.hardware.graphics.composer.drm_hwcomposer.apex
          vendor/bin/hw/android.hardware.graphics.allocator-service.minigbm
          vendor/lib64/hw/{mapper.minigbm,gralloc.minigbm,vulkan.freedreno}.so
          vendor/lib64/libgallium_dri.so vendor/lib64/egl/{libEGL_mesa,libGLESv1_CM_mesa,libGLESv2_mesa}.so)
for file in system.img system_ext.img product.img "${graphics[@]}"; do
    [[ -s $file && ! -L $file ]] || die "Missing $file"
done
for file in "${graphics[@]:1}"; do
    readelf -hW "$file" | grep -Eq 'Machine: +AArch64$' || die "Unexpected architecture for $file"
done
for image in boot init_boot vendor_boot recovery userdata vbmeta vbmeta_system super vendor odm system_dlkm vendor_dlkm; do
    [[ ! -e $image.img && ! -L $image.img ]] || die "Unrelated $image.img in output directory"
done
sha256sum system.img system_ext.img product.img > framework.sha256
sha256sum "${graphics[@]}" > graphics.sha256
echo 'Framework partitions and graphics modules only. Do not flash these files.')
