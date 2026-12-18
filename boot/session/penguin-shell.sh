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
organizer=$shell/src/com/android/wm/shell/ShellTaskOrganizer.java
startup=services/java/com/android/server/SystemServer.java
zygote=core/jni/com_android_internal_os_Zygote.cpp
first=init/first_stage_init.cpp
ui=packages/apps/PenguinSystemUI
mkdir -p "frameworks/base/$(dirname "$organizer")" frameworks/base/services/core "$ui"
mkdir -p "frameworks/base/$(dirname "$startup")" frameworks/base/services/core/java/com/android/server
mkdir -p frameworks/base/core/jni system/core/init
mkdir -p external/selinux/libselinux/src
observer=libs/binder/observer/BinderObserverConfig.cpp
mkdir -p "frameworks/native/$(dirname "$observer")"
extract() {
    git --git-dir="$projects/$1.git" show "HEAD:$2" >"$1/$2"
    printf '%s  %s\n' "$3" "$1/$2" | sha256sum --check -
}
extract frameworks/native "$observer" 70cbc8089cf4dbe7f5fc1ce68c80fae52686879496da29659cebdafbe0cc38e1
extract external/selinux libselinux/src/init.c 23041c9d811ec971301214292505d104058253a9c58d2d619aabcb57e56d2c3a
extract external/selinux libselinux/src/checkAccess.c 32c555877b6ff1e801a5f2c826f87028f06d5f16fdd08476ac12ed9319c7758e
extract frameworks/base "$shell/Android.bp" 7d99e5e8e783833de204d392917176eed141322d39a805a5c1a63ca9628bb392
extract frameworks/base "$organizer" 10aed18480393bcbe01be161e447917536360cf53bf57ef9e3d054f7b88b96fb
extract frameworks/base services/core/Android.bp a283b859cb2d1fa9222f4dca3577c331cb48a09edf72b2764e3922128050afc0
extract frameworks/base "$startup" 412c480358054a185e293910184727794bfc8329f845de89087aca70cb5cac98
extract frameworks/base "$zygote" 898a5d23b60a7dbcaea24c2230b9588cc85ec561fe9b760ad9b5b15ebf60f4b8
extract system/core "$first" db85be4b80e5e39a4b9df67ba602c1f93ab7ffbc85f1428433994bf59a7c7813
extract system/core init/init.cpp 83ed96014cf0fa5824cd9464fad106b78b682fb6eb33e6ae0dc83085a9bde093
extract system/core init/selinux.cpp fe0c79ed657ff7cffbde0026cebd0f741b2b5703dbd092d2e19b2df52b5a139e
extract system/core init/service.cpp dbbc3e02f4249538d39fe467d8b4c367cbd078e16df9ef5a4b598f10e7cdda13
extract system/core init/mount_namespace.cpp aca16a8acd8b49776714f6e40ffcd5ef4879a2bfeb68e3e681fea5af3ea35f7f
extract system/core init/mount_handler.cpp a4a23a2395a2d1964f211e4943acb176343d60385aabf5f1637469e7dea5fd17
extract frameworks/base services/core/java/com/android/server/SystemService.java 727df5d1e18c683aeb9fa75f9e8d4e06b1c4ea45d2bce7c0f196905a985e13d2
extract frameworks/base services/core/java/com/android/server/SystemServiceManager.java bf646abde0f9e5aad77c9317c034e25a509ab05c4a6fa0b9974b26690e0a0416
grep -Fqx '    srcs: ["java/**/*.java"],' frameworks/base/services/core/Android.bp
extract "$ui" Android.bp 05be319a5e06b6bbb4f52d52025d52ecf51bc0f04429e72716b57e70e383981c
extract "$ui" AndroidManifest.xml 21dda14cb5099f16b071e0ed54a60fc0b71cb1052fb4afb39e5ffd6f0a2984a5
extract "$ui" proguard.flags 07eda4f6428c79d15acbe3b940ffa9a1a2a5a219d5ae90cbaf0b32d8a7408873

# Use a temporary index per component so each patch applies at the project root.
for tree in frameworks/native external/selinux system/core frameworks/base "$ui"; do
    git -C "$tree" init -q --template=
    git -C "$tree" add -f .
done
(
    cd frameworks/native
    sed -i '/^    std::string bootToken = environment.readFileLine(kBootIdPath);$/c\
    // Hosted init publishes a guest UUID before starting Binder services.\
    constexpr const char* guestId = "/dev/uke-boot-id";\
    std::string bootToken = environment.readFileLine(\
            environment.fileExists(guestId) ? guestId : kBootIdPath);' "$observer"
    grep -Fqx '            environment.fileExists(guestId) ? guestId : kBootIdPath);' "$observer"
    git diff --no-ext-diff --no-textconv --src-prefix=a/ --dst-prefix=b/ >"$tmp/frameworks-native.patch"
)
(
    cd external/selinux/libselinux
    cp "$src/android/hosted-manager.h" src/uke-hosted-manager.h
    git add -N -f src/uke-hosted-manager.h
cat >"$tmp/selinux-hook" <<'EOF'
#if defined(ANDROID) && !defined(ANDROID_UNIT_TESTING)
#include "uke-hosted-manager.h"
/* Hosted services see only the broker's read-only status and classes. */
int uke_hosted_service;
static int uke_status_view(void)
{
	struct statfs fs;
	struct statvfs vfs;
	const unsigned long flags = ST_RDONLY | ST_NODEV | ST_NOSUID | ST_NOEXEC;
	char context[128] = {0};
	if (statfs(SELINUXMNT, &fs) || fs.f_type != TMPFS_MAGIC)
		return 0;
	int fd = open("/proc/self/attr/current", O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
	if (fd < 0 || read(fd, context, sizeof(context)-1) <= 0)
		_exit(125);
	close(fd);
	if (!strcmp(context, "system_u:system_r:uke_android_init_t:s0"))
		return 0;
	if (strcmp(context, "system_u:system_r:uke_android_servicemanager_t:s0") &&
	    strcmp(context, "system_u:system_r:uke_android_apexd_t:s0"))
		_exit(125);
	if (statvfs(SELINUXMNT, &vfs) || (vfs.f_flag & flags) != flags ||
	    statfs(SELINUXMNT "/status", &fs) || fs.f_type != SELINUX_MAGIC ||
	    statvfs(SELINUXMNT "/status", &vfs) || (vfs.f_flag & flags) != flags)
		_exit(125);
	set_selinuxmnt(SELINUXMNT);
	if (security_getenforce() != 1)
		_exit(125);
	if (!strcmp(context, uke_manager_sid) && !uke_accept_registry())
		_exit(125);
	uke_hosted_service = 1;
	return 1;
}
#endif
EOF
sed -i '/^#include <stdint.h>$/a\#include <linux/magic.h>
/^int has_selinux_config = 0;$/r '"$tmp/selinux-hook"'
/^\s*init_selinuxmnt();$/i\#ifdef ANDROID\n\tif (uke_status_view()) return;\n#endif
' src/init.c
cat >"$tmp/check-registry" <<'EOF'

#if defined(ANDROID) && !defined(ANDROID_UNIT_TESTING)
	extern int uke_hosted_service;
	extern int uke_registry_access(const char *, const char *, const char *);
	if (uke_hosted_service) {
		security_class_t id = class ? string_to_security_class(class) : 0;
		if (selinux_enabled != 1 || security_getenforce() != 1 ||
		    !id || !perm || !string_to_av_perm(id, perm)) {
			errno = EACCES;
			return -1;
		}
		if (!strcmp(class, "service_manager"))
			return uke_registry_access(scon, tcon, perm);
	}
#endif
EOF
sed -i '/^#include <errno.h>$/a\#include <string.h>
/^\s*__selinux_once(once, avc_init_once);$/r '"$tmp/check-registry"'
' src/checkAccess.c
    git -C .. diff --no-ext-diff --no-textconv --src-prefix=a/ --dst-prefix=b/ >"$tmp/external-selinux.patch"
)
(
    cd system/core
    cp "$src/android/hosted-dev.hpp" init/uke-hosted-dev.hpp
    cp "$src/android/hosted-apex.hpp" init/uke-hosted-apex.hpp
    cp "$src/android/hosted-first.hpp" init/uke-hosted-first.hpp
    cp "$src/android/hosted-policy.hpp" init/uke-hosted-policy.hpp
    cp "$src/android/uke-policy-channel.hpp" init/
    cp "$src/../../LICENSE" init/uke-hosted-dev.LICENSE
    git add -N -f init/uke-hosted-dev.{hpp,LICENSE} init/uke-hosted-{apex,first,policy}.hpp init/uke-policy-channel.hpp
    # A PID-only procfs still exposes the caller's own mount table.
    sed -i 's|/proc/mounts|/proc/self/mounts|g' init/mount_handler.cpp
    # The broker has mounted the verified root and a private /dev. Do
    # not replace those mounts or enter hardware discovery in this mode.
    cat >"$tmp/first.inc" <<'EOF'
    if (argc > 1 && std::string(argv[1]) == "--uke-hosted") {
        if (argc != 2 || !errors.empty() || !::uke::session::hosted::FirstStage::prepare() ||
            !::uke::session::hosted::attachBootFiles() ||
            !::uke::session::hosted::Bootstrap::publish()) _exit(125);
        if (setenv(kEnvFirstStageStartedAt,
                   std::to_string(start_time.time_since_epoch().count()).c_str(), 1)) _exit(125);
        const char* binary = "/system/bin/init";
        execl(binary, binary, "selinux_setup", "--uke-hosted", nullptr);
        _exit(126);
    }
EOF
    sed -i '/^#include "first_stage_init.h"$/a\#include "uke-hosted-dev.hpp"\n#include "uke-hosted-apex.hpp"\n#include "uke-hosted-first.hpp"
        /CHECKCALL(setenv("PATH", _PATH_DEFPATH, 1));$/r '"$tmp/first.inc"'
    ' "$first"
    cat >"$tmp/policy.inc" <<'EOF'
    if ((argv[2] && !strcmp(argv[2], "--uke-hosted")) || getenv("UKE_BOOTSTRAP_APEX") ||
        !access("/dev/uke-host", F_OK)) {
        if (!argv[2] || strcmp(argv[2], "--uke-hosted") || argv[3] ||
            !::uke::session::hosted::Bootstrap().matchesPublished() ||
            !::uke::session::hosted::FirstStage::isolated() ||
            !::uke::session::hosted::FirstStage::binder() ||
            !::uke::session::hosted::Policy::ready()) _exit(125);
        const char* binary = "/system/bin/init";
        execl(binary, binary, "second_stage", "--uke-hosted", nullptr);
        _exit(126);
    }
EOF
    sed -i '/^#include "selinux.h"$/a\#include "uke-hosted-apex.hpp"\n#include "uke-hosted-first.hpp"\n#include "uke-hosted-policy.hpp"
        /^int SetupSelinux(char\*\* argv) {$/r '"$tmp/policy.inc"'
    ' init/selinux.cpp
    # Preserve the verified factory tree. Android still creates and
    # separates its own default mount namespace and linker configuration.
    cat >"$tmp/resume.inc" <<'EOF'
    if ((argc > 2 && !strcmp(argv[2], "--uke-hosted")) || getenv("UKE_BOOTSTRAP_APEX") ||
        !access("/dev/uke-host", F_OK)) {
        if (argc != 3 || strcmp(argv[2], "--uke-hosted") ||
            !::uke::session::hosted::Bootstrap().matchesPublished() ||
            !::uke::session::hosted::FirstStage::isolated() ||
            !::uke::session::hosted::FirstStage::binder() ||
            !::uke::session::hosted::Policy::resume()) _exit(125);
    }
EOF
    sed -i '/^#include "init.h"$/a\#include "uke-hosted-apex.hpp"\n#include "uke-hosted-first.hpp"\n#include "uke-hosted-policy.hpp"
        /^int SecondStageMain(int argc, char\*\* argv) {$/r '"$tmp/resume.inc"'
        /^static void MountExtraFilesystems() {$/,/^}$/ {
            s/MountExtraFilesystems()/MountExtraFilesystems(bool preserve_bootstrap)/
            s/if (NeedsTwoMountNamespaces())/if (!preserve_bootstrap \&\& NeedsTwoMountNamespaces())/
        }
        /^    MountExtraFilesystems();$/c\    ::uke::session::hosted::Bootstrap uke_bootstrap;\n    if (!uke_bootstrap.select(NeedsTwoMountNamespaces())) _exit(125);\n    MountExtraFilesystems(uke_bootstrap.hosted());
        /^    if (!SetupMountNamespaces()) {$/,/^    }$/ {
            /^    }$/a\    if (!uke_bootstrap.attached()) _exit(125);
        }
    ' init/init.cpp
    cat >"$tmp/service.inc" <<'EOF'
    if (::uke::session::hosted::Policy::hosted()) {
        const char* context = ::uke::session::hosted::Policy::serviceContext(service_path.c_str());
        if (!context) return Error() << "Hosted service transition unavailable for " << service_path;
        return std::string(context);
    }
EOF
    sed -i '/^#include "service.h"$/a\#include "uke-hosted-policy.hpp"
        /^    return execv(c_strings\[0\], c_strings.data()) == 0;$/i\    if (!::uke::session::hosted::Policy::prepareExec(c_strings[0])) return false;
        /^        scon = seclabel_;$/i\        if (::uke::session::hosted::Policy::hosted())\n            return Error() << "Explicit SELinux context refused in hosted service";
        /^static Result<std::string> ComputeContextFromExecutable(const std::string\& service_path) {$/r '"$tmp/service.inc"'
    ' init/service.cpp
    git diff --no-ext-diff --no-textconv --src-prefix=a/ --dst-prefix=b/ >"$tmp/system-core.patch"
)
(
    cd frameworks/base
    cp "$src/android/zygote-server.hpp" core/jni/uke-zygote-server.hpp
    git add -N -f core/jni/uke-zygote-server.hpp
    sed -i '/^#include "com_android_internal_os_Zygote.h"$/a\#include "uke-zygote-server.hpp"
        /^      gSystemServerPid = pid;$/,/^  }$/ {
            /^  }$/i\      (void)::uke::session::reportSystemServer(pid);
        }
    ' "$zygote"
    sed -i '/^    name: "WindowManager-Shell",$/,/^}/ {
        /^    srcs: \[$/a\        ":uke_hosted_shell_sources",
    }' "$shell/Android.bp"
    mkdir -p "$owner"/{android,platform}
    cp "$src"/{Android.bp,contacts.hpp,control.hpp,frames.hpp,../../LICENSE} "$owner/"
    cp "$src/android/frame-jni.cpp" "$owner/android/"
    sed -n '/name: "uke_hosted_shell_sources",/,/^}/s/^[[:space:]]*"\([^"]*\.java\)",$/\1/p' \
        "$src/Android.bp" >"$tmp/list"
    [[ $(wc -l <"$tmp/list") == 12 ]]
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
    sed -i '/^            return taskInfos;$/i\            org.senemos.session.WindowService.registered(this);
        /^        super.unregisterOrganizer();$/i\        org.senemos.session.WindowService.unregistered(this);
    ' "$organizer"
    # services.core-sources already includes java/**/*.java. Leave
    # services/core/Android.bp untouched for the optional document patch.
    server=services/core/java
    mkdir -p "$server"/{com/android/server/uke,org/senemos/session}
    cp "$src"/server/HostedWindow{Decisions,Grant,Manager,Request,Socket}.java "$server/com/android/server/uke/"
    # Instantiate directly so no additional reflection keep rule is needed.
    sed -i '/^        t.traceBegin("SleepModeService");$/i\        t.traceBegin("StartHostedWindowManager");\n        mSystemServiceManager.startService(new com.android.server.uke.HostedWindowManager(context, user -> context.createContextAsUser(user, 0)));\n        t.traceEnd();\n' "$startup"
    cp "$src"/platform/{WindowLock,WindowWire}.java "$server/org/senemos/session/"
    cp "$src/../../LICENSE" "$server/com/android/server/uke/LICENSE"
    git add -N -f "$owner" "$server"
    git diff --no-ext-diff --no-textconv --src-prefix=a/ --dst-prefix=b/ >"$tmp/frameworks-base.patch"
)
(
    cd "$ui"
    sed -i '/^    <\/application>$/i\        <service\n            android:name="org.senemos.session.WindowService"\n            android:exported="false"\n            android:directBootAware="false" />' AndroidManifest.xml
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
grep -Fqx '+#include "uke-hosted-dev.hpp"' system-core.patch
grep -Fqx '+            !::uke::session::hosted::attachBootFiles() ||' system-core.patch
grep -Fqx '+            !::uke::session::hosted::Bootstrap::publish()) _exit(125);' system-core.patch
grep -Fqx '+            !::uke::session::hosted::Policy::ready()) _exit(125);' system-core.patch
grep -Fqx '+            !::uke::session::hosted::Policy::resume()) _exit(125);' system-core.patch
grep -Fqx '+        const char* context = ::uke::session::hosted::Policy::serviceContext(service_path.c_str());' system-core.patch
grep -Fqx '+            return Error() << "Explicit SELinux context refused in hosted service";' system-core.patch
grep -Fqx '+    if (!preserve_bootstrap && NeedsTwoMountNamespaces()) {' system-core.patch
grep -Fqx '+    if (!uke_bootstrap.select(NeedsTwoMountNamespaces())) _exit(125);' system-core.patch
grep -Fqx '+    if (!uke_bootstrap.attached()) _exit(125);' system-core.patch
grep -Fqx '+        ":uke_hosted_shell_sources",' frameworks-base.patch
grep -Fqx '+      (void)::uke::session::reportSystemServer(pid);' frameworks-base.patch
grep -Fqx '+#include "uke-zygote-server.hpp"' frameworks-base.patch
grep -Fqx '+            org.senemos.session.WindowService.registered(this);' frameworks-base.patch
grep -Fqx '+        org.senemos.session.WindowService.unregistered(this);' frameworks-base.patch
grep -Fqx '+        mSystemServiceManager.startService(new com.android.server.uke.HostedWindowManager(context, user -> context.createContextAsUser(user, 0)));' frameworks-base.patch
grep -Fqx '+        "libuke_frames",' penguin-systemui.patch
grep -Fqx '+            android:name="org.senemos.session.AppPicker"' penguin-systemui.patch
mkdir -- "$out"
cp frameworks-native.patch external-selinux.patch system-core.patch frameworks-base.patch penguin-systemui.patch "$out/"
(cd "$out" && sha256sum *.patch >SHA256SUMS)
