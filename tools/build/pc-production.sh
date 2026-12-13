#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
umask 077
export LC_ALL=C
[[ $# == 4 && $EUID -ne 0 && $(uname -m) == x86_64 ]]
here=$(dirname "$(realpath -e "$0")")
parent=$(realpath -e "$1")
srpm=$(realpath -e "$2")
sha=$3
mode=$4
case $mode in --production|--verify-production|--check-production) ;; *) exit 2;; esac
state=$parent/.senemos-arm64
[[ -d $state && ! -L $state && -O $state && $(stat -c %a "$state") == 700 ]]
[[ $(<"$state/.owner") == senemos-private-arm64-v1 ]]
exec 9<"$state"
flock -n 9 || { echo 'Build in progress' >&2;exit 1; }
cd "$state"
case $mode in
    --production) needed=44; files=500000; mem=8192 ;;
    --verify-production) needed=29; files=160000; mem=4096 ;;
    --check-production) needed=26; files=120000; mem=2048 ;;
esac
df -Pk . |awk -v min="$needed" 'NR==2{exit ($4<min*1024*1024)}' || { echo "Need $needed GiB free including reserve" >&2;exit 1; }
df -Pi . |awk -v min="$files" 'NR==2&&$2&&$4<min{exit 1}' || { echo "Need $files free inodes" >&2;exit 1; }
awk -v min="$mem" '/^MemAvailable:/{ok=$2>=min*1024}END{exit !ok}' /proc/meminfo || { echo "Need $mem MiB available RAM" >&2;exit 1; }
[[ ! -L production && ( ! -e production || ( -O production && -f production/.owner && $(<production/.owner) == senemos-production-v1 ) ) ]]
if [[ -d production ]]; then
    [[ $(stat -c %a production) == 700 && ! -L production/.owner && -O production/.owner ]]
    mounts=$(findmnt -rno TARGET)
    while IFS= read -r target;do
        printf -v target "%b" "$target"
        if [[ $target == "$PWD/production" || $target == "$PWD/production/"* ]];then
            echo "Mounted output directory" >&2;exit 1
        fi
    done <<<"$mounts"
fi
if [[ $mode == --verify-production && ( ! -s production/kernel.release || ! -s production/SHA256SUMS || ! -s production-keys/fingerprint ) ]];then
    echo "No complete local production result to verify" >&2
    exit 1
fi
bash "$here/pc-prerequisites.sh" "$mode"
bash "$here/pc-cache.sh" before
work=$(mktemp -d "$state/full.XXXXXXXX")
cleanup() {
    local rc=$?
    trap - EXIT
    if [[ -n ${pid:-} ]]; then kill -TERM -- "-$pid" 2>/dev/null || :;wait "$pid" || :;fi
    if [[ $work == "$state"/full.???????? && -O $work && ! -L $work ]]; then
        unshare --map-auto --map-root-user rm -rf --one-file-system -- "$work"
    fi
    bash "$here/pc-cache.sh" after || rc=1
    exit "$rc"
}
trap cleanup EXIT
trap 'exit 130' INT TERM HUP
if [[ $mode == --verify-production ]]; then
    bash "$here/pc-recheck.sh" "$state" "$work" "$srpm" "$sha"
    exit 0
fi
setsid bash "$here/pc-build-source.sh" "$work" "$srpm" "$sha" "$mode" &
pid=$!
while kill -0 "$pid" 2>/dev/null;do
    df -Pk . |awk 'NR==2{exit ($4<24*1024*1024)}' || { echo 'Disk reserve reached' >&2;exit 1; }
    sleep 3
done
wait "$pid"
if [[ $mode == --check-production ]];then pid=;echo "Source, toolchain and ARM64 probes passed";exit 0;fi
pid=
export SENEMOS_SDK_LD_PATH=${LD_LIBRARY_PATH:-}
env -u LD_LIBRARY_PATH bash "$here/pc-package-production.sh" "$state" "$work" "$srpm" "$sha"
[[ -f $work/result/.owner && $(<"$work/result/.owner") == senemos-production-v1 ]]
if [[ -d production ]]; then
    mv -T --exchange --no-copy "$work/result" production
else
    mv -T "$work/result" production
fi
echo "Local production output $state/production (${SECONDS}s)"
