#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Extract the exact mount functions from a disposable patched checkout.
set -Eeuo pipefail
umask 077
export LC_ALL=C GIT_NO_LAZY_FETCH=1 GIT_NO_REPLACE_OBJECTS=1
unset GIT_DIR GIT_WORK_TREE GIT_INDEX_FILE GIT_COMMON_DIR GIT_OBJECT_DIRECTORY
export GIT_CONFIG_GLOBAL=/dev/null GIT_CONFIG_NOSYSTEM=1
[[ $# == 2 ]] || { echo "Usage: $0 PROJECTS NEW_DIRECTORY" >&2; exit 2; }
src=$(cd -- "$(dirname -- "$0")/../../boot/session" && pwd)
projects=$(realpath -e "$1")
mkdir -- "$2"
cd "$2"
bash "$src/penguin-shell.sh" "$projects" "$PWD/patches"
mkdir -p core/init
for f in first_stage_init init mount_namespace mount_handler selinux service; do
    git --git-dir="$projects/system/core.git" show "HEAD:init/$f.cpp" >"core/init/$f.cpp"
done
git -C core apply --whitespace=error-all "$PWD/patches/system-core.patch"
cd core/init
mkdir selinux
git --git-dir="$projects/external/selinux.git" show HEAD:libselinux/include/selinux/selinux.h >selinux/selinux.h
echo '40640162b0849bcd805bf9bc663ab70fa8bddf0452120dfa5033f9eeebbae86c  selinux/selinux.h' | sha256sum -c -
{
    sed -n '/^static void MountExtraFilesystems(bool preserve_bootstrap) {$/,/^}$/p' init.cpp
    sed -n '/^static bool BindMount(/,/^}  \/\/ namespace$/p' mount_namespace.cpp | sed '$d'
    sed -n '/^bool SetupMountNamespaces() {$/,/^}$/p' mount_namespace.cpp
    echo 'static void FirstHook(int argc, char** argv) {'
    echo '    const std::string errors;'
    sed -n '/^    if (argc > 1 .*--uke-hosted/,/Bootstrap::publish()/p' first_stage_init.cpp
    echo '    }'
    echo '}'
    echo 'static void PolicyHook(char** argv) {'
    sed -n '/^    if (.*--uke-hosted/,/Policy::ready()/p' selinux.cpp
    echo '    }'
    echo '}'
    echo 'static bool SecondHook() {'
    sed -n '/^    ::uke::session::hosted::Bootstrap uke_bootstrap;$/,/^    MountExtraFilesystems(uke_bootstrap.hosted());$/p' init.cpp
    sed -n '/^    if (!SetupMountNamespaces()) {$/,/^    if (!uke_bootstrap.attached()) _exit(125);$/p' init.cpp
    echo '    return uke_bootstrap.hosted();'
    echo '}'
} >init-mounts.inc
grep -Fq 'Bootstrap::publish()' init-mounts.inc
grep -Fq 'Policy::ready()' init-mounts.inc
grep -Fq 'BindMount("/bootstrap-apex", "/apex")' init-mounts.inc
grep -Fq 'if (!uke_bootstrap.attached()) _exit(125);' init-mounts.inc
