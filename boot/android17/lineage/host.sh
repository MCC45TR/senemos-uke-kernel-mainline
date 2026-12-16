#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Host only. Never run on the tablet or use these images for installation.
set -Eeuo pipefail
export LC_ALL=C
umask 077
here=$(cd -- "$(dirname -- "$0")" && pwd)
manifest=8f999e214b9134cad51f34ff78ac62cb9c1db8a1
repo_rev=16f1a021f00cb62b8cc8b46e60b4a62060a37dac
product=device/uke/senemos
die() { echo "$*" >&2; exit 1; }
[[ $# == 2 ]] || die "Usage: $0 {init|probe|check|sync|build} ANDROID_ROOT"
[[ $(uname -sm) == 'Linux x86_64' && $EUID != 0 ]] || die 'Use an unprivileged x86_64 Linux build account'
action=$1
cd -- "$2"
[[ $PWD != *[[:space:]]* ]] || die 'Use a build directory without whitespace'
case "$action" in
    init)
        [[ -z $(find . -mindepth 1 -maxdepth 1 -print -quit) ]] || die 'Use a fresh source directory'
        repo init --repo-url=https://gerrit.googlesource.com/git-repo --repo-rev=refs/tags/v2.75 \
            -u https://github.com/LineageOS/android.git -b "$manifest" \
            --manifest-upstream-branch=refs/heads/lineage-24.0 --no-use-superproject \
            --partial-clone --clone-filter=blob:none --no-clone-bundle --git-lfs
        install -Dm600 "$here/uke.xml" .repo/local_manifests/uke.xml
        ;;
    probe|check|sync|build) ;;
    *) die 'Unknown action' ;;
esac
verify_repo() {
    [[ $(git -C .repo/repo rev-parse HEAD) == "$repo_rev" ]] || die 'Unexpected repo revision'
    [[ $(git -C .repo/manifests rev-parse HEAD) == "$manifest" ]] || die 'Unexpected LineageOS manifest'
    [[ -z $(git -C .repo/manifests status --porcelain) ]] || die 'Changed manifest tree'
    [[ $(find .repo/local_manifests -maxdepth 1 -name '*.xml' -printf '%f') == uke.xml ]] || die 'Unexpected local manifests'
    cmp "$here/uke.xml" .repo/local_manifests/uke.xml
    sha256sum --check --strict --quiet - <<'SUM'
ca2c684620e3fe5136a251a04b0870f3a89383ac93ec5f325513a046751adf8c  .repo/manifests/default.xml
6f79b34b948b140b9d9ad2b0cd66cc13d3b985b3530e92e84d8a6dabbd901f04  .repo/manifests/snippets/lineage.xml
bbc7f7705490c12b2ec27fc57157ee8f69d27fd26236e45e0cd1ba579f4bee6f  .repo/local_manifests/uke.xml
SUM
}
verify_repo
resolved=$(mktemp)
trap 'rm -f -- "$resolved"' EXIT
repo manifest > "$resolved"
[[ $(xmllint --nonet --xpath 'count(/manifest/project)' "$resolved") == 1248 ]] || die 'Unexpected project count'
if [[ $action == init ]]; then echo 'Uke source manifest resolved'; exit 0; fi
if [[ $action == sync || $action == build ]]; then
    git lfs version >/dev/null
    free_bytes=$(df -B1 --output=avail . | tail -1)
    min=200000000000
    if [[ $action == sync ]]; then min=450000000000; fi
    (( free_bytes >= min )) || die "Insufficient free space for $action"
    awk '/^MemTotal:/ {ok=($2 >= 60000000)} END {exit !ok}' /proc/meminfo || die 'Use a host with at least 64 GB RAM'
fi
case "$action" in
    probe) repo sync --no-manifest-update -c --fail-fast --no-clone-bundle -j2 device/xiaomi/uke device/xiaomi/sm8635-common ;;
    sync) repo sync --no-manifest-update -c --fail-fast --no-clone-bundle -j8 ;;
esac
verify_repo
while read -r path revision; do
    [[ $(xmllint --nonet --xpath "string(/manifest/project[@path='$path']/@revision)" "$resolved") == "$revision" ]] || die "Unexpected revision for $path"
    if [[ $action == sync || $action == build || $path == device/xiaomi/uke || $path == device/xiaomi/sm8635-common ]]; then
        [[ $(git -C "$path" rev-parse HEAD) == "$revision" ]] || die "Wrong checkout at $path"
        [[ -z $(git -C "$path" status --porcelain) ]] || die "Modified checkout at $path"
    fi
done < <(sed -n 's/.*path="\([^"]*\)".*revision="\([a-f0-9]\{40\}\)".*/\1 \2/p' "$here/uke.xml")
sha256sum --check --strict --quiet - <<'SUM'
2ce94b92b85de0e8483636e1649e8a6f539b7a13fff188a54c4d9369cf75bdb5  device/xiaomi/sm8635-common/BoardConfigCommon.mk
b78456b16eca217a1082125ab9eb2861b4e3a5e14ee6816365425565f1714926  device/xiaomi/sm8635-common/common.mk
96ce40a1f0fa3a9fe3a503c1295d6ff9ad63d5ef27154de86ec936b695696acf  device/xiaomi/uke/BoardConfig.mk
4278c08e44e64f56f842dc09be0dc02ad45d7966769a905e445065f58b6bb9ca  device/xiaomi/uke/device.mk
SUM
if [[ ! -e $product && ! -L $product ]]; then
    mkdir -p device/uke
    mkdir "$product"
    install -m600 "$here/product/"*.mk "$product/"
fi
[[ ! -L $product ]] || die 'Unexpected product symlink'
diff -r --no-dereference "$here/product" "$product"
echo 'Uke device and common sources matched. The kernel and vendor images remain excluded.'
if [[ $action == probe || $action == check ]]; then exit 0; fi
sha256sum --check --strict --quiet - <<'SUM'
258eaaeb1fc743ee5fd3a0ade38905be3bbfe3d2624d7fd477dd966a68d67eb6  vendor/lineage/vars/aosp_target_release
281104d4cd77fe4bf7b28454c917048dbe71b109aecc82cd172cfaa15a86e694  vendor/xiaomi/sm8635-common/sm8635-common-vendor.mk
dd087d6e4c9511a95787161406770873b2dbadf3fd3ec2af8f4882d4c0166abc  vendor/xiaomi/uke/uke-vendor.mk
SUM
if [[ $action == sync ]]; then
    repo manifest -r > "$resolved"
    install -m600 "$resolved" .repo/uke-sources.xml
    exit 0
fi
repo manifest -r > "$resolved"
cmp "$resolved" .repo/uke-sources.xml
[[ -z ${OUT_DIR:-} && -z ${OUT_DIR_COMMON_BASE:-} ]] || die 'Use the dedicated build output'
export OUT_DIR=$PWD/out/uke-framework
# Run Soong directly. The interactive LineageOS lunch helper can start
# a separate kernel build on some products.
export TARGET_PRODUCT=lineage_uke_senemos TARGET_RELEASE=cp2a TARGET_BUILD_VARIANT=userdebug
export TARGET_BUILD_TYPE=release SKIP_KERNEL_BUILD=true
unset INLINE_KERNEL_BUILDING TARGET_BUILD_APPS TARGET_BUILD_UNBUNDLED
export TARGET_PREBUILT_KERNEL=device/xiaomi/uke-kernel/kernel
[[ -s $TARGET_PREBUILT_KERNEL ]] || die 'Missing reference prebuilt'
soong=build/soong/soong_ui.bash
build_var() { "$soong" --dumpvar-mode "$1"; }
kernel_source=$(build_var TARGET_KERNEL_PLATFORM_SOURCE)
[[ $(build_var TARGET_DEVICE) == uke && $(build_var TARGET_ARCH) == arm64 &&
   $(build_var PLATFORM_SDK_VERSION) == 37 && $(build_var TARGET_PRODUCT) == lineage_uke_senemos &&
   $(build_var TARGET_PREBUILT_KERNEL) == "$TARGET_PREBUILT_KERNEL" &&
   -z $kernel_source ]] || die 'Unexpected Android product or kernel selection'
"$soong" --make-mode -j16 systemimage systemextimage productimage
cd "$OUT_DIR/target/product/uke"
for file in system.img system_ext.img product.img; do
    [[ -s $file && ! -L $file ]] || die "Missing $file"
done
sha256sum system.img system_ext.img product.img > framework.sha256
echo 'Framework partitions only. Do not flash these files.'
