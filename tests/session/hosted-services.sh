#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Extend the disposable PC VM fixture. Never alter the source checkout or ROM.
set -Eeuo pipefail
umask 077
export LC_ALL=C GIT_NO_LAZY_FETCH=1 GIT_NO_REPLACE_OBJECTS=1
unset GIT_DIR GIT_WORK_TREE GIT_INDEX_FILE GIT_COMMON_DIR GIT_OBJECT_DIRECTORY
export GIT_CONFIG_GLOBAL=/dev/null GIT_CONFIG_NOSYSTEM=1
[[ $# == 3 && -f manifest && -f libselinux.so && ! -e source ]]
tests=$(cd "$(dirname "$0")" && pwd)
projects=$(realpath -e "$1")
patch=$(realpath -e "$2")
system=$(realpath -e "$3")
work=$PWD
seldir=$work/source
abi=$(realpath -e "$ANDROID_ABI")
ndk=$(realpath -e "$ANDROID_SYSROOT")
PATH="$(dirname "$ANDROID_CLANG"):$PATH"
export PATH
: >empty
cat >>manifest <<'EOF'
dir /private 0755 0 0
dir /system/etc 0755 0 0
dir /system/etc/selinux 0755 0 0
file /dev/kmsg empty 0666 0 0
EOF
while read -r hash file; do
    [[ $hash =~ ^[a-f0-9]{64}$ && $file =~ ^[a-zA-Z0-9_][a-zA-Z0-9_.+-]*$ && ! -e $file ]]
    if [[ $file == plat_service_contexts ]]; then
        src=/system/etc/selinux/$file
    else
        src=/system/lib64/$file
    fi
    debugfs -R "dump $src $file" "$system"
    echo "file $src $file 0644 0 0" >>manifest
done <"$tests/hosted-services.sha256"
sha256sum --strict -c "$tests/hosted-services.sha256"
[[ $(awk '$2=="u:object_r:service_manager_service:s0" {print $1}' plat_service_contexts) == manager ]]
mkdir "$seldir"
cd "$seldir"
pulltree() {
    local name=$1
    shift
    mkdir -p "$name"
    git --git-dir="$projects/$name.git" archive HEAD "$@" | tar -C "$name" -xf -
}
pulltree external/selinux libselinux
pulltree system/logging liblog/include
pulltree system/libbase include
pulltree system/core libcutils/include libpackagelistparser/include
pulltree external/pcre include src/pcre2.h.generic
git -C external/selinux apply --whitespace=error-all "$patch"
cd external/selinux/libselinux
mapfile -t files < <(sed -n 's/^[ ]*"\(src\/.*\.c\)",$/\1/p' Android.bp | sort -u)
[[ ${#files[@]} == 47 ]]
flags=(-DANDROID -D_GNU_SOURCE -DNO_PERSISTENTLY_STORED_PATTERNS -DDISABLE_SETRANS
       -DDISABLE_BOOL -DNO_MEDIA_BACKEND -DNO_X_BACKEND -DNO_DB_BACKEND -DUSE_PCRE2
       -DAUDITD_LOG_TAG=1003 -DHAVE_STRLCPY -DHAVE_REALLOCARRAY)
"$ANDROID_CLANG" --target=aarch64-linux-android35 --sysroot="$ndk" -std=gnu11 -O2 \
    -fPIC -fuse-ld=lld -nostdlib -shared -Wl,-soname,libselinux.so \
    -Wl,--version-script,exported.map.txt -Wl,--no-undefined -Iinclude -Isrc \
    -I"$seldir"/system/logging/liblog/include -I"$seldir"/system/libbase/include \
    -I"$seldir"/system/core/libcutils/include -I"$seldir"/system/core/libpackagelistparser/include \
    -I"$seldir"/external/pcre/include "${flags[@]}" "$abi/crtbegin_so.o" "${files[@]}" \
    "$work"/{libpcre2,liblog,libpackagelistparser,libc}.so \
    "$abi/libclang_rt.builtins-aarch64-android.a" "$abi/crtend_so.o" -o "$work/hosted-libselinux.so"
cd "$work"
for lib in libselinux.so hosted-libselinux.so; do
    readelf --dyn-syms --wide "$lib" | awk '$7!="UND" && $5=="GLOBAL"{print $8}' | sort >"$lib.exports"
done
test -s libselinux.so.exports
diff -u libselinux.so.exports hosted-libselinux.so.exports
sed -i 's|^file /system/lib64/libselinux.so libselinux.so |file /system/lib64/libselinux.so hosted-libselinux.so |' manifest
