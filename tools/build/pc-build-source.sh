#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Offline build of an approved, digest-pinned cumulative source package.
set -Eeuo pipefail
umask 077
export LC_ALL=C
[[ $# == 4 && $(uname -m) == x86_64 && $EUID != 0 ]]
here=$(dirname "$(realpath -e "$0")")
work=$(realpath -e "$1")
srpm=$(realpath -e "$2")
hash=$3
family=senemos-uke-linux-kernel-mainline-unstable
if [[ ${srpm##*/} == senemos-uke-linux-kernel-mainline-dev-7.3.[89]-*.fc46.src.rpm ]]; then
    family=senemos-uke-linux-kernel-mainline-dev
fi
[[ $hash =~ ^[a-f0-9]{64}$ ]]
[[ $srpm == */$family-7.3.[89]-*.fc46.src.rpm && -f $srpm ]]
[[ $(sha256sum < "$srpm" | cut -d' ' -f1) == "$hash" ]] || { echo 'Source digest mismatch' >&2; exit 1; }
root=$(realpath -e "$SENEMOS_ARM64_ROOT")
emulator=$(realpath -e "$SENEMOS_QEMU")
[[ $root != / && -d $root && -O $root && $emulator != *:* && $emulator != *\\* ]]
[[ $(sha256sum < "$emulator" | cut -d' ' -f1) == "$SENEMOS_QEMU_SHA256" ]]
available=$(nproc)
jobs=${JOBS:-$((available < 32 ? available : 32))}
[[ $jobs =~ ^[1-9][0-9]?$ && $jobs -le 32 ]]
cd "$work"
[[ ! -e builddir && ! -e native && ! -e root && -O . && $(stat -c %a .) == 700 ]]
[[ -f $root/.senemos-ready && ! -L $root/.senemos-ready ]]
[[ $(cat "$root/.senemos-ready") == "$(sha256sum <"$root/usr/lib/sysimage/rpm/rpmdb.sqlite" |cut -d' ' -f1)" ]]
# The input is flat by contract. Refuse all links and directory traversal.
query=(env -u LD_LIBRARY_PATH rpm -qp "$srpm")
nvr=$("${query[@]}" --qf '%{VERSION}-%{RELEASE}')
[[ $nvr =~ ^7[.]3[.][89]-[1-9][0-9]*[.]fc46$ ]]
[[ $("${query[@]}" --qf '%{NAME}:%{ARCH}:%{SOURCEPACKAGE}') == "$family:aarch64:1" ]]
[[ ${srpm##*/} == "$family-$nvr.src.rpm" ]]
"${query[@]}" --qf '[%{FILENAMES}\t%{FILEDIGESTS}\t%{FILEMODES:perms}\n]' |
    awk -F '\t' 'NF!=3 || $1!~/^[a-zA-Z0-9_+.-]+$/ || $1~/^\./ ||
        $2!~/^[0-9a-f]{64}$/ || $3!~/^-/ || seen[$1]++ {exit 1}
        {print $2"  "$1}' >members.sha256
grep -Fq "  $family.spec" members.sha256
printf '%s\n' "$nvr" >evr
mkdir -p builddir/build/{SOURCES,SPECS}
(
    cd builddir/build/SOURCES
    env -u LD_LIBRARY_PATH rpm2cpio "$srpm" |cpio --quiet -idm --no-absolute-filenames --no-preserve-owner
    sha256sum --strict --quiet -c ../../../members.sha256
    [[ $(find . -mindepth 1 |wc -l) == $(wc -l <../../../members.sha256) ]]
    mv "$family.spec" ../SPECS/
)
bash "$here/pc-camss-headers.sh" "builddir/build/SPECS/$family.spec" builddir/build/SOURCES
bash "$here/pc-typec-header.sh" "builddir/build/SPECS/$family.spec" builddir/build/SOURCES
if [[ ( $4 == --production || $4 == --prepare-source ) && ${SENEMOS_PREP_CACHE:-1} == 1 ]]; then
    bash "$here/pc-source-cache.sh" stage "builddir/build/SPECS/$family.spec" \
        "$(<"$root/.senemos-ready")" "$SENEMOS_QEMU_SHA256" ||
        echo 'Prepared source cache unavailable, running full prep' >&2
    # The worker returns ownership even if a later packaging step failed.
    trap 'bash "$here/pc-source-cache.sh" save || echo "Could not save prepared source" >&2' EXIT
fi
if [[ $4 == --prepare-source ]];then
    [[ -f builddir/pc-rpm-prep.sh ]] || { echo "No eligible prep recipe or cache budget" >&2; exit 1; }
    touch builddir/prep-only
fi
cp evr builddir/
cp "$here/pc-worker-build.sh" builddir/build.sh
if [[ $4 == --check-production ]];then
    cp "$here/test-pc-kbuild-rust.sh" builddir/
    touch builddir/probe-only
fi
bash "$here/pc-native-tools.sh" "$work/native"
echo "Full ARM64 production recipe $nvr, source $hash"
env -u LD_LIBRARY_PATH unshare --map-auto --map-root-user --mount --net --pid --fork \
    --kill-child --mount-proc bash "$here/pc-worker.sh" "$root" "$emulator" "$work" "$work/native" "$jobs"
if [[ $4 == --check-production ]];then
    rustc --edition 2024 -Dwarnings "$here/pc-payload-audit.rs" -o audit-probe
    gzip -dc builddir/probe.cpio.gz | ./audit-probe
    echo 'Verified ARM64 dracut test archive'
fi
if [[ $4 == --prepare-source ]];then
    trap - EXIT
    if [[ ! -f builddir/prep.restored ]]; then
        [[ -f builddir/prep.ready ]] || { echo "Source snapshot unavailable" >&2; exit 1; }
        bash "$here/pc-source-cache.sh" save
        [[ -f prep.published ]]
    fi
fi
