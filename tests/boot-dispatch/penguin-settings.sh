#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Replay PenguinOS SettingsLib with real uname values and the local RPM recipe.
set -Eeuo pipefail
export LC_ALL=C
umask 077
image=
if [[ ${1:-} == --image && $# == 6 ]];then
    [[ -f $2 && ! -L $2 && $3 =~ ^[0-9a-f]{64}$ ]]
    image=$(realpath -e "$2")
    pin=$3
    shift 3
fi
[[ $# == 4 || ( -n $image && $# == 3 ) ]] || {
    echo "Usage: $0 [--image ARM64_IMAGE PIN] FRAMEWORKS_BASE_GIT PENGUIN_SPEC RELEASE [UTS_VERSION]" >&2
    exit 2
}
gitdir=$(realpath -e "$1")
spec=$(realpath -e "$2")
release=$3
version=${4:-}
[[ $release =~ ^[a-zA-Z0-9._+-]{1,64}$ ]]
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
cd "$work"
export GIT_NO_LAZY_FETCH=1 GIT_NO_REPLACE_OBJECTS=1
git --git-dir="$gitdir" show HEAD:packages/SettingsLib/src/com/android/settingslib/DeviceInfoUtils.java >source
echo '90870d485f26df97983afeef969339d35ef1edfc44da6ecbea45978d13f8e749  source' |sha256sum --strict --quiet -c -
rpmspec -P --target aarch64 "$spec" >expanded
grep -Fxq 'Source644: uke-shared-penguin-inputs.tar.xz' expanded
grep -Fxq 'export KBUILD_BUILD_TIMESTAMP="$(LC_ALL=C date -u -d "@$SOURCE_DATE_EPOCH" '\''+%a %b %e %H:%M:%S UTC %Y'\'')"' expanded
epoch=$(sed -n 's/^export SOURCE_DATE_EPOCH=\([0-9]*\)$/\1/p' expanded)
[[ $epoch =~ ^[0-9]+$ ]]
stamp=$(date -u -d "@$epoch" '+%a %b %e %H:%M:%S UTC %Y')
[[ $(date -u -d "$stamp" +%s) == "$epoch" ]]
if [[ -n $image ]];then
    [[ -z $version && $(sha256sum <"$image"|cut -c1-64) == "$pin" ]]
    strings -a "$image" |grep -F 'Linux version ' |awk -v release="$release" '
        $1=="Linux" && $2=="version" && $3==release && index($0, ") #") {
            print substr($0,index($0, ") #")+2)
        }' |sort -u >version
    [[ $(wc -l <version) == 1 && $(sha256sum <"$image"|cut -c1-64) == "$pin" ]]
    version=$(<version)
    [[ $version == "#1 "*" $stamp" || $version == "#1 $stamp" ]]
fi
[[ $version == '#'* && ${#version} -le 64 ]]
{
cat <<'JAVA'
import java.util.regex.*;
class About {
    static class Context { String getString(int i) {return "Unavailable";} }
    static class R { static class string { static final int status_unavailable=0; } }
    static class Log { static void e(String tag, String message) {} }
    static final String TAG="About";
    static class StructUtsname {
        String release, version;
        StructUtsname(String r, String v) { release=r; version=v; }
    }
JAVA
sed -n '/^    static String formatKernelVersion(/,/^    }$/p' source
cat <<'JAVA'
    public static void main(String[] a) {
        Context context = new Context();
        String value = formatKernelVersion(context, new StructUtsname(a[0], a[1]));
        System.out.println("Observed: " + value.replace("\n", " / "));
        for (String flags : new String[]{"", "SMP PREEMPT ", "SMP PREEMPT_DYNAMIC "}) {
            String uts = "#1 " + flags + a[2];
            String result = formatKernelVersion(context, new StructUtsname(a[0], uts));
            if (uts.length() > 64 || !result.equals(a[0] + "\n#1 " + a[2]))
                throw new AssertionError(result);
        }
        if (!formatKernelVersion(context, null).equals("Unavailable")) throw new AssertionError();
        System.out.println("PASS SettingsLib " + a[0] + " / #1 " + a[2]);
    }
}
JAVA
} >About.java
javac --release 17 -Xlint:all -Werror About.java
java About "$release" "$version" "$stamp"
