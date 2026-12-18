#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Check the pre-dexpreopt APK or separate build inputs. No installation.
set -Eeuo pipefail
umask 077
export LC_ALL=C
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
    echo "Usage: $0 HOSTED_APK | --inputs BASE_APK SHELL_DEX ARM64_LIBRARY" >&2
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
for name in ContactRoute FrameStream HostedDisplay HostedOutputs HostedSession SessionLink ShellWindows TaskWatch WindowLock;do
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
