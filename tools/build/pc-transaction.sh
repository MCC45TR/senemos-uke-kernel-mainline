#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Offline dependency and transaction replay against two disposable package databases.
set -Eeuo pipefail
export LC_ALL=C COLUMNS=200
umask 077
[[ ( $# == 2 || ( $# == 3 && $3 == --locked ) ) && $EUID != 0 && $(uname -m) == x86_64 ]]
state=$(realpath -e "$1")
snapshot=$(realpath -e "$2")
[[ $state == */.senemos-arm64 && -O $state && $(stat -c %a "$state") == 700 ]]
if [[ ${3:-} == --locked ]];then
    # Inherit the open directory from the batch verifier. Require the
    # same inode and reacquire on the same open file description below.
    [[ /proc/$$/fd/9 -ef $state ]]
else
    exec 9<"$state"
fi
flock -n 9 || { echo 'Build in progress' >&2;exit 1; }
cd "$state"
[[ -d production && ! -L production && -O production && $(<production/.owner) == senemos-production-v1 ]]
[[ -d production-keys && ! -L production-keys && -O production-keys ]]
key=$(<production-keys/fingerprint)
[[ $key =~ ^[A-F0-9]{40}$ && $key == "$(<production/fingerprint)" ]]
release=$(<production/kernel.release)
[[ $release =~ ^7[.]3[.][89]-[1-9][0-9]*-unstable$ ]]
version=${release%-unstable}.fc46
family=senemos-uke-linux-kernel-mainline-unstable
if [[ -f $state/production/rpms/senemos-uke-linux-kernel-mainline-dev-core-$version.aarch64.rpm ]]; then
    family=senemos-uke-linux-kernel-mainline-dev
fi
sdk=$SENEMOS_ARM64_ROOT/usr/lib/sysimage/rpm/rpmdb.sqlite
for db in "$snapshot" "$sdk";do
    [[ -f $db && ! -L $db && -s $db && ! -s $db-wal && ! -s $db-journal &&
       $(head -c 15 "$db") == "SQLite format 3" ]] || {
        echo 'A consistent, offline RPM database snapshot is required' >&2;exit 1
    }
done
# Keep extra space for SQLite journals and package metadata.
size=$(stat -c %s "$snapshot" "$sdk" |awk '{n+=$1} END{print n}')
df -Pk . |awk -v n="$size" 'NR==2{exit ($4<25*1024*1024+3*n/1024)}'
df -Pi . |awk 'NR==2 && $2 && $4<10000 {exit 1}'
work=$(mktemp -d "$state/transaction.XXXXXXXX")
trap 'find "$work" -xdev -depth -delete' EXIT
sha256sum "$snapshot" "$sdk" >"$work/inputs"
cd production
sha256sum rpms/*.rpm kernel.release inventory source.sha256 fingerprint signing.asc boot-test.log |cmp - SHA256SUMS
[[ $(find rpms -mindepth 1 |wc -l) == 5 && -z $(find rpms -type l -print -quit) ]]
mkdir "$work/trust"
rpmkeys --dbpath "$work/trust" --import signing.asc
for rpmfile in rpms/*.rpm;do
    rpmkeys --dbpath "$work/trust" -Kv "$rpmfile" >"$work/signature"
    grep -Fiq "key fingerprint: $key: OK" "$work/signature"
    grep -Fq 'Payload SHA256 digest: OK' "$work/signature"
done
companion=$PWD/rpms/$family-deploy-control-$version.noarch.rpm
run_test() {
    unshare --map-auto --map-root-user --mount --net --pid --fork --kill-child --mount-proc \
        dnf5 -y --installroot="$root" --forcearch=aarch64 --releasever=46 --no-plugins --cacheonly \
        --setopt=installonly_limit=0 --setopt=install_weak_deps=0 --setopt=localpkg_gpgcheck=1 \
        --setopt=tsflags=test,noscripts,notriggers install "$@"
}
inventory() { rpm --dbpath "$db" -qa --qf '%{NEVRA}\n' |sort; }
for profile in runtime devel;do
    root=$work/$profile
    db=$root/usr/lib/sysimage/rpm
    mkdir -p "$root/etc" "$db"
    if [[ $profile == runtime ]];then
        input=$snapshot
        files=("$PWD/rpms/$family-core-$version.aarch64.rpm" "$PWD/rpms/$family-$version.aarch64.rpm"
               "$PWD/rpms/$family-singleboot-$version.aarch64.rpm")
    else
        input=$sdk
        files=("$PWD/rpms/$family-devel-$version.noarch.rpm")
    fi
    cp --reflink=auto "$input" "$db/rpmdb.sqlite"
    chmod 600 "$db/rpmdb.sqlite"
    rpmkeys --dbpath "$db" --import signing.asc
    inventory >"$root/before"
    if run_test "${files[0]}" >"$root/refusal" 2>&1; then
        echo "Unexpected $profile success without deploy-control" >&2;exit 1
    fi
    grep -Fq "nothing provides $family-deploy-control = $version" "$root/refusal" || {
        tail -20 "$root/refusal" >&2;exit 1
    }
    run_test "${files[@]}" "$companion" >"$root/plan" 2>&1 || { tail -20 "$root/plan" >&2; exit 1; }
    grep -Fq 'Test mode enabled' "$root/plan"
    grep -Fxq 'Complete!' "$root/plan"
    # Only the two unversioned helpers can replace an installed package.
    if ! awk -v family="$family" -v expected="$((${#files[@]}+1))" '
        /^[[:space:]]*(Removing|Downgrading)/ {exit 1}
        $1=="replacing" && $2!=family "-singleboot" && $2!=family "-deploy-control" {exit 1}
        $4=="@commandline" {n++}
        END {if(n!=expected)exit 1}
    ' "$root/plan";then
        echo "Unexpected $profile transaction plan" >&2
        tail -20 "$root/plan" >&2
        exit 1
    fi
    for pkg in "${files[@]}" "$companion";do
        name=$(rpm --dbpath "$db" -qp --qf '%{NAME}' "$pkg")
        awk -v pkg="$name" -v evr="0:$version" '$1==pkg && $3==evr && $4=="@commandline"{n++}END{exit n!=1}' "$root/plan"
    done
    inventory |cmp - "$root/before"
    echo "Offline DNF $profile test passed for $release, missing companion refused, package list unchanged"
done
sha256sum -c --strict --quiet "$work/inputs"
