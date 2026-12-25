#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
umask 077
export LC_ALL=C
[[ $EUID -ne 0 && $(uname -m) == x86_64 ]]
[[ ( $# == 4 && $4 != --test-candidate ) || ( $# == 7 && $4 == --test-candidate ) ]]
here=$(dirname "$(realpath -e "$0")")
parent=$(realpath -e "$1")
srpm=$(realpath -e "$2")
sha=$3
mode=$4
if [[ $mode == --test-candidate ]];then
    tree=$(realpath -e -- "$5")
    rpmdb=$(realpath -e -- "$6")
    core=$7
    [[ -d $tree && -f $rpmdb && $sha =~ ^[0-9a-f]{64}$ && $core =~ ^[0-9a-f]{64}$ ]]
    mode=--verify-production
fi
case $mode in --production|--prepare-source|--verify-production|--check-production) ;; *) exit 2;; esac
state=$parent/.senemos-arm64
[[ -d $state && ! -L $state && -O $state && $(stat -c %a "$state") == 700 ]]
[[ $(<"$state/.owner") == senemos-private-arm64-v1 ]]
exec 9<"$state"
flock -n 9 || { echo 'Build in progress' >&2;exit 1; }
cd "$state"
# A copied tools/build directory alone cannot validate the RPMs.
if [[ $mode == --production || $mode == --verify-production ]]; then
    package_inputs=(packaging/rpm/kernel/deploy-control/{check-tree.sh,check-boot.sh,verify-installed}
                    tools/build/inspect-embedded-initramfs.sh)
    if [[ $mode == --production ]]; then
        package_inputs+=(packaging/rpm/kernel/pc-deploy-control.spec)
    fi
    for input in "${package_inputs[@]}"; do
        path=$here/../../$input
        [[ -f $path && -s $path && -r $path ]] || {
            echo "Missing package input: $input" >&2
            exit 1
        }
    done
fi
case $mode in
    --production) needed=44; files=500000; mem=8192 ;;
    --prepare-source) needed=31; files=180000; mem=3072 ;;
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
if [[ $4 == --test-candidate ]];then
    recorded=$(awk '$2 ~ /^rpms\/senemos-uke-linux-kernel-mainline-(unstable|dev)-core-7[.]3[.][89]-[0-9]+[.]fc46[.]aarch64[.]rpm$/ {print $1}' production/SHA256SUMS)
    [[ $recorded == "$core" ]] || { echo 'Core digest mismatch' >&2;exit 1; }
    printf '%s  %s\n' "$sha" "${srpm##*/}" |cmp -s - production/source.sha256 || {
        echo 'Source receipt mismatch' >&2;exit 1
    }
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
# The requested digest is independent of the previous output and of the
# default SRPM. A stopped process cannot leave a live status record.
printf '%s %s\n' "$4" "$sha" >"$work/.operation"
exec 7<"$work/.operation"
flock -n 7
if [[ $mode == --verify-production ]]; then
    bash "$here/pc-recheck.sh" "$state" "$work" "$srpm" "$sha"
    if [[ $4 == --test-candidate ]];then
        release=$(<"$work/review/kernel.release")
        TMPDIR="$work" bash "$here/test-pc-oss-groups.sh" "$work/review/root/usr/lib/modules/$release"
        TMPDIR="$work" env -u LD_LIBRARY_PATH bash "$here/test-pc-audio-routes.sh" "$work/review/root" "$release"
        env -u LD_LIBRARY_PATH bash "$here/pc-transaction.sh" "$state" "$rpmdb" --locked
        bash "$here/pc-oss-arm64.sh" "$tree" "$srpm" "$sha" --extended
        bash "$here/pc-storage-arm64.sh" "$state" "$core" --test-drivers-arm64
        bash "$here/pc-storage-arm64.sh" "$state" "$core" --test-sleep-arm64
        archive=$work/review/uke-kernel-devel.tar.xz
        if ! tar -tJf "$archive" |grep -Fx 'uke-kernel-devel/headers.sha256' >/dev/null;then
            echo 'Candidate requires the active kernel-devel header manifest' >&2
            exit 1
        fi
        TMPDIR="$work" bash "$here/../../tests/oss/test-devel-headers.sh" \
            "$archive" "$work/review/root/usr/src/kernels/$release"
        echo "Local candidate checks passed for $release, source $sha, core $core"
    fi
    exit 0
fi
# The worker can spend hours inside chroot. A concurrent in-place edit
# must never become a second command when Bash returns from that call.
snapshot=$work/worker-tools
mkdir -m700 "$snapshot"
for input in "$here"/pc-*.{sh,rs} "$here/test-pc-kbuild-rust.sh"; do
    [[ -f $input && ! -L $input ]]
    install -m500 "$input" "$snapshot/"
done
for copy in "$snapshot"/*; do
    cmp "$copy" "$here/${copy##*/}"
done
setsid bash "$snapshot/pc-build-source.sh" "$work" "$srpm" "$sha" "$mode" &
pid=$!
while kill -0 "$pid" 2>/dev/null;do
    df -Pk . |awk 'NR==2{exit ($4<24*1024*1024)}' || { echo 'Disk reserve reached' >&2;exit 1; }
    sleep 3
done
wait "$pid"
if [[ $mode == --prepare-source ]];then pid=; echo "Source preparation complete"; exit 0;fi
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
