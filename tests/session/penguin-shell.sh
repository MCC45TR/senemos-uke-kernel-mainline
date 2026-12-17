#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -Eeuo pipefail
umask 077
export LC_ALL=C GIT_NO_LAZY_FETCH=1
unset GIT_DIR GIT_WORK_TREE GIT_INDEX_FILE GIT_COMMON_DIR GIT_OBJECT_DIRECTORY
export GIT_CONFIG_GLOBAL=/dev/null GIT_CONFIG_NOSYSTEM=1
[[ $# == 2 ]] || { echo "Usage: $0 REPO_PROJECTS BPFMT" >&2; exit 2; }
projects=$(realpath -e -- "$1")
fmt=$(realpath -e -- "$2")
src=$(cd -- "$(dirname -- "$0")/../../boot/session" && pwd)
tmp=$(mktemp -d)
trap 'find "$tmp" -depth -delete' EXIT
cd "$tmp"
shell=libs/WindowManager/Shell
ui=packages/apps/PenguinSystemUI
mkdir -p "base/$shell" app
git --git-dir="$projects/frameworks/base.git" show "HEAD:$shell/Android.bp" >"base/$shell/Android.bp"
for file in Android.bp proguard.flags; do
    git --git-dir="$projects/$ui.git" show "HEAD:$file" >"app/$file"
done
for run in one two; do
    bash "$src/penguin-shell.sh" "$projects" "$tmp/$run"
    (cd "$run" && sha256sum -c SHA256SUMS)
done
cmp one/SHA256SUMS two/SHA256SUMS
if bash "$src/penguin-shell.sh" "$projects" "$tmp/one"; then exit 1; fi
apply() {
    git -C base apply "$@" --whitespace=error-all "$tmp/one/frameworks-base.patch" || return 1
    git -C app apply "$@" --whitespace=error-all "$tmp/one/penguin-systemui.patch"
}
apply
if apply --check 2>/dev/null; then exit 1; fi
owner=base/$shell/uke
"$fmt" -l "base/$shell/Android.bp" "$owner/Android.bp" app/Android.bp >format.log
test ! -s format.log
[[ $(find "$owner" -type f | wc -l) == 15 ]]
for file in "$owner"/{android,platform}/* "$owner"/*.hpp; do
    cmp "$file" "$src/${file#"$owner"/}"
done
grep -Fq '"//packages/apps/PenguinSystemUI:__pkg__"' "$owner/Android.bp"
grep -Fqx '        ":uke_hosted_shell_sources",' "base/$shell/Android.bp"
grep -Fqx '        "libuke_frames",' app/Android.bp
grep -Fqx '        "liblunaris_water_ripple",' app/Android.bp
grep -Fqx -- '-keep class org.senemos.session.** { *; }' app/proguard.flags
apply -R
apply --check
echo "PASS reproducible, reversible PenguinSystemUI and WM Shell integration patches"
