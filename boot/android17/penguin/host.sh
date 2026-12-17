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
    { echo "Usage: $0 {device|check|build|vendor} ANDROID_ROOT" >&2;exit 2; }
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
[[ ${#projects[@]} == 14 ]]
if [[ $1 == device ]];then
    repo sync --no-manifest-update --no-tags -c --no-clone-bundle --retry-fetches=4 --optimized-fetch -j3 "${projects[@]%% *}"
elif [[ $1 != check && $1 != build && $1 != vendor ]];then exit 2;fi
for project in "${projects[@]}";do
    path=${project% *}
    [[ $(git -C "$path" rev-parse HEAD) == "${project#* }" ]] || { echo "Unexpected $path" >&2;exit 1; }
    git -C "$path" diff --quiet HEAD --
done
[[ ! -e device/xiaomi/uke-kernel && ! -L device/xiaomi/uke-kernel ]]
bash "$here/stage.sh"
cmp "$here/display.bp.in" vendor/uke/display-uapi/Android.bp
(cd vendor/uke/display-uapi/include;sha256sum --strict --quiet -c "$here/display.sha256")
cmp "$here/audio.bp.in" vendor/uke/audio-uapi/Android.bp
(cd vendor/uke/audio-uapi/include;sha256sum --strict --quiet -c "$here/audio.sha256")
(cd vendor/uke/input-compat;sha256sum --strict --quiet -c "$here/input.sha256")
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
export OUT_DIR=out/uke-penguin
export TARGET_PRODUCT=aospa_uke_senemos TARGET_RELEASE=cp2a TARGET_BUILD_VARIANT=userdebug
export TARGET_BUILD_TYPE=release SKIP_KERNEL_BUILD=true
# Use the local Ninja executor on standalone Linux build hosts.
export SOONG_NINJA=ninja
# Mirror vendor/qcom/sdclang/config/vendorsetup.sh without sourcing it.
export SDCLANG_CONFIG=$PWD/vendor/qcom/sdclang/config/SnapdragonClang.json
export SDCLANG_AE_CONFIG=$SDCLANG_CONFIG
echo "4c78171e54254ee3905f278349d0b9c7f283830f90141a48f9cedf8eac5796a6  $SDCLANG_CONFIG" | sha256sum --strict -c -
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
# PenguinOS exports display, platform and data libraries globally.
# Only WLAN needs an explicit import at its new location.
sha256sum --strict --quiet -c - <<'SUM'
5182a79b6237427c276e92c1e6d42551baa6e4e77562f40dfb1d26628d0a9e31  vendor/xiaomi/uke/Android.bp
2b1964293f05e8be7180e38809666b791022148eadcfc4a47315f6cd036c4b5d  vendor/xiaomi/sm8635-common/Android.bp
4c50d88bf3e5b616383bc8a6b43dfe4fc909ed1139f2d6abb53463bbb9125529  build/make/target/product/base_vendor.mk
281104d4cd77fe4bf7b28454c917048dbe71b109aecc82cd172cfaa15a86e694  vendor/xiaomi/sm8635-common/sm8635-common-vendor.mk
a1626bfb4449224e39b53c2331f2b14df5cfe3459d7436f760c249ae684246ad  hardware/qcom/wlan/qcwcn/wpa_supplicant_8_lib/Android.mk
8b779431cf3fd1086ffe27dde2e7b2f722ae424e1b57edab60410d3c029203ce  device/qcom/kernelscripts/kernel_definitions.mk
bce61ccf90f950df87ddceac520365ffa7a08fdc4727152822c8cc7fdc3ede6b  vendor/qcom/opensource/core-utils/build/AndroidBoardCommon.mk
8387fae1cd8d8db52c8ef65fea0e33b8508391142df1959680cb9733b53fb622  device/xiaomi/uke/Android.mk
13fd84933c2c5f52c4bda899b88f1ba2a0f1ef9b1793fab9ec80b037d6a2e702  hardware/qcom/gps/etc/Android.bp
5371275d91d7464d8ec4454ee5e10cd7ab3c54c8c902406d12772aaf08cf275e  hardware/lineage/compat/libaudioclient/AudioTrack.cpp
e3fbd284bd2dcf65f94d5933d52c2b7f94d314226da06ecd98e2c27fbe6f9700  system/fs/fs_mgr/libfs_avb/avb_util.cpp
53562d7a899276b116bc8f712ed354e0942ddb79f6bc315c3851e0c5a17f718c  device/xiaomi/sm8635-common/sepolicy/vendor/file_contexts
ebf20e5671ece45e4649e3b15aa6e4e9351f8759e1f9d4f0da701a21da7ff16d  device/qcom/common/sepolicy/qva/vendor/common/file_contexts
d1cbc08c62d577a472be03bea9b1eb0545831335bd57ca8cbd4faabf0c7620f1  hardware/lineage/compat/libgui/SurfaceComposerClient.cpp
b10f22113eb0b452f98bb5eac16cab76673f31d29b59261eb4460fc17d27c39c  device/uke/senemos/msm/sepolicy/hal_graphics_allocator_default.te
be8c900977d474cc68ed065629413353e52076e5560b4ccacfb4223c07b60f03  device/qcom/sepolicy/generic/product/private/isolated_compute_app.te
SUM
targets=("$board" "$base" vendor/xiaomi/{uke,sm8635-common}/Android.bp vendor/xiaomi/sm8635-common/sm8635-common-vendor.mk
         hardware/qcom/wlan/qcwcn/wpa_supplicant_8_lib/Android.mk
         device/qcom/kernelscripts/kernel_definitions.mk
         vendor/qcom/opensource/core-utils/build/AndroidBoardCommon.mk device/xiaomi/uke/Android.mk
         hardware/qcom/gps/etc/Android.bp system/fs/fs_mgr/libfs_avb/avb_util.cpp
         hardware/lineage/compat/libaudioclient/AudioTrack.cpp
         device/xiaomi/sm8635-common/sepolicy/vendor/file_contexts
         hardware/lineage/compat/libgui/SurfaceComposerClient.cpp)
# Pin both the definitions and the public API contract.
echo "b5ec0d5138e9b6e5667078dc0f966e041f685657ea5a703eca7588acb6eb9b9e  frameworks/base/core/api/current.txt" | sha256sum -c --quiet -
sha256sum --strict --quiet -c "$here/api.sha256"
while read -r digest file;do targets+=("$file");done < "$here/api.sha256"
targets+=(device/uke/senemos/msm/sepolicy/hal_graphics_allocator_default.te
         device/qcom/sepolicy/generic/product/private/isolated_compute_app.te)
save=$(mktemp -d .repo/uke-board.XXXXXXXX)
restore(){
    local failed=0 n path
    for n in "${!targets[@]}"; do
        path=${targets[n]}
        [[ -e $save/$n.orig ]] || continue
        if cmp -s "$path" "$save/$n.orig"; then
            rm "$save/$n.orig"
        elif cmp -s "$path" "$save/$n.next"; then
            mv -fT "$save/$n.orig" "$path" || failed=1
        else
            echo "Unexpected change to $path. Original retained in $save" >&2
            failed=1
        fi
    done
    (( failed == 0 )) || exit 1
    rm -f "$save"/*.next "$save/new" "$save/paths"
    rmdir "$save"
}
trap restore EXIT
cp "$overlay" "$save/0.next"
sed '/^    gralloc\.default \\$/d' "$base" >"$save/1.next"
! grep -Fq gralloc.default "$save/1.next" || die "Unrecognized vendor package list"
for n in 2 3; do
    sed -e '/^        "hardware\/qcom-caf\/sm8650",$/d' \
        -e 's|^        "hardware/qcom-caf/wlan",$|        "hardware/qcom/wlan/qcwcn",|' \
        -e '/^        "vendor\/qcom\/opensource\/commonsys\(-intf\)\?\/display",$/d' \
        -e '/^        "vendor\/qcom\/opensource\/dataservices",$/d' \
        "${targets[n]}" > "$save/$n.next"
done
# Preserve both system and Xiaomi copies with distinct module names
# and the original ELF names expected by proprietary clients.
cp "${targets[4]}" "$save/4.next"
# HIDL already generates a vendor variant alongside system_ext.
# Leave all FM clients bound to the upstream HIDL name.
awk '/^cc_prebuilt_library_shared [{]$/ {
        start=$0
        if (getline <= 0) exit 1
        if ($0 == "    name: \"vendor.qti.hardware.fm@1.0\",") {
            skipped++
            while (getline > 0 && $0 != "}") {}
            next
        }
        print start
    }
    {print}
    END {if (skipped != 1) exit 1}' "$save/3.next" > "$save/new"
mv -fT "$save/new" "$save/3.next"
for lib in libonnxruntime;do
    escaped=${lib//./[.]}
    sed -i -e "s/\"$escaped\",/\"$lib.uke\",/" \
        -e "/^    name: \"$escaped[.]uke\",$/a\\    stem: \"$lib\"," "$save/3.next"
    sed -i "s/^    $escaped /    $lib.uke /" "$save/4.next"
    grep -Fxq "    stem: \"$lib\"," "$save/3.next"
    grep -Fq "    $lib.uke " "$save/4.next"
done
# The matching Android.bp already exports the same six sources.
# Omit only the duplicate Make definition for this target.
sed -n '1,15p' "${targets[5]}" > "$save/5.next"
echo '# lib_driver_cmd_qcwcn comes from Android.bp.' >> "$save/5.next"
# The distro Make task otherwise defines a second kernel even with
# TARGET_NO_KERNEL. Keep the manifest symlink itself unchanged.
[[ vendor/qcom/build/tasks/kernel_definitions.mk -ef ${targets[6]} ]]
{
    echo 'ifneq ($(TARGET_NO_KERNEL),true)'
    cat "${targets[6]}"
    printf '\nendif\n'
} > "$save/6.next"
# device/qcom/common already owns these three directories through Soong.
sed '/^$(FIRMWARE_MOUNT_POINT):$/,/^$(PERSIST_MOUNT_POINT):$/{
    /^$(PERSIST_MOUNT_POINT):$/!d
}' "${targets[7]}" > "$save/7.next"
# Keep device sub-makefiles but never copy Xiaomi 6.1 modules.
sed '/^include $(CLEAR_VARS)$/,$d' "${targets[8]}" > "$save/8.next"
echo endif >> "$save/8.next"
# Retain Xiaomi's exact GPS configuration and five seccomp policies
# through PRODUCT_COPY_FILES. Only the antenna file is unique here.
awk '/^prebuilt_etc [{]/ {block=""}
     {block=block $0 ORS}
     /^}$/ && block ~ /name: "gnss_antenna_info[.]conf"/ {printf "%s",block}' \
     "${targets[9]}" > "$save/9.next"
# Verify each block on every read. Normal first-stage init requires
# the stronger policy even when the underlying medium is removable.
sed '/^    \/\/ Always check only once$/,+1d' "${targets[10]}" > "$save/10.next"
if grep -Fq 'CheckAtMostOnce' "$save/10.next"; then die "Unexpected verity policy";fi
# Match the Android 17 AudioTrack constructor with opPackageName.
cp vendor/uke/input-compat/AudioTrack.cpp "$save/11.next"
# The ROM and the Xiaomi tree label the same QRTR executable identically.
qrtr='/(vendor|system/vendor)/bin/qrtr-lookup'
for contexts in "${targets[12]}" device/qcom/common/sepolicy/qva/vendor/common/file_contexts;do
    awk -v path="$qrtr" '$1==path {if(NF!=2 || $2!="u:object_r:vendor_qrtr_exec:s0")exit 1; n++} END{if(n!=1)exit 1}' "$contexts"
done
awk -v path="$qrtr" '$1!=path' "${targets[12]}" > "$save/12.next"
# Bridge the five-argument virtual display call used by Uke WFD.
# The upstream adapter forwards security, power, display ID and refresh.
{
    cat "${targets[13]}"
    sed -n '1,16p' vendor/uke/input-compat/SurfaceComposerClient.h
    sed -n '27,32p' vendor/uke/input-compat/SurfaceComposerClient.cpp
    printf '}\n}\n'
} > "$save/13.next"
# Keep the ROM-private declarations internal. Metalava expects @hide
# as a block tag. Preserve the public API and full validation.
for n in 14 15 17 18;do
    sed 's/{@hide}/@hide/g' "${targets[n]}" > "$save/$n.next"
done
sed -e '6085,6115s/{@hide}/@hide/g' -e '7004i\        /** @hide */' \
    "${targets[16]}" > "$save/16.next"
# Attach the existing permission-group documentation to the group.
sed -e '933,936d' -e '946i\    <!-- @hide @SystemApi -->' "${targets[19]}" > "$save/19.next"
sed '1230s/{@hide}/@hide/' "${targets[20]}" > "$save/20.next"
sed '2351i\    /** @hide */
2353i\    /** @hide */' "${targets[21]}" > "$save/21.next"
# Keep the ROM helpers internal as in the SDK 37.0 stubs. Preserve
# the implementations and the TestApi annotations. Remove only their
# matching additional system/module signatures and duplicate test entry.
sed '2024d;2035d' "${targets[22]}" > "$save/22.next"
sed '317d;410d' "${targets[23]}" > "$save/23.next"
sed '8246s/@SystemApi/@SystemApi(client = SystemApi.Client.MODULE_LIBRARIES)/' "${targets[24]}" > "$save/24.next"
sed '4505d;12155,12159d' "${targets[25]}" > "$save/25.next"
sed '102a\    method @NonNull public android.os.UserHandle getUser();
583,587d' "${targets[26]}" > "$save/26.next"
sed '1932d' "${targets[27]}" > "$save/27.next"
# Keep isolated processes out of DSP discovery and allocator tmpfs.
sed 's/^allow hal_graphics_allocator_client /allow { hal_graphics_allocator_client -isolated_app_all } /' "${targets[28]}" > "$save/28.next"
sed '4,5d' "${targets[29]}" > "$save/29.next"
partitions=(system system_ext product)
more_images=()
cache=.repo/uke-penguin-overlay
verify=(bash "$lineage/verify-product.sh" --penguin)
if [[ $1 == vendor ]];then
    [[ ${#targets[@]} == 30 ]]
    targets+=(device/uke/penguin/aospa_uke_senemos.mk)
    bash "$here/qtee.sh" apply "$save"

    # Senemos exposes the mainline UFS BSG interface. Select the QTI
    # implementation that uses the matching bionic UAPI.
    [[ $(git -C vendor/qcom/opensource/recovery-ext rev-parse HEAD) == f9e361f646822b7161c1b31150e7c78dd0b5775a ]]
    echo '$(call soong_config_set,ufsbsg,ufsframework,bsg)' >>"$save/0.next"
    contexts=device/qcom/sepolicy_vndr/generic/vendor/common/file_contexts
    targets+=("$contexts")
    bash "$here/render-contexts.sh" prepare "$contexts" >"$save/31.next"
    bash "$here/render-contexts.sh" verify "$save/31.next"
    composer=external/drm_hwcomposer
    [[ $(git -C "$composer" rev-parse HEAD) == e186b6405faab51a4fc2ee912b9d88c6c1a6ff28 ]]
    targets+=("$composer/drm/ResourceManager.cpp")
    bash "$here/drm-primary.sh" prepare "${targets[32]}" >"$save/32.next"
    [[ $(sha256sum <"$save/32.next") == '3e9be102002c1fafbcb5accba70336eb04b420e1ca757924f5e4398a80561e1e  -' ]]
    # Keep Xiaomi's per-device A2DP list (including LHDC). Remove only
    # the conflicting generic Pineapple assignment in the build overlay.
    audio=vendor/qcom/opensource/audio-hal/primary-hal/configs/pineapple/pineapple.mk
    sha256sum --strict --quiet -c - <<SUM
4d2ba53f61f43394ed7fb694a8a3816512252b4d70b970ed6601d6ba53befde6  $audio
48e4b651fc4d1492450c2aca5ea371de08d5a3d6734fe8137d04dba5108e89c9  device/xiaomi/sm8635-common/vendor.prop
SUM
    targets+=("$audio")
    sed '368,370d' "$audio" >"$save/33.next"
    # Uke already provides ILights/default through the Xiaomi service.
    # The platform linkfile would add the same AIDL instance a second time.
    lights=vendor/qcom/opensource/lights/lights-vendor-product.mk
    [[ $(git -C "${lights%/*}" rev-parse HEAD) == 3e265b787c38784b79fe0b8f328e5ee442dbf611 ]]
    [[ vendor/qcom/defs/product-defs/vendor/lights_product.mk -ef $lights ]]
    echo 'PRODUCT_PACKAGES += vendor.qti.hardware.lights.service' |cmp - "$lights"
    grep -Fxq '    android.hardware.lights-service.xiaomi' device/uke/penguin/common.mk
    targets+=("$lights")
    echo '# ILights/default is supplied by the Uke product.' >"$save/34.next"
    partitions+=(vendor odm)
    command -v debugfs >/dev/null || die 'Missing e2fsprogs debugfs'
    more_images+=(vendorimage odmimage simg2img)
    cache=.repo/uke-penguin-vendor-overlay
    verify+=(--vendor)
fi
[[ ! -L $cache ]]
printf '%s\n' "${targets[@]}" > "$save/paths"
mkdir -p "$cache"
for n in "${!targets[@]}";do
    path=${targets[n]}
    [[ -f $path && ! -L $path && -s $save/$n.next ]]
    cp -p "$path" "$save/$n.orig"
    # Preserve timestamps for unchanged generated sources across retries.
    if ! cmp -s "$save/$n.next" "$cache/$n";then
        cp "$save/$n.next" "$save/new"
        mv -fT "$save/new" "$cache/$n"
    fi
    [[ -f $cache/$n && ! -L $cache/$n ]]
    cp -p "$cache/$n" "$save/new"
    mv -fT "$save/new" "$path"
done
soong=build/soong/soong_ui.bash
vars=$("${verify[@]}" --vars)
resolved_vars=.repo/uke-penguin.vars
if [[ $1 == vendor ]];then resolved_vars=.repo/uke-penguin-vendor.vars;fi
"$soong" --dumpvars-mode --vars="$vars" > "$resolved_vars"
"${verify[@]}" "$resolved_vars"
if [[ $1 == check ]]; then exit 0; fi
# First isolate early Android userspace. Never call the distro's kernel,
# signing, packaging, OTA or fastboot entry points.
"$soong" --make-mode -j48 init_first_stage init_second_stage
(cd "$OUT_DIR/target/product/uke"
for stage in ramdisk/init system/bin/init;do
    [[ -s $stage && ! -L $stage ]]
    readelf -hW "$stage" | grep -Eq 'Machine: +AArch64$'
done
sha256sum ramdisk/init system/bin/init > init.sha256)
"$soong" --make-mode -j48 systemimage systemextimage productimage selinux_policy precompiled_sepolicy \
    com.android.hardware.graphics.composer.drm_hwcomposer \
    android.hardware.graphics.allocator-service.minigbm mapper.minigbm gralloc.minigbm \
    libgallium_dri libEGL_mesa libGLESv1_CM_mesa libGLESv2_mesa vulkan.freedreno "${more_images[@]}"
avbtool=$PWD/$OUT_DIR/host/linux-x86/bin/avbtool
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
    if [[ $1 == vendor && ( $image == vendor || $image == odm ) ]];then continue;fi
    [[ ! -e $image.img && ! -L $image.img ]] || die "Unrelated $image.img in output directory"
done
for part in "${partitions[@]}";do
    [[ -f $part.img && ! -L $part.img && -s $part.img ]] || die "Missing $part.img"
    "$avbtool" info_image --image "$part.img" > "$part.avb-info"
    grep -Eq "Partition Name: +$part$" "$part.avb-info"
    grep -Eq 'Hash Algorithm: +sha256$' "$part.avb-info"
done
[[ -s vendor/etc/selinux/plat_sepolicy_vers.txt &&
   ( -s vendor/etc/selinux/precompiled_sepolicy || -s odm/etc/selinux/precompiled_sepolicy ) ]]
dirs=(vendor)
if [[ -d odm ]];then dirs+=(odm);fi
find "${dirs[@]}" -path '*/etc/selinux/*' -type f -print0 | sort -z | xargs -0 -r sha256sum >policy.sha256
sha256sum system.img system_ext.img product.img > framework.sha256
sha256sum "${graphics[@]}" > graphics.sha256
if [[ $1 == vendor ]];then
    lights=vendor.qti.hardware.lights.service
    for item in "bin/hw/$lights" "etc/init/$lights.rc" "etc/vintf/manifest/$lights.xml";do
        [[ ! -e vendor/$item ]] || die 'Duplicate QTI lights service'
    done
    [[ -x vendor/bin/hw/android.hardware.lights-service.xiaomi ]]
    grep -Fq '<fqname>ILights/default</fqname>' vendor/etc/vintf/manifest/android.hardware.lights-service.xiaomi.xml
    bash "$here/qtee.sh" verify .
    bash "$here/drm-primary.sh" verify "${graphics[0]}"
    bash "$here/render-contexts.sh" installed vendor/etc/selinux/vendor_file_contexts
    bash "$here/graphics-runtime.sh" . >graphics-runtime.sha256.tmp
    mv -fT graphics-runtime.sha256.tmp graphics-runtime.sha256
    PATH="${avbtool%/*}:$PATH" bash "$here/verify-storage.sh" --qtee . >vendor-storage.json.tmp
    jq -e '.qtee_files["vendor/bin/qseecomd"].selinux_type=="tee_exec" and
           .qtee_files["odm/etc/selinux/precompiled_sepolicy"].selinux_type=="sepolicy_file"' \
        vendor-storage.json.tmp >/dev/null
    mv -fT vendor-storage.json.tmp vendor-storage.json
    sha256sum vendor.img odm.img vendor-storage.json > vendor.sha256
    echo 'Framework, vendor and ODM development images only. Do not flash these files.'
else
    echo 'Framework partitions and graphics modules only. Do not flash these files.'
fi)
