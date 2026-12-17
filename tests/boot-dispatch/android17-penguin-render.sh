#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC test. Use SELinux from the matching Android source tree.
set -Eeuo pipefail
export LC_ALL=C GIT_NO_LAZY_FETCH=1 GIT_TERMINAL_PROMPT=0
umask 077
[[ $# == 3 ]] || { echo "Usage: $0 ANDROID_ROOT PRODUCT_OUT LIBSEPOL_DIR" >&2;exit 2; }
repo=$(cd "$(dirname "$0")/../.." && pwd)
helper=$repo/boot/android17/penguin/render-contexts.sh
project=$(realpath -e "$1/.repo/projects/device/qcom/sepolicy_vndr.git")
drm=$(realpath -e "$1/.repo/projects/external/libdrm.git")
product=$(realpath -e "$2")
lib=$(realpath -e "$3")
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
cd "$work"
git --no-replace-objects --git-dir="$project" show HEAD:generic/vendor/common/file_contexts >original
bash "$helper" prepare original >new
bash "$helper" verify new
if bash "$helper" prepare new >refused;then exit 1;fi
(cd "$product";sha256sum --strict --quiet -c policy.sha256)
ctx=$product/vendor/etc/selinux/vendor_file_contexts
policy=$product/odm/etc/selinux/precompiled_sepolicy
mode=vendor
# For framework-only outputs, model only the two label changes. Also
# accept a completed vendor build and test its emitted labels directly.
if bash "$helper" verify "$ctx";then
    cp "$ctx" candidate
else
    [[ ! -e $product/vendor.img && ! -e $product/vendor.sha256 ]]
    case $(sha256sum <"$ctx") in
        "16f5f43a76b7e23ea81fbb8f10242dbdbfa78dfa5cf7ec1cd48a26d4ceb9c2b9  -"|\
        "175a95bdc39b1fa8beb364097663c2d4b5784696a74c3acc90c216a708312a04  -"|\
        "9645273f7ef6df6018a12dd9c05ef94f6127fd1341b2717c9d4adb55f04c907e  -") ;;
        *) exit 1;;
    esac
    if [[ $(sha256sum <"$policy") == '648dd8393ee0c875526f2cdd0e56ef62fa8f1f2eb7bfb824ca05ab0503dbbc4d  -' ]];then
        mode=framework
        echo "Original framework policy. Expect blocked GPU discovery."
    fi
    echo "Modeling the two proposed /dev/dri labels"
    grep -Fxq "$(grep '^/dev/dri/renderD128 ' original)" "$ctx"
    sed '/^\/dev\/dri\/renderD128 /d' "$ctx" >candidate
    grep -E '^/dev/dri( |/renderD128 )' new >>candidate
fi
bash "$helper" installed candidate
sed '\|^/dev/dri/card\[0-9\] |d' candidate >missing
if bash "$helper" installed missing;then exit 1;fi
cp candidate incorrect
echo '/dev/dri/card2 u:object_r:device:s0' >>incorrect
if bash "$helper" installed incorrect;then exit 1;fi
# Use the ROM's libdrm implementation with a private Linux filesystem
# fixture. Redirect only the five calls in this disposable host object.
[[ $(git --git-dir="$drm" rev-parse HEAD) == bd8ced7aa3ee9a44091e261764338685afb75375 ]]
mkdir source nodes minors
touch nodes/{card1,card2,renderD128} minors/{card1,renderD128}
cat >identity <<'OF'
OF_FULLNAME=/soc/qcom,kgsl-3d0@3d00000
OF_COMPATIBLE_N=2
OF_COMPATIBLE_0=qcom,adreno-43030b00
OF_COMPATIBLE_1=qcom,adreno
OF
git --no-replace-objects --git-dir="$drm" archive HEAD xf86drm.c xf86drm.h include/drm \
    libdrm_macros.h util_math.h generated_static_table_fourcc.h |
    tar -xf - -C source
gcc -O2 -DMAJOR_IN_SYSMACROS -D_GNU_SOURCE -Isource/include/drm \
    -ffunction-sections -fdata-sections -c source/xf86drm.c -o drm.o
for call in stat fstat fopen opendir readlink;do echo "$call fixture_$call";done >calls
objcopy --redefine-syms=calls drm.o fixture.o
nm -u fixture.o | awk '$2 ~ /^fixture_/ {print $2}' |sort >hooks
awk '{print $2}' calls |sort |cmp - hooks
g++ -std=c++17 -O2 -Wall -Wextra -Werror -I"$lib/include" -Isource -Isource/include/drm \
    "$repo"/tests/boot-dispatch/android17-penguin-{render,drm}.cpp fixture.o \
    -Wl,--gc-sections "$lib/src/libsepol.a" -o decisions
check_contexts() {
    local dir gpu primary node
    dir=$(matchpathcon -n -f "$1" /dev/dri)
    gpu=$(matchpathcon -n -f "$1" /dev/dri/renderD128)
    for node in card0 card1 card2;do
        primary=$(matchpathcon -n -f "$1" "/dev/dri/$node") || return 1
        ./decisions "$policy" "$dir" "$gpu" "$primary" "$mode" || return 1
    done
}
check_contexts candidate
for node in card0 renderD128;do
    sed "\\|^/dev/dri/$node |{s/graphics_device/flip/;s/gpu_device/graphics_device/;s/flip/gpu_device/;}" candidate >bad
    if bash "$helper" verify bad || check_contexts bad 2>why;then exit 1;fi
    grep -q 'Unexpected Android policy decision' why
done
echo "PASS $mode DRM node and sysfs policy checks. No hardware test."
