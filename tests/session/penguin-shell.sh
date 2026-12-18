#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -Eeuo pipefail
umask 077
export LC_ALL=C GIT_NO_LAZY_FETCH=1
unset GIT_DIR GIT_WORK_TREE GIT_INDEX_FILE GIT_COMMON_DIR GIT_OBJECT_DIRECTORY
export GIT_CONFIG_GLOBAL=/dev/null GIT_CONFIG_NOSYSTEM=1
[[ $# == 2 || $# == 3 ]] || { echo "Usage: $0 REPO_PROJECTS BPFMT [ANDROID_17_JAR]" >&2; exit 2; }
if [[ $# == 3 ]]; then sdk=$(realpath -e -- "$3"); fi
projects=$(realpath -e -- "$1")
fmt=$(realpath -e -- "$2")
src=$(cd -- "$(dirname -- "$0")/../../boot/session" && pwd)
tmp=$(mktemp -d)
trap 'find "$tmp" -depth -delete' EXIT
cd "$tmp"
shell=libs/WindowManager/Shell
ui=packages/apps/PenguinSystemUI
organizer=$shell/src/com/android/wm/shell/ShellTaskOrganizer.java
startup=services/java/com/android/server/SystemServer.java
zygote=core/jni/com_android_internal_os_Zygote.cpp
first=init/first_stage_init.cpp
mkdir -p core/init
observer=libs/binder/observer/BinderObserverConfig.cpp
mkdir -p "binder-tree/$(dirname "$observer")"
git --git-dir="$projects/frameworks/native.git" show "HEAD:$observer" >"binder-tree/$observer"
mkdir -p selinux/libselinux/src
for file in init checkAccess; do
    git --git-dir="$projects/external/selinux.git" show "HEAD:libselinux/src/$file.c" >"selinux/libselinux/src/$file.c"
done
git --git-dir="$projects/system/core.git" show "HEAD:$first" >"core/$first"
git --git-dir="$projects/system/core.git" show HEAD:init/mount_handler.cpp >core/init/mount_handler.cpp
git --git-dir="$projects/system/core.git" show HEAD:init/init.cpp >core/init/init.cpp
git --git-dir="$projects/system/core.git" show HEAD:init/selinux.cpp >core/init/selinux.cpp
git --git-dir="$projects/system/core.git" show HEAD:init/service.cpp >core/init/service.cpp
mkdir -p base/core/jni
git --git-dir="$projects/frameworks/base.git" show "HEAD:$zygote" >"base/$zygote"
mkdir -p "base/$(dirname "$startup")"
git --git-dir="$projects/frameworks/base.git" show "HEAD:$startup" >"base/$startup"
mkdir -p "base/$(dirname "$organizer")" app
git --git-dir="$projects/frameworks/base.git" show "HEAD:$organizer" >"base/$organizer"
git --git-dir="$projects/frameworks/base.git" show "HEAD:$shell/Android.bp" >"base/$shell/Android.bp"
for file in Android.bp AndroidManifest.xml proguard.flags; do
    git --git-dir="$projects/$ui.git" show "HEAD:$file" >"app/$file"
done
for run in one two; do
    bash "$src/penguin-shell.sh" "$projects" "$tmp/$run"
    (cd "$run" && sha256sum -c SHA256SUMS)
done
cmp one/SHA256SUMS two/SHA256SUMS
if bash "$src/penguin-shell.sh" "$projects" "$tmp/one"; then exit 1; fi
apply() {
    git -C binder-tree apply "$@" --whitespace=error-all "$tmp/one/frameworks-native.patch" || return 1
    git -C selinux apply "$@" --whitespace=error-all "$tmp/one/external-selinux.patch" || return 1
    git -C core apply "$@" --whitespace=error-all "$tmp/one/system-core.patch" || return 1
    git -C base apply "$@" --whitespace=error-all "$tmp/one/frameworks-base.patch" || return 1
    git -C app apply "$@" --whitespace=error-all "$tmp/one/penguin-systemui.patch"
}
apply
grep -Fq 'constexpr const char* guestId = "/dev/uke-boot-id";' "binder-tree/$observer"
grep -Fq 'if (uke_status_view()) return;' selinux/libselinux/src/init.c
grep -Fq 'return uke_registry_access(scon, tcon, perm);' selinux/libselinux/src/checkAccess.c
cmp "$src/android/hosted-manager.h" selinux/libselinux/src/uke-hosted-manager.h
grep -Fqx '    if (!::uke::session::hosted::Policy::prepareExec(c_strings[0])) return false;' core/init/service.cpp
cmp core/init/uke-hosted-dev.hpp "$src/android/hosted-dev.hpp"
cmp core/init/uke-hosted-apex.hpp "$src/android/hosted-apex.hpp"
cmp core/init/uke-hosted-first.hpp "$src/android/hosted-first.hpp"
cmp core/init/uke-hosted-policy.hpp "$src/android/hosted-policy.hpp"
cmp core/init/uke-policy-channel.hpp "$src/android/uke-policy-channel.hpp"
cmp core/init/uke-hosted-dev.LICENSE "$src/../../LICENSE"
grep -Fq 'fp_(fopen("/proc/self/mounts", "re"), fclose)' core/init/mount_handler.cpp
if grep -Fq '/proc/mounts' core/init/mount_handler.cpp; then exit 1; fi
[[ $(grep -Fc '::uke::session::hosted::attachBootFiles()' "core/$first") == 1 ]]
sed -n '/CHECKCALL(setenv("PATH",/,/CHECKCALL(mount("tmpfs", "\/dev",/p' "core/$first" >stage
grep -Fqx '    if (argc > 1 && std::string(argv[1]) == "--uke-hosted") {' stage
grep -Fqx '        if (argc != 2 || !errors.empty() || !::uke::session::hosted::FirstStage::prepare() ||' stage
grep -Fqx '            !::uke::session::hosted::attachBootFiles() ||' stage
grep -Fqx '            !::uke::session::hosted::Bootstrap::publish()) _exit(125);' stage
grep -Fqx '        execl(binary, binary, "selinux_setup", "--uke-hosted", nullptr);' stage
grep -Fqx '        _exit(126);' stage
sed -n '/^int SetupSelinux(char\*\* argv) {$/,/SetStdioToDevNull(argv);/p' core/init/selinux.cpp >policy
grep -Fqx '            !::uke::session::hosted::Policy::ready()) _exit(125);' policy
grep -Fqx '        execl(binary, binary, "second_stage", "--uke-hosted", nullptr);' policy
sed -n '/^int SecondStageMain(/,/SetStdioToDevNull(argv);/p' core/init/init.cpp >resume
grep -Fqx '            !::uke::session::hosted::Policy::resume()) _exit(125);' resume
sed -n '/^static Result<std::string> ComputeContextFromExecutable/,/^}/p' core/init/service.cpp >service
grep -Fq 'Policy::serviceContext(service_path.c_str())' service
grep -Fq 'security_compute_create(' service
grep -Fqx '            return Error() << "Explicit SELinux context refused in hosted service";' core/init/service.cpp
grep -Fqx '        _exit(126);' policy
for part in "$first" init/selinux.cpp; do
    # Removing the hosted dispatch and includes must recover the native source exactly.
    sed '/^#include "uke-hosted-/d; /^    if (.*--uke-hosted/,/^    }$/d' "core/$part" >native
    git --git-dir="$projects/system/core.git" show "HEAD:$part" | cmp - native
done
grep -Fqx '    if (!preserve_bootstrap && NeedsTwoMountNamespaces()) {' core/init/init.cpp
grep -Fqx '    if (!uke_bootstrap.select(NeedsTwoMountNamespaces())) _exit(125);' core/init/init.cpp
grep -Fqx '    MountExtraFilesystems(uke_bootstrap.hosted());' core/init/init.cpp
grep -Fqx '    if (!uke_bootstrap.attached()) _exit(125);' core/init/init.cpp
cmp base/core/jni/uke-zygote-server.hpp "$src/android/zygote-server.hpp"
[[ $(grep -Fc '::uke::session::reportSystemServer(pid);' "base/$zygote") == 1 ]]
sed -n '/^      gSystemServerPid = pid;$/,/^  }$/p' "base/$zygote" >parent
grep -Fqx '      if (waitpid(pid, &status, WNOHANG) == pid) {' parent
tail -2 parent | grep -Fqx '      (void)::uke::session::reportSystemServer(pid);'
if apply --check 2>/dev/null; then exit 1; fi
owner=base/$shell/uke
"$fmt" -l "base/$shell/Android.bp" "$owner/Android.bp" app/Android.bp >format.log
test ! -s format.log
[[ $(find "$owner" -type f | wc -l) == 18 ]]
cmp base/services/core/java/com/android/server/uke/HostedWindowGrant.java "$src/server/HostedWindowGrant.java"
cmp base/services/core/java/com/android/server/uke/HostedWindowDecisions.java "$src/server/HostedWindowDecisions.java"
cmp base/services/core/java/com/android/server/uke/HostedWindowManager.java "$src/server/HostedWindowManager.java"
cmp base/services/core/java/com/android/server/uke/HostedWindowSocket.java "$src/server/HostedWindowSocket.java"
cmp base/services/core/java/com/android/server/uke/HostedWindowRequest.java "$src/server/HostedWindowRequest.java"
cmp base/services/core/java/org/senemos/session/WindowLock.java "$src/platform/WindowLock.java"
[[ $(grep -Fc 'startService(new com.android.server.uke.HostedWindowManager(context, user -> context.createContextAsUser(user, 0)));' "base/$startup") == 1 ]]
cmp base/services/core/java/org/senemos/session/WindowWire.java "$src/platform/WindowWire.java"
grep -Fqx '            org.senemos.session.WindowService.registered(this);' "base/$organizer"
grep -Fqx '        org.senemos.session.WindowService.unregistered(this);' "base/$organizer"
for file in "$owner"/{android,platform}/* "$owner"/*.hpp; do
    cmp "$file" "$src/${file#"$owner"/}"
done
grep -Fq '"//packages/apps/PenguinSystemUI:__pkg__"' "$owner/Android.bp"
grep -Fqx '        ":uke_hosted_shell_sources",' "base/$shell/Android.bp"
grep -Fqx '        "libuke_frames",' app/Android.bp
grep -Fqx '        "liblunaris_water_ripple",' app/Android.bp
grep -Fqx '            android:name="org.senemos.session.WindowService"' app/AndroidManifest.xml
sed -n '/android:name="org.senemos.session.AppPicker"/,/\/>/p' app/AndroidManifest.xml >picker
grep -Fqx '            android:exported="false"' picker
grep -Fqx '            android:excludeFromRecents="true"' picker
grep -Fqx '            android:taskAffinity=""' picker
if grep -Fq 'intent-filter' picker;then exit 1;fi
grep -Fqx -- '-keep class org.senemos.session.** { *; }' app/proguard.flags
if [[ $# == 3 ]]; then
    # Only the existing widget picker needs an unrelated app resource.
    cp -r app/res res
    echo '<resources><string name="lunaris_bar_title">Bar</string></resources>' >res/values/bar.xml
    aapt2 compile --dir res -o res.zip
    audit="$src/../../tests/session/penguin-apk.sh"
    check_manifest() {
        aapt2 link --manifest AndroidManifest.xml -I "$sdk" -o "$1.apk" res.zip
        if bash "$audit" --picker-manifest "$1.apk"; then
            [[ $1 == valid ]] || { echo "accepted invalid component: $1" >&2; exit 1; }
        else
            [[ $1 != valid ]] || exit 1
        fi
    }
    cp app/AndroidManifest.xml .
    check_manifest valid
    aapt2 dump resources valid.apk >labels
    grep -Fq 'Android uygulamaları' labels
    grep -Fq 'Android apps' labels
    for variant in exported recent reparent filter missing process alias duplicate; do
        case $variant in
            exported) edit='s/exported="false"/exported="true"/' ;;
            recent) edit='s/excludeFromRecents="true"/excludeFromRecents="false"/' ;;
            reparent) edit='s/allowTaskReparenting="false"/allowTaskReparenting="true"/' ;;
            filter) edit='s|/>|><intent-filter><action android:name="test"/></intent-filter></activity>|' ;;
            missing) edit='s/session.AppPicker/session.OtherActivity/' ;;
            process) edit='s|/>|android:process=":other" />|' ;;
            alias) edit='s|/>|/><activity-alias android:name=".Other" android:targetActivity="org.senemos.session.AppPicker" android:exported="true"/>|' ;;
            duplicate)
                { echo '        <activity'; cat picker; } >extra
                sed '/session.AppPicker/,/\/>/ { /\/>/r extra
                }' app/AndroidManifest.xml >AndroidManifest.xml
                check_manifest "$variant"
                continue ;;
        esac
        sed "/session.AppPicker/,/\\/>/ $edit" app/AndroidManifest.xml >AndroidManifest.xml
        check_manifest "$variant"
    done
    echo 'PASS compiled picker manifest and eight refused variants'
    for variant in exported direct filter missing process; do
        case $variant in
            exported) edit='s/exported="false"/exported="true"/' ;;
            direct) edit='s/directBootAware="false"/directBootAware="true"/' ;;
            filter) edit='s|/>|><intent-filter><action android:name="test"/></intent-filter></service>|' ;;
            missing) edit='s/session.WindowService/session.OtherService/' ;;
            process) edit='s|/>|android:process=":other" />|' ;;
        esac
        sed "/session.WindowService/,/\\/>/ $edit" app/AndroidManifest.xml >AndroidManifest.xml
        check_manifest "service-$variant"
    done
    echo 'PASS compiled window service manifest and five refused variants'
fi
apply -R
[[ ! -e selinux/libselinux/src/uke-hosted-manager.h ]]
git --git-dir="$projects/frameworks/native.git" show "HEAD:$observer" | cmp - "binder-tree/$observer"
for file in init checkAccess; do
    git --git-dir="$projects/external/selinux.git" show "HEAD:libselinux/src/$file.c" | cmp - "selinux/libselinux/src/$file.c"
done
[[ ! -e core/init/uke-hosted-dev.hpp && ! -e core/init/uke-hosted-dev.LICENSE &&
   ! -e core/init/uke-hosted-apex.hpp && ! -e core/init/uke-hosted-first.hpp &&
   ! -e core/init/uke-hosted-policy.hpp && ! -e core/init/uke-policy-channel.hpp ]]
git --git-dir="$projects/system/core.git" show "HEAD:$first" | cmp - "core/$first"
git --git-dir="$projects/system/core.git" show HEAD:init/mount_handler.cpp | cmp - core/init/mount_handler.cpp
git --git-dir="$projects/system/core.git" show HEAD:init/init.cpp | cmp - core/init/init.cpp
git --git-dir="$projects/system/core.git" show HEAD:init/selinux.cpp | cmp - core/init/selinux.cpp
git --git-dir="$projects/system/core.git" show HEAD:init/service.cpp | cmp - core/init/service.cpp
echo 'PASS isolated first stage and SELinux dispatch before hardware setup, native source unchanged'
apply --check
echo "PASS reproducible, reversible PenguinSystemUI and WM Shell integration patches"
