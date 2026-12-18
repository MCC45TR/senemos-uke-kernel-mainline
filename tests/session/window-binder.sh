#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Build only a PC emulator fixture. Link to the prepared ROM's platform
# libraries in the system process, never in an app class loader.
set -Eeuo pipefail
umask 077
export LC_ALL=C GIT_NO_LAZY_FETCH=1 GIT_NO_REPLACE_OBJECTS=1
unset GIT_DIR GIT_WORK_TREE GIT_INDEX_FILE GIT_COMMON_DIR GIT_OBJECT_DIRECTORY
export GIT_CONFIG_GLOBAL=/dev/null GIT_CONFIG_NOSYSTEM=1
[[ $# == 4 ]] || { echo "Usage: $0 REPO_PROJECTS CANVAS_ROOT ANDROID_ARM64_CXX NEW_RUNNER" >&2; exit 2; }
projects=$(realpath -e -- "$1")
art=$(realpath -e -- "$2")
cxx=$(realpath -s -- "$3")
out=$(realpath -e -- "$(dirname -- "$4")")/$(basename -- "$4")
[[ -x $cxx && ! -e $out && ! -L $out ]]
src=$(cd -- "$(dirname -- "$0")" && pwd)
tmp=$(mktemp -d)
trap 'find "$tmp" -depth -delete' EXIT
cd "$tmp"
headers=()
extract() {
    local repo=$1 revision=$2 path
    shift 2
    [[ $(git --git-dir="$projects/$repo.git" rev-parse HEAD) == "$revision" ]]
    mkdir -p "$repo"
    git --git-dir="$projects/$repo.git" archive "$revision" "$@" |tar -xf - -C "$repo"
    for path in "$@"; do headers+=(-isystem "$repo/$path"); done
}
extract frameworks/native b0f3f5b2f9bf68419c3727b26040b562aeff8184 libs/binder/include
extract system/core 9fe2ca4189502bb312bbcf173daed60e28619083 \
    libcutils/include libutils/binder/include libutils/include libsystem/include
extract system/logging 4010206fb6dacb689efd5c24b567170d6f27b7f9 liblog/include
extract system/libbase 57472395e655f3103fbcf93c8815a1568458a93f include
"$cxx" -DUKE_TEST_WINDOW_BINDER -std=c++20 -O2 -fPIE -pie -fno-rtti -fno-exceptions \
    -Wall -Wextra -Werror -nostdlib++ -mbranch-protection=standard -fstack-protector-strong \
    -Wl,-z,relro,-z,now,-z,defs,-z,max-page-size=16384 "${headers[@]}" \
    -L"$art/system/lib64" -L"$art/apex/com.android.art/lib64" \
    "$src/canvas-runtime.cpp" "$src/window-binder.cpp" \
    -lnativehelper -lbinder -landroid_runtime -lutils -lc++ -o window-test
readelf -h window-test |grep -Eq 'Machine: +AArch64$'
mv -nT window-test "$out"
[[ ! -e window-test ]]
sha256sum <"$out"
