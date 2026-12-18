#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Emit separate patches for a disposable hosted checkout. Never edit the ROM tree.
set -Eeuo pipefail
umask 077
export LC_ALL=C GIT_NO_LAZY_FETCH=1 GIT_NO_REPLACE_OBJECTS=1
unset GIT_DIR GIT_WORK_TREE GIT_INDEX_FILE GIT_COMMON_DIR GIT_OBJECT_DIRECTORY
export GIT_CONFIG_GLOBAL=/dev/null GIT_CONFIG_NOSYSTEM=1
[[ $# == 2 ]] || { echo "Usage: $0 REPO_PROJECTS NEW_DIRECTORY" >&2; exit 2; }
src=$(cd -- "$(dirname -- "$0")" && pwd)
projects=$(realpath -e -- "$1")
out=$(realpath -m -- "$2")
[[ ! -e $2 && ! -L $2 ]]
tmp=$(mktemp -d)
trap 'find "$tmp" -depth -delete' EXIT
cd "$tmp"
shell=libs/WindowManager/Shell
owner=$shell/uke
ui=packages/apps/PenguinSystemUI
mkdir -p "frameworks/base/$shell" "$ui"
extract() {
    git --git-dir="$projects/$1.git" show "HEAD:$2" >"$1/$2"
    printf '%s  %s\n' "$3" "$1/$2" | sha256sum --check -
}
extract frameworks/base "$shell/Android.bp" 7d99e5e8e783833de204d392917176eed141322d39a805a5c1a63ca9628bb392
extract "$ui" Android.bp 05be319a5e06b6bbb4f52d52025d52ecf51bc0f04429e72716b57e70e383981c
extract "$ui" AndroidManifest.xml 21dda14cb5099f16b071e0ed54a60fc0b71cb1052fb4afb39e5ffd6f0a2984a5
extract "$ui" proguard.flags 07eda4f6428c79d15acbe3b940ffa9a1a2a5a219d5ae90cbaf0b32d8a7408873

# Use a temporary index per component so both patches apply at the project root.
for tree in frameworks/base "$ui"; do
    git -C "$tree" init -q --template=
    git -C "$tree" add -f .
done
(
    cd frameworks/base
    sed -i '/^    name: "WindowManager-Shell",$/,/^}/ {
        /^    srcs: \[$/a\        ":uke_hosted_shell_sources",
    }' "$shell/Android.bp"
    mkdir -p "$owner"/{android,platform}
    cp "$src"/{Android.bp,contacts.hpp,control.hpp,frames.hpp,../../LICENSE} "$owner/"
    cp "$src/android/frame-jni.cpp" "$owner/android/"
    sed -n '/name: "uke_hosted_shell_sources",/,/^}/s/^[[:space:]]*"\([^"]*\.java\)",$/\1/p' \
        "$src/Android.bp" >"$tmp/list"
    [[ $(wc -l <"$tmp/list") == 10 ]]
    while read -r path; do
        [[ $path =~ ^(android|platform)/[A-Za-z]+\.java$ ]]
        cp "$src/$path" "$owner/$path"
    done <"$tmp/list"
    # Android license metadata follows the sources into the hosted tree.
    cat >>"$owner/Android.bp" <<'EOF'

license {
    name: "uke_hosted_shell_license",
    license_kinds: ["SPDX-license-identifier-MIT"],
    license_text: ["LICENSE"],
}
EOF
    sed -i '/^    name: "\(uke_hosted_shell_sources\|libuke_frames\)",$/a\    licenses: ["uke_hosted_shell_license"],' "$owner/Android.bp"
    git add -N -f "$owner"
    git diff --no-ext-diff --no-textconv --src-prefix=a/ --dst-prefix=b/ >"$tmp/frameworks-base.patch"
)
(
    cd "$ui"
    sed -i '/^    <\/application>$/i\        <activity\n            android:name="org.senemos.session.AppPicker"\n            android:label="@string/uke_hosted_picker_title"\n            android:exported="false"\n            android:allowTaskReparenting="false"\n            android:excludeFromRecents="true"\n            android:resizeableActivity="true"\n            android:taskAffinity=""\n            android:theme="@android:style/Theme.DeviceDefault.DayNight" />' AndroidManifest.xml
    mkdir -p res/{values,values-tr}
    echo '<resources><string name="uke_hosted_picker_title">Android apps</string></resources>' >res/values/uke_hosted_picker.xml
    echo '<resources><string name="uke_hosted_picker_title">Android uygulamaları</string></resources>' >res/values-tr/uke_hosted_picker.xml
    git add -N -f res
    sed -i 's/^    jni_libs: \["liblunaris_water_ripple"\],$/    jni_libs: [\n        "liblunaris_water_ripple",\n        "libuke_frames",\n    ],/' Android.bp
    cat >>proguard.flags <<'EOF'
# Preserve the hosted entry points and JNI names when SystemUI is optimized.
-keep class org.senemos.session.** { *; }
EOF
    git diff --no-ext-diff --no-textconv --src-prefix=a/ --dst-prefix=b/ >"$tmp/penguin-systemui.patch"
)
grep -Fqx '+        ":uke_hosted_shell_sources",' frameworks-base.patch
grep -Fqx '+        "libuke_frames",' penguin-systemui.patch
grep -Fqx '+            android:name="org.senemos.session.AppPicker"' penguin-systemui.patch
mkdir -- "$out"
cp frameworks-base.patch penguin-systemui.patch "$out/"
(cd "$out" && sha256sum *.patch >SHA256SUMS)
