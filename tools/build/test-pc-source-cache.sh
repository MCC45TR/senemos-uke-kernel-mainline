#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Exercise RPM's prep command and the host cache with the production manifest.
set -Eeuo pipefail
umask 077
[[ $# == 2 ]]
spec=$(realpath -e "$1")
manifest=$(realpath -e "$2")
here=$(dirname "$(realpath -e "$0")")
work=$(mktemp -d "${TMPDIR:-/tmp}/prep-test.XXXXXXXX")
trap 'rm -rf --one-file-system -- "$work"' EXIT
cd "$work"
export XDG_CACHE_HOME=$work/cache
mkdir -p cache/uke-build builddir/build
slot=cache/uke-build/production-prep-v1
cp "$manifest" members.sha256
stage() {
    rm -f builddir/prep.{previous,digest,allow,ready,restored} builddir/pc-rpm-prep.sh prep.key
    bash "$here/pc-source-cache.sh" stage "$spec" "${1:-db}" emulator
    [[ -s prep.key && $(wc -l <prep.inputs) == 30 ]]
}
run() {
    rpmbuild -bp --nodeps --define "_topdir $work/builddir/build" \
        --define "__spec_prep_cmd /usr/bin/bash $work/builddir/pc-rpm-prep.sh" test.spec >log 2>&1
}
cat >test.spec <<'SPEC'
Name: senemos-uke-linux-kernel-mainline-unstable
Version: 7.3.8
Release: 37
Summary: Prep fixture
License: MIT
%description
Source cache fixture
%prep
uke_prep_start=$SECONDS
echo checked >>%{_topdir}/checked
test ! -f %{_topdir}/refuse
echo "[GNUPG:] VALIDSIG fixture" >%{_topdir}/status
grep -F "[GNUPG:] VALIDSIG fixture" %{_topdir}/status
mkdir linux-7.3.5
echo prepared >>%{_topdir}/prepared
echo original >linux-7.3.5/value
SPEC
stage
run
grep -q 'cache=miss' log
bash "$here/pc-source-cache.sh" save
[[ -f prep.published && $(stat -c %a "$slot/snapshot") == 600 ]]
tree=builddir/build/BUILD/senemos-uke-linux-kernel-mainline-unstable-7.3.8-build/linux-7.3.5
echo changed >"$tree/value"
stage
run
grep -q 'cache=hit' log
[[ $(<"$tree/value") == original && $(wc -l <builddir/build/checked) == 2 &&
   $(wc -l <builddir/build/prepared) == 1 ]]
# Reuse must never suppress an upstream verification failure.
stage
touch builddir/build/refuse
if run; then exit 1; fi
[[ ! -e builddir/prep.restored && ! -e builddir/prep.ready ]]
rm builddir/build/refuse
# A different or unreviewed preparation recipe always runs the normal path.
cp "$spec" unknown.spec
sed -i '/^%prep$/a : changed' unknown.spec
rm -f builddir/pc-rpm-prep.sh prep.key
bash "$here/pc-source-cache.sh" stage unknown.spec db emulator
[[ ! -e prep.key && ! -e builddir/pc-rpm-prep.sh ]]
stage newdb
[[ ! -e builddir/prep.previous ]]
sed -Ei '/  uke-oss-runtime-738[.]tar[.]xz$/s/^[0-9a-f]{64}/aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa/' members.sha256
stage
[[ -s builddir/prep.previous ]]
sed -Ei '/  uke-ucsi7353[.]sha256$/s/^[0-9a-f]{64}/bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb/' members.sha256
stage
[[ ! -e builddir/prep.previous ]]
cp "$manifest" members.sha256
stage
echo "false" >>test.spec
if run;then exit 1;fi
[[ ! -e builddir/prep.ready ]]
sed -i '$d' test.spec
echo damage >>"$slot/snapshot"
stage
run
grep -q 'cache=miss' log
[[ -f builddir/prep.ready && $(<"$tree/value") == original ]]
echo 'RPM prep reuse, source and toolchain invalidation, signature refusal and recovery passed'
