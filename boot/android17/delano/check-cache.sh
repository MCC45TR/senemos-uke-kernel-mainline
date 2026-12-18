#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Verify the offline source cache before opening any worktrees.
set -Eeuo pipefail
umask 077
export LC_ALL=C GIT_NO_LAZY_FETCH=1 GIT_NO_REPLACE_OBJECTS=1
unset GIT_DIR GIT_WORK_TREE GIT_INDEX_FILE GIT_COMMON_DIR GIT_OBJECT_DIRECTORY
export GIT_CONFIG_GLOBAL=/dev/null GIT_CONFIG_NOSYSTEM=1
[[ $# == 2 ]] || { echo "Usage: $0 PENGUIN_ROOT DELANO_KERNEL" >&2; exit 2; }
root=$(realpath -e "$1")
kernel=$(realpath -e "$2")
cd "$(dirname "$0")"
(cd kit && sha256sum --strict --quiet -c SHA256SUMS)
sed 's/[[:blank:]]*$//' "$root/.repo/uke-penguin-upstream.xml" | cmp upstream.xml -
cmp kit/pineapple.xml "$root/.repo/local_manifests/pineapple.xml"
sed '/extend-project/d' kit/uke.xml | cmp - "$root/.repo/local_manifests/uke.xml"
[[ $(git -C "$root/.repo/manifests" rev-parse HEAD) == 0f475831881a4ecf0b451ac96fd0477c1d8fd30a ]]
[[ $(git -C "$root/.repo/repo" rev-parse HEAD) == 16f1a021f00cb62b8cc8b46e60b4a62060a37dac ]]
# The external Delano prebuilt replaces the Lineage kernel entry only.
awk -F'"' '/^ *<project / {
    name=path=rev=""
    for (i=1;i<NF;i+=2) {
        if ($i ~ / name=$/) name=$(i+1)
        if ($i ~ / path=$/) path=$(i+1)
        if ($i ~ / revision=$/) rev=$(i+1)
    }
    if (path=="") path=name
    if (path!="device/xiaomi/uke-kernel") print rev "  .repo/projects/" path ".git"
}' upstream.xml kit/uke.xml kit/pineapple.xml | sort -k2 | cmp - projects.lock
count=0
while read -r expected dir; do
    [[ $expected =~ ^[a-f0-9]{40}$ && $dir == .repo/projects/*.git && $dir != *..* ]]
    actual=$(git --git-dir="$root/$dir" rev-parse --verify 'HEAD^{commit}')
    [[ $actual == "$expected" ]] || { echo "Revision mismatch in $dir" >&2; exit 1; }
    ((++count))
done <projects.lock
[[ $count == 1127 ]]
kit=$PWD/kit
(cd "$root" && sha256sum --strict --quiet -c "$kit/../generated.sha256")
[[ $(git -C "$kernel" rev-parse --verify 'HEAD^{commit}') == ffba8f113e3c952bca82072b740d65efd4b87f6d ]]
(cd "$kernel" && sha256sum --strict --quiet -c "$kit/all-kernel.sha256" "$kit/delano.sha256")
echo "PASS $count project revisions, generated inputs and Delano kernel files"
