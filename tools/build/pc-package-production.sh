#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Internal helper. The source build and the signing key never share a root.
set -Eeuo pipefail
umask 077
export LC_ALL=C
[[ $# == 4 && $EUID != 0 ]]
state=$(realpath -e "$1")
work=$(realpath -e "$2")
srpm=$(realpath -e "$3")
sha=$4
[[ $state == */.senemos-arm64 && $work == "$state"/full.???????? && ! -e $work/result ]]
here=$(dirname "$(realpath -e "$0")")
cd "$work"
evr=$(<evr)
[[ $evr =~ ^7[.]3[.][89]-([1-9][0-9]*)[.]fc46$ ]]
rev=${BASH_REMATCH[1]}
krel=${evr%.fc46}-unstable
family=senemos-uke-linux-kernel-mainline-unstable
if [[ ${srpm##*/} == senemos-uke-linux-kernel-mainline-dev-7.3.[89]-*.fc46.src.rpm ]]; then
    family=senemos-uke-linux-kernel-mainline-dev
fi
[[ $(sha256sum <"$srpm" |cut -d' ' -f1) == "$sha" ]]
export GNUPGHOME=$state/production-keys
if [[ ! -e $GNUPGHOME && ! -L $GNUPGHOME ]]; then
    mkdir -m700 keys
    GNUPGHOME=$work/keys gpg --batch --quiet --pinentry-mode loopback --passphrase '' \
        --quick-generate-key 'Senemos Uke local production builds' rsa3072 sign 0
    GNUPGHOME=$work/keys gpg --batch --quiet --with-colons --list-secret-keys |
        awk -F: '$1=="fpr"{print $10}' >keys/fingerprint
    gpgconf --homedir "$work/keys" --kill gpg-agent
    mv -T keys "$GNUPGHOME"
fi
[[ -d $GNUPGHOME && -O $GNUPGHOME && ! -L $GNUPGHOME && $(stat -c %a "$GNUPGHOME") == 700 ]]
[[ -f $GNUPGHOME/fingerprint && ! -L $GNUPGHOME/fingerprint && -O $GNUPGHOME/fingerprint ]]
key=$(<"$GNUPGHOME/fingerprint")
[[ $key =~ ^[A-F0-9]{40}$ && $key != 2204A661EA630A5303500085538797E72A3E4ECA ]]
mkdir -m700 result result/rpms review trust
gpg --batch --armor --export "$key" >result/signing.asc
rpmkeys --dbpath "$work/trust" --import result/signing.asc
sign_one() {
    local f=$1
    [[ -f $f && ! -L $f && -O $f && $(stat -c %h "$f") == 1 ]]
    rpmsign --define '_openpgp_sign gpg' --key-id "$key" --addsign "$f"
    rpmkeys --dbpath "$work/trust" --checksig --verbose "$f" >signature
    grep -Fiq "key fingerprint: $key: OK" signature
    grep -Fq 'Payload SHA256 digest: OK' signature
    mv -T "$f" "result/rpms/${f##*/}"
}
[[ $(find builddir/build/RPMS -name '*.rpm'|wc -l) == 4 ]]
for suffix in '' -core -singleboot -devel; do
    arch=aarch64
    if [[ $suffix == -devel ]];then arch=noarch;fi
    sign_one "builddir/build/RPMS/$arch/$family$suffix-$evr.$arch.rpm"
done
bash "$here/pc-payload.sh" "$work/result/rpms" "$srpm" "$sha" "$work/result/signing.asc" \
    "$key" "$work/review" inventory
[[ $(<review/kernel.release) == "$krel" ]]
bash "$here/pc-companion.sh" review/inventory "$rev" "$work/companion" "$family" "${evr%%-*}"
companion=$family-deploy-control-$evr.noarch.rpm
sign_one "companion/RPMS/noarch/$companion"
rpm --dbpath "$work/trust" -qp --qf '%{NAME}-%{VERSION}-%{RELEASE}.%{ARCH}.rpm\n' \
    "result/rpms/$companion" | grep -Fx "$companion"
rpm2cpio "result/rpms/$companion" | (cd review/root; cpio -idm --quiet --no-preserve-owner --no-absolute-filenames)
cmd=review/root/usr/libexec/senemos/deploy-control/$krel
cmp "$here/../../packaging/rpm/kernel/deploy-control/verify-installed" "$cmd/verify"
cmp review/inventory "$cmd/SHA256SUMS"
bash "$cmd/verify" "$work/review/root"
LD_LIBRARY_PATH=${SENEMOS_SDK_LD_PATH:-} bash "$here/pc-audit.sh" "$work/review"
bash "$here/pc-smoke.sh" "$work/review" "$krel" >result/boot-test.log
cp review/{kernel.release,inventory} result/
printf '%s  %s\n' "$sha" "${srpm##*/}" >result/source.sha256
printf '%s\n' "$key" >result/fingerprint
printf '%s\n' senemos-production-v1 >result/.owner
(
    cd result
    sha256sum rpms/*.rpm kernel.release inventory source.sha256 fingerprint signing.asc boot-test.log >SHA256SUMS
    sha256sum --strict --quiet -c SHA256SUMS
)
echo "Verified $krel locally. Signing key $key. No upload, device or trust changes."
