#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC-only overlay on the reviewed PenguinOS Dev source. No RPM installation.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 3 && $EUID != 0 && $(uname -sm) == 'Linux x86_64' ]] || {
    echo "Usage: $0 RPM_TOPDIR FEDORA_PSMISC_ARM64_RPM NEW_OUTPUT" >&2
    exit 2
}
top=$(realpath -e "$1")
psmisc=$(realpath -e "$2")
out=$(realpath -e "$(dirname "$3")")/$(basename "$3")
src=$(realpath -e "$(dirname "$0")/../../boot/image/provision")
[[ ! -e $out && ! -L $out && $(df -B1 --output=avail "${out%/*}"|tail -1) -gt 8589934592 ]]
work=$(mktemp -d "$out.work.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
cd "$work"
spec=senemos-uke-linux-kernel-mainline-dev.spec
recipe=senemos-uke-boot-recipe.tar.xz
mkdir result SPECS
cp "$top/SPECS/$spec" SPECS/
cp "$top/SOURCES/"{"$recipe",boot-payload.json,uke-control-early-charge.aarch64.rpm,uke-early-charge-copr-key.gpg} .
cp "$psmisc" psmisc.rpm
sha256sum -c --strict --quiet - <<'PINS'
4deeadac3619e01599a72786feb7797984bd94e45a8f5604b23814566ffb2a53  boot-payload.json
b29789c6068d88db0ca71a823c782ffb46d766b3931b9864ad2297a9e09aa15a  senemos-uke-boot-recipe.tar.xz
f13acaa4f54febb5dc8ca93ff3463d447e3caf9d08488d6ffcfdca1b0b688b9f  SPECS/senemos-uke-linux-kernel-mainline-dev.spec
5e60a9f53431b4bf6ea4dcf17b28588c60250b0de392aa4b43e5e51df2614141  uke-control-early-charge.aarch64.rpm
09612473936422a20ac218402142f6e40b903e42f78d6d9bc13c1812db435d50  uke-early-charge-copr-key.gpg
b6be73bed149e9280a4e9e6ca83ecc9155b8e80005caa58a23623f7a5d745607  psmisc.rpm
PINS
mkdir db
rpmkeys --dbpath "$PWD/db" --import uke-early-charge-copr-key.gpg
rpmkeys --dbpath "$PWD/db" -Kv uke-control-early-charge.aarch64.rpm >control.status
grep -Fq 'key fingerprint: 2204a661ea630a5303500085538797e72a3e4eca: OK' control.status
rpmkeys -Kv psmisc.rpm >fedora.status
grep -Fq 'key fingerprint: d924b10d3e810dabdd8b56b596e7e91491211fce: OK' fedora.status
rpm2cpio psmisc.rpm |cpio -i --quiet --to-stdout ./usr/bin/fuser >result/uke-provision-fuser.aarch64
echo 'd73d4a6534008afd153c21ca942d129f917ede4f96d98e25411f8bce81039a46  result/uke-provision-fuser.aarch64' |sha256sum -c --strict --quiet -
tar -xJpf "$recipe"
(
    cd boot-recipe
    cmp lock.json ../boot-payload.json
    verify(){
        jq -r '.source_assets[]|.sha256+"  "+.path' lock.json |sha256sum -c --strict --quiet -
    }
    verify
    for name in stage-capture.sh uke-provision-gadget.service;do
        path=src/boot/provision/$name
        [[ -f $path && ! -L $path && -f $src/$name && ! -L $src/$name ]]
        cat "$src/$name" >"$path"
        jq -e --arg p "$path" --arg d "$(sha256sum <"$path"|cut -c1-64)" '
            if ([.source_assets[]|select(.path==$p)]|length)!=1 then error("unregistered asset")
            else (.source_assets[]|select(.path==$p).sha256)=$d end' lock.json >next
        mv next lock.json
    done
    verify
    bash -n src/boot/provision/stage-capture.sh
    cp lock.json ../result/boot-payload.json
)
tar --sort=name --mtime=@0 --owner=0 --group=0 --numeric-owner -cJf "result/$recipe" boot-recipe
# The recipe verifies the signed Control RPM as part of early charge setup.
# Supply the helper paths solely to the existing provisioning build.
sed -e '/^Source671:/a Source672: uke-provision-fuser.aarch64' \
    -e 's|UKE_EXPORT_PROVISIONING_PROFILES=1 |UKE_EXPORT_PROVISIONING_PROFILES=1 UKE_PROVISION_CONTROL_RPM="%{SOURCE632}" UKE_PROVISION_FUSER="%{SOURCE672}" |' \
    "SPECS/$spec" >updated.spec
[[ $(grep -Fc 'UKE_PROVISION_FUSER="%{SOURCE672}"' updated.spec) == 1 ]]
diff -u --label "a/SPECS/$spec" --label "b/SPECS/$spec" "SPECS/$spec" updated.spec \
    >result/provision.patch || [[ $? == 1 ]]
git apply --check result/provision.patch
(cd result;sha256sum "$recipe" boot-payload.json uke-provision-fuser.aarch64 provision.patch >SHA256SUMS)
mv -nT result "$out"
[[ ! -d result ]]
