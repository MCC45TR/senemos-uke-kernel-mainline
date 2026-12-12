#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Render one self-contained COPR source job from the reviewed submission.
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 3 && $1 =~ ^[1-9][0-9]{6,9}$ && ! -e $3 && ! -L $3 ]] ||
    { echo "Usage: $0 BUILD_ID SUBMITTED_SRPM NEW_WORKER" >&2; exit 2; }
id=$1 srpm=$(realpath -e "$2") worker=$(realpath -m "$3")
family=senemos-uke-linux-kernel-mainline-unstable
[[ ${srpm##*/} =~ ^$family-7\.3\.8-([1-9][0-9]*)\.fc46\.src\.rpm$ ]]
rev=${BASH_REMATCH[1]}
nvr=7.3.8-$rev
[[ $(rpm -qp --qf '%{NAME}-%{VERSION}-%{RELEASE}:%{SOURCEPACKAGE}' "$srpm") == "$family-$nvr.fc46:1" ]]
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
rpm -qp --qf '[%{FILENAMES}\t%{FILEDIGESTS}\n]' "$srpm" | sort >"$work/members"
members=$(sha256sum <"$work/members" | cut -d' ' -f1)
rpm2cpio "$srpm" | (cd "$work"; cpio -id --quiet --no-absolute-filenames --no-preserve-owner ./uke-early-charge-copr-key.gpg)
mv "$work/uke-early-charge-copr-key.gpg" "$work/project.gpg"
cd "$(dirname "$0")"
cp verify-build.sh check-tree.sh check-boot.sh verify-installed deploy-control.spec.in ../../../../tools/build/inspect-embedded-initramfs.sh "$work/"
cd "$work"
printf '%s %s %s\n' "$id" "$nvr" "$members" >kernel-input
tar --sort=name --mtime=@0 --owner=0 --group=0 --numeric-owner --mode='u+rwX,go+rX,go-w' \
    -cJf files.tar.xz check-boot.sh inspect-embedded-initramfs.sh verify-build.sh check-tree.sh verify-installed deploy-control.spec.in project.gpg kernel-input
{
    cat <<'HEADER'
#!/usr/bin/bash
set -Eeuo pipefail
export LC_ALL=C
mkdir result
base64 -d <<'PAYLOAD' | tar -xJf - -C result
HEADER
    base64 files.tar.xz
    cat <<'FOOTER'
PAYLOAD
read -r id nvr members <result/kernel-input
bash result/verify-build.sh "$id" "$nvr" "$members" result/project.gpg result/SHA256SUMS
digest=$(sha256sum <result/SHA256SUMS | cut -d' ' -f1)
sed -e "s/@REV@/${nvr##*-}/g" -e "s/@ID@/$id/g" -e "s/@MEMBERS@/$members/g" \
    -e "s/@INVENTORY@/$digest/g" result/deploy-control.spec.in >result/senemos-uke-linux-kernel-mainline-unstable-deploy-control.spec
rm result/deploy-control.spec.in
FOOTER
} >job
bash -n job
install -m700 job "$worker"
