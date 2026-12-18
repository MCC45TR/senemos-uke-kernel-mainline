#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Check the pre-dexpreopt APK or separate build inputs. No installation.
set -Eeuo pipefail
umask 077
export LC_ALL=C
check_picker() {
    aapt2 dump xmltree --file AndroidManifest.xml "$1" |awk '
        function finish() {
            if (picker) {
                seen++
                if (!internal || !excluded || !fixed || !resize || !own || process) bad++
            }
            if (service) {
                owners++
                if (!internal || !afterUnlock || process) bad++
            }
            activity=picker=internal=excluded=fixed=resize=own=process=service=bound=afterUnlock=0
        }
        /^[[:space:]]*E: / {
            # The picker declaration is a leaf with no filters or children.
            if ((picker || service) && index($0, "E: ") > depth) bad++
            finish()
            activity=($0 ~ /E: activity /)
            bound=($0 ~ /E: service /)
            depth=index($0, "E: ")
        }
        /:targetActivity\(0x[0-9a-f]+\)="org[.]senemos[.]session[.]AppPicker"/ {bad++}
        (activity || bound) && /:process\(0x[0-9a-f]+\)=/ {process=1}
        bound && /:name\(0x01010003\)="org[.]senemos[.]session[.]WindowService"/ {service=1}
        bound && /:directBootAware\(0x[0-9a-f]+\)=false$/ {afterUnlock=1}
        activity && /:name\(0x01010003\)="org[.]senemos[.]session[.]AppPicker"/ {picker=1}
        (activity || bound) && /:exported\(0x01010010\)=false$/ {internal=1}
        activity && /:excludeFromRecents\(0x01010017\)=true$/ {excluded=1}
        activity && /:allowTaskReparenting\(0x01010204\)=false$/ {fixed=1}
        activity && /:resizeableActivity\(0x010104f6\)=true$/ {resize=1}
        activity && /:taskAffinity\(0x01010012\)=""$/ {own=1}
        END {finish(); if (seen!=1 || owners!=1 || bad) exit 1}'
}
if [[ $# == 2 && $1 == --picker-manifest ]];then
    check_picker "$2"
    echo 'PASS non-exported SystemUI picker manifest'
    exit 0
fi
if [[ $# == 4 && $1 == --inputs ]]; then
    mode=inputs
    code=$(realpath -e -- "$3")
    lib=$(realpath -e -- "$4")
    apk=$(realpath -e -- "$2")
elif [[ $# == 1 ]]; then
    mode=apk
    apk=$(realpath -e -- "$1")
    code=$apk
else
    echo "Usage: $0 HOSTED_APK | --picker-manifest APK | --inputs BASE_APK SHELL_DEX ARM64_LIBRARY" >&2
    exit 2
fi
tmp=$(mktemp -d)
trap 'find "$tmp" -depth -delete' EXIT
cd "$tmp"
aapt2 dump permissions "$apk" >permissions
grep -Fxq 'package: com.android.systemui' permissions
grep -Fxq "uses-permission: name='android.permission.SUBSCRIBE_TO_KEYGUARD_LOCKED_STATE'" permissions
grep -Fxq "uses-permission: name='android.permission.INJECT_EVENTS'" permissions
zipalign -c -P 16 4 "$apk"
unzip -Z1 "$apk" >files
grep -Fxq 'lib/arm64-v8a/liblunaris_water_ripple.so' files
path=lib/arm64-v8a/libuke_frames.so
if [[ $mode == apk ]]; then
    check_picker "$apk"
    [[ $(grep -Fxc "$path" files) == 1 ]] || {
        echo 'Expected one embedded ARM64 frame library' >&2
        exit 1
    }
    unzip -lv "$apk" "$path" |awk -v p="$path" '$NF==p && $2=="Stored" {n++} END {exit n!=1}'
    unzip -p "$apk" "$path" >libuke_frames.so
    lib=$tmp/libuke_frames.so
fi
readelf -h "$lib" |grep -Eq 'Machine: +AArch64$'
readelf -d "$lib" |grep -Fq 'Library soname: [libuke_frames.so]'
nm -D --defined-only "$lib" |awk '$2=="T" && $3~/^Java_/ {print $3}' |sort >exports
printf 'Java_org_senemos_session_%s\n' FrameStream_{readPacket,write} SessionLink_{discard,recv,send} |cmp - exports
dexdump -d "$code" |awk -F"'" '
    /^  Class descriptor  : / {owner=$2; print owner}
    owner ~ /^Lorg\/senemos\/session\// && /invoke-.*Landroid\/hardware\/input\/InputManager;[.]injectInputEvent:/ {
        if (!index($0,"injectInputEvent:(Landroid/view/InputEvent;II)Z ")) bad++
        calls++
    }
    END {
        if (!calls || bad) {
            print "Missing or unrestricted hosted input dispatch" >"/dev/stderr"
            exit 1
        }
    }' >classes
for name in AppPicker ContactRoute FrameStream HostedDisplay HostedOutputs HostedSession SessionLink ShellWindows TaskWatch WindowLock WindowService WindowWire;do
    [[ $(grep -Fxc "Lorg/senemos/session/$name;" classes) == 1 ]] || {
        echo "Missing or duplicate hosted class $name" >&2
        exit 1
    }
done
if [[ $mode == inputs ]]; then
    echo 'PASS separate DEX and ARM64 inputs with base SystemUI manifest. No combined APK tested.'
else
    echo 'PASS hosted PenguinSystemUI APK contents. Signing, installation and startup remain untested.'
fi
