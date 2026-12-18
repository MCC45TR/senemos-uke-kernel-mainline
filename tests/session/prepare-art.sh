#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Private PC test only. Never install this partial userspace or its test DEX.
set -Eeuo pipefail
umask 077
export LC_ALL=C
canvas=false
if [[ ${1:-} == --canvas ]]; then canvas=true; shift; fi
[[ $# == 6 ]] || {
    echo "Usage: $0 [--canvas] SYSTEM_IMG ANDROID_ARM64_CXX ANDROID_JAR D8_JAR QEMU_AARCH64_STATIC NEW_DIRECTORY" >&2
    exit 2
}
: "${JAVA_HOME:?provide a host JDK}"
src=$(cd -- "$(dirname -- "$0")" && pwd)
guest=$src/../../boot/session/android
system=$(realpath -e -- "$1")
cxx=$(realpath -s -- "$2")
sdk=$(realpath -e -- "$3")
d8=$(realpath -e -- "$4")
qemu=$(realpath -e -- "$5")
output=$(realpath -sm -- "$6")
[[ -f $system && -x $qemu && ! -L $output && ! -e $output ]]
check_system() {
    [[ $(sha256sum < "$system" | cut -d' ' -f1) == c7de75046ed5c5898bef2de3e8f2d043eb20b2e52ddeb322262b3d63836ff1a4 ]]
}
check_system
work=$(mktemp -d -- "$(dirname -- "$output")/.session-art.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
cd "$work"
"$src/frames-build.sh" "$cxx" "$sdk" "$d8" "$work/root"
mkdir -p root/{apex,app,generated,system/{bin,etc,lib64}} fixture
ln -s "$qemu" root/qemu-aarch64-static
ln root/libuke_frames.so root/app/libuke_frames.so
ln root/classes.dex root/app/classes.dex
install -m700 "$src"/frames-{art,bionic}.sh root/
# Keep test-only code in a separate DEX and native library.
"$JAVA_HOME/bin/javac" --release 17 -Xlint:all -Werror -cp "$sdk" -d classes "$guest"/*.java
peers=("$src"/{FramePeer,SessionPeer}.java)
mkdir headers
shell_classes=()
if $canvas; then
    # Compile-only declarations for ROM fields absent from the public SDK.
    # ART resolves them against the system image. Never load these headers.
    "$JAVA_HOME/bin/javac" --release 17 -Xlint:all -Werror -cp "$sdk" -d headers \
        "$src"/platform/headers/*.java
    peers+=("$src/CanvasPeer.java" "$src"/platform/*.java "$guest"/../platform/*.java)
    # Real manager under test with stand-ins for boot callbacks and binding.
    peers+=("$guest"/../server/HostedWindow{Decisions,Manager,Request,Socket}.java "$src"/server/fixture/*.java)
fi
"$JAVA_HOME/bin/javac" --release 17 -Xlint:all -Werror -cp "headers:classes:$sdk" -d tests "${peers[@]}"
if $canvas; then
    shell_classes=(tests/com/android/wm/shell/*.class tests/com/android/server/{,uke/}*.class)
fi
"$JAVA_HOME/bin/java" -cp "$d8" com.android.tools.r8.D8 --min-api 35 --map-diagnostics warning error \
    --lib "$sdk" --classpath classes --output fixture tests/org/senemos/session/*.class "${shell_classes[@]}"
mv fixture/classes.dex root/app/tests.dex
chmod 400 root/app/*.dex
"$cxx" -std=c++20 -Wall -Wextra -Werror -O2 -fPIC -shared -nostdlib++ -fno-exceptions -fno-rtti \
    -mbranch-protection=standard -fstack-protector-strong -Wl,-z,relro,-z,now,-z,defs,-z,max-page-size=16384 \
    -Wl,-soname,libuke_test_poll.so "$src/poll.cpp" -o root/app/libuke_test_poll.so

dump() {
    debugfs -R "dump $2 $3" "$1" 2>>extract.log
    [[ -s $3 && ! -L $3 ]]
}
tree() {
    debugfs -R "rdump /$1 $dst" payload.img 2>>extract.log
    [[ -d $dst/$1 && ! -L $dst/$1 ]]
}
# Describe the seven selected modules to the matching linkerconfig tool.
# Version codes come from the pinned APEX manifests. No apexd state is used.
{
    echo '<?xml version="1.0" encoding="utf-8" standalone="yes"?>'
    echo '<apex-info-list>'
    for module in art runtime conscrypt i18n tzdata os.statsd tethering; do
        name=com.android.$module
        dst=root/apex/$name
        mkdir -p "$dst"
        version=370399999
        if [[ $module == runtime || $module == i18n ]]; then version=1; fi
        case $module in
            art|conscrypt|tethering)
                dump "$system" "/system/apex/$name.capex" source.capex
                unzip -p source.capex original_apex > source.apex
                unlink source.capex;;
            *) dump "$system" "/system/apex/$name.apex" source.apex;;
        esac
        unzip -p source.apex apex_manifest.pb > "$dst/apex_manifest.pb"
        unzip -p source.apex apex_payload.img > payload.img
        unlink source.apex
        tree etc
        case $module in
            art|conscrypt|i18n) tree lib64; tree javalib;;
            runtime)
                mkdir -p "$dst/lib64/bionic"
                for f in libc libm libdl libdl_android; do
                    dump payload.img "/lib64/bionic/$f.so" "$dst/lib64/bionic/$f.so"
                done;;
            os.statsd|tethering)
                mkdir "$dst/lib64"
                files=(libstatspull.so libstatssocket.so)
                if [[ $module == tethering ]]; then files=(libcom.android.tethering.connectivity_native.so libc++.so); fi
                for f in "${files[@]}"; do dump payload.img "/lib64/$f" "$dst/lib64/$f"; done;;
        esac
        if [[ $module == runtime || $module == art ]]; then
            mkdir "$dst/bin"
            files=(linker64 linkerconfig)
            if [[ $module == art ]]; then files=(dalvikvm64); fi
            for f in "${files[@]}"; do dump payload.img "/bin/$f" "$dst/bin/$f"; chmod 700 "$dst/bin/$f"; done
        fi
        unlink payload.img
        printf '  <apex-info moduleName="%s" modulePath="/system/apex/%s.apex" preinstalledModulePath="/system/apex/%s.apex" versionCode="%s" versionName="%s" isFactory="true" isActive="true"/>\n' \
            "$name" "$name" "$name" "$version" "$version"
    done
    echo '</apex-info-list>'
} > root/apex/apex-info-list.xml

for f in linker.config.pb llndk.libraries.txt public.libraries.txt sanitizer.libraries.txt; do
    dump "$system" "/system/etc/$f" "root/system/etc/$f"
done
ln -s /apex/com.android.runtime/bin/linker64 root/system/bin/linker64
for f in libc libdl libdl_android libm; do
    ln -s "/apex/com.android.runtime/lib64/bionic/$f.so" "root/system/lib64/$f.so"
done
debugfs -R 'ls -p /system/lib64' "$system" 2>>extract.log |
    awk -F/ '$3~/^100/ && $6~/^[a-zA-Z0-9_@.+-]+[.]so$/ {print $6}' | sort -u > available
# Public system libraries preload at VM creation. Include dependencies
# actually present in system. APEX exports remain in their own namespaces.
for ((round = 0; round < 16; ++round)); do
    {
        printf '%s\n' libartpalette-system.so heapprofd_client_api.so liblog.so libz.so libbinder_ndk.so
        awk '/^[^# ]+[.]so$/ {print $1}' root/system/etc/public.libraries.txt
        find root/system/lib64 -type f -name '*.so' -exec readelf -d {} + |
            sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p'
    } | sort -u > needed
    comm -12 available needed | while read -r f; do
        if [[ ! -s root/system/lib64/$f ]]; then echo "dump /system/lib64/$f root/system/lib64/$f"; fi
    done > plan
    [[ -s plan ]] || break
    debugfs -f plan "$system" >>extract.log 2>&1
done
[[ ! -s plan ]]
if $canvas; then
    mkdir root/system/framework
    for jar in framework framework-graphics framework-location ext telephony-common voip-common \
            ims-common framework-ondeviceintelligence-platform WfdCommon; do
        dump "$system" "/system/framework/$jar.jar" "root/system/framework/$jar.jar"
    done
    dump "$system" /system/build.prop build.prop
    for property in ro.system.product.cpu.abilist{,64}=arm64-v8a \
            ro.build.version.{sdk=37,sdk_full=37.0,release=17,codename=REL,all_codenames=REL}; do
        grep -Fxq "$property" build.prop
    done
    c++ -std=c++20 -Werror -Wall -Wextra "$src/canvas-metadata.cpp" -o metadata
    ./metadata > root/abi
    chmod 400 root/abi
    "$cxx" -std=c++20 -Wall -Wextra -Werror -O2 -fPIE -pie -nostdlib++ -fno-exceptions -fno-rtti \
        -mbranch-protection=standard -fstack-protector-strong -Wl,-z,relro,-z,now,-z,defs,-z,max-page-size=16384 \
        -Lroot/system/lib64 -Lroot/apex/com.android.art/lib64 "$src/canvas-runtime.cpp" \
        -lnativehelper -landroid_runtime -o root/system/bin/canvas-test
    install -m700 "$src/frames-canvas.sh" root/
fi
check_system
# Expose only the scratch configuration directory for writes.
timeout -k 2 15 bwrap --unshare-all --die-with-parent --clearenv \
    --ro-bind "$qemu" /qemu --ro-bind "$work/root/apex" /apex --ro-bind "$work/root/system" /system \
    --bind "$work/root/generated" /linkerconfig --dev /dev --proc /proc --tmpfs /tmp \
    --setenv ANDROID_ROOT /system -- /qemu \
    -E LD_LIBRARY_PATH=/apex/com.android.runtime/lib64/bionic:/system/lib64 \
    /apex/com.android.runtime/bin/linkerconfig --target /linkerconfig
[[ -s root/generated/com.android.art/ld.config.txt && -s root/generated/ld.config.txt ]]
(cd root; sha256sum --strict --quiet -c SHA256SUMS)
mv -nT -- root "$output"
[[ ! -e root ]]
echo 'Private ARM64 ART session fixture prepared.'
