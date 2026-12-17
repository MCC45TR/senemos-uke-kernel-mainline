#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Exercise the original and overlaid ResourceManager loop with synthetic
# stat results and KMS probes. No DRM master or hardware access.
set -Eeuo pipefail
umask 077
export LC_ALL=C GIT_NO_LAZY_FETCH=1
[[ $# == 1 || $# == 2 ]] || { echo "Usage: $0 ANDROID_ROOT [NDK_R28C_ZIP]" >&2;exit 2; }
repo=$(cd "$(dirname "$0")/../.." && pwd)
helper=$repo/boot/android17/penguin/drm-primary.sh
projects=$(realpath -e "$1/.repo/projects")
project=$projects/external/drm_hwcomposer.git
if [[ $# == 2 ]];then zip=$(realpath -e "$2");fi
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
cd "$work"
git --no-replace-objects --git-dir="$project" show HEAD:drm/ResourceManager.cpp >original
bash "$helper" prepare original >overlay
[[ $(sha256sum <overlay) == '3e9be102002c1fafbcb5accba70336eb04b420e1ca757924f5e4398a80561e1e  -' ]]
if bash "$helper" prepare overlay >repeated;then exit 1;fi
cat >test.cpp <<'CPP'
#include <cassert>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <map>
#include <optional>
#include <sstream>
#include <sys/stat.h>
#include <vector>

using Port = std::pair<std::string, uint32_t>;
using Result = std::vector<std::optional<Port>>;
enum Device { gpu, kms, denied };
static std::map<std::string, Device> nodes;
static unsigned probes;
struct Properties {
    static inline std::string pattern;
    static auto GetDevicePath() {return pattern;}
};
static int lookup(const char* path, struct stat*) {
    assert(++probes <= 64);
    if (nodes.count(path) && nodes.at(path) != denied) return 0;
    errno = nodes.count(path) ? EACCES : ENOENT;
    return -1;
}
struct DrmDevice {
    static std::optional<Port> CreateInstance(const std::string& path, void*, uint32_t idx) {
        if (nodes.count(path) && nodes.at(path)==kms) return Port{path,idx};
        return {};
    }
};
struct ResourceManager {
    Result drms_;
    void scan() {
#define ALOGI(...) std::printf(__VA_ARGS__)
#define stat(...) lookup(__VA_ARGS__)
#include "loop.inc"
#undef stat
    }
};
static Result scan(std::string pattern="") {
    probes=0;
    Properties::pattern=pattern;
    ResourceManager manager;
    manager.scan();
    return manager.drms_;
}
int main() {
    const std::string base="/dev/dri/card";
    nodes={{base+"1",gpu},{base+"2",kms},{"/dev/dri/renderD128",gpu}};
    const Result fitted{Port{base+"2",0}};
#ifdef ORIGINAL
    assert(scan().empty() && probes==1);
#else
    assert(scan()==fitted);
    assert(scan(base+"%")==fitted);
    assert(scan(base+"2")==fitted && !probes);
    assert(scan(base+"1").empty() && !probes);
    nodes[base+"0"]=kms;
    assert((scan()==Result{Port{base+"0",0},Port{base+"2",1}}));
    nodes={{base+"63",kms},{base+"64",kms}};
    assert((scan()==Result{Port{base+"63",0}} && probes==64));
    nodes={{base+"0",denied},{base+"2",kms}};
    assert(scan().empty() && probes==1);
    nodes={{"other1",kms}};
    assert(scan("other%").empty() && probes==1);
    nodes.clear();
    assert(scan().empty() && probes==64);
#endif
}
CPP
for source in original overlay;do
    sed -n '/^  std::string path_pattern = Properties::GetDevicePath();/,/^  \/\/ Ensure that Backends/{ /^  \/\/ Ensure that Backends/!p; }' "$source" >loop.inc
    opts=()
    if [[ $source == original ]];then opts+=(-DORIGINAL);fi
    g++ -Wall -Wextra -Werror -std=c++17 "${opts[@]}" test.cpp -o scan
    ./scan >"$source.log"
done
echo 'PASS primary numbering gaps, split GPU and KMS, port groups, explicit paths and scan bounds'
[[ $# == 2 ]] || exit 0

# Compile the full upstream translation unit separately from the loop
# fixture. No mocked system or hardware interfaces in the ARM64 object.
[[ $(sha256sum <"$zip") == 'dfb20d396df28ca02a8c708314b814a4d961dc9074f9a161932746f815aa552f  -' ]]
unzip -q "$zip" 'android-ndk-r28c/toolchains/llvm/prebuilt/linux-x86_64/sysroot/usr/include/*'
sysroot=$PWD/android-ndk-r28c/toolchains/llvm/prebuilt/linux-x86_64/sysroot
get_headers() {
    local path=$1
    shift
    mkdir -p "$path"
    git --no-replace-objects --git-dir="$projects/$path.git" archive HEAD "$@" |tar -xf - -C "$path"
}
get_headers external/drm_hwcomposer
get_headers external/libdrm include xf86drm.h xf86drmMode.h
get_headers external/libdisplay-info include
get_headers system/libbase include
get_headers system/logging liblog/include
get_headers system/core libcutils/include libsystem/include libutils/include libutils/binder/include
get_headers hardware/libhardware include include_all
get_headers frameworks/native libs/nativebase/include libs/nativewindow/include libs/ui/include
src=external/drm_hwcomposer/drm/ResourceManager.cpp
cmp original "$src"
cp overlay "$src"
clang++ --target=aarch64-linux-android35 --sysroot="$sysroot" -isystem "$sysroot/usr/include/c++/v1" \
    -std=gnu++17 -Wall -Werror -DANDROID -DHAS_LIBDISPLAY_INFO '-DLOG_TAG="drmhwc"' -fPIC -O2 \
    -Iexternal/drm_hwcomposer -Iexternal/libdrm -Iexternal/libdrm/include/drm -Iexternal/libdisplay-info/include \
    -Isystem/libbase/include -Isystem/logging/liblog/include -Isystem/core/{libcutils,libsystem,libutils,libutils/binder}/include \
    -Ihardware/libhardware/{include,include_all} -Iframeworks/native/libs/{nativebase,nativewindow,ui}/include \
    -c "$src" -o ResourceManager.o
readelf -hW ResourceManager.o | grep -E 'Machine: +AArch64$' >/dev/null
strings -a ResourceManager.o | grep -Fx 'DRM KMS primary %s in port group %u' >/dev/null
sha256sum ResourceManager.o
echo 'PASS full Android ARM64 ResourceManager object. No linked service or panel proof.'
