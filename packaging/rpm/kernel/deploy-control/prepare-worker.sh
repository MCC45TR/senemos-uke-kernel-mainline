#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Render one companion source RPM from the reviewed submission.
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 3 && $1 =~ ^[1-9][0-9]{6,9}$ && ! -e $3 && ! -L $3 ]] ||
    { echo "Usage: $0 BUILD_ID SUBMITTED_SRPM NEW_DIRECTORY" >&2; exit 2; }
id=$1 srpm=$(realpath -e "$2") worker=$(realpath -m "$3")
family=senemos-uke-linux-kernel-mainline-dev
[[ ${srpm##*/} =~ ^$family-7\.3\.8-([1-9][0-9]*)\.fc46\.src\.rpm$ ]]
rev=${BASH_REMATCH[1]}
nvr=7.3.8-$rev
[[ $(rpm -qp --qf '%{NAME}-%{VERSION}-%{RELEASE}:%{SOURCEPACKAGE}' "$srpm") == "$family-$nvr.fc46:1" ]]
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
rpm -qp --qf '[%{FILENAMES}\t%{FILEDIGESTS}\n]' "$srpm" | sort >"$work/members"
members=$(sha256sum <"$work/members" | cut -d' ' -f1)
# Source633 verifies the bundled legacy charge RPM only. Pin Dev independently.
cp "$(dirname "$(realpath -e "$0")")/dev-signing-key.asc" "$work/project.gpg"
echo "c3742be2b36c60c113ae096789d17ee458a21ea38bcf49ae1fd022fe6cd0d06d  $work/project.gpg" | sha256sum -c --quiet -
cd "$(dirname "$0")"
cp verify-build.sh check-tree.sh check-boot.sh verify-installed deploy-control.spec.in ../../../../tools/build/inspect-embedded-initramfs.sh "$work/"
cd "$work"
printf '%s %s %s\n' "$id" "$nvr" "$members" >kernel-input
mkdir -m700 "$worker"
sed -e "s/@REV@/$rev/g" -e "s/@ID@/$id/g" -e "s/@MEMBERS@/$members/g" \
    deploy-control.spec.in >"$family-deploy-control.spec"
install -m644 kernel-input ./*.sh verify-installed project.gpg "$family-deploy-control.spec" "$worker/"
rpmbuild -bs --define 'dist .fc46' --define "_topdir $work" --define "_sourcedir $worker" \
    --define "_srcrpmdir $worker" "$worker/$family-deploy-control.spec"
test -s "$worker/$family-deploy-control-$nvr.fc46.src.rpm"
