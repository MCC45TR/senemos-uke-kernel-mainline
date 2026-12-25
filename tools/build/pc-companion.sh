#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
umask 077
[[ ( $# == 3 || $# == 4 || $# == 5 ) && $2 =~ ^[1-9][0-9]*$ && ! -e $3 ]]
family=${4:-senemos-uke-linux-kernel-mainline-unstable}
version=${5:-7.3.8}
[[ $version == 7.3.[89] ]]
[[ $family =~ ^senemos-uke-linux-kernel-mainline-(unstable|dev)$ ]]
pkg=$(realpath -e "$(dirname "$0")/../../packaging/rpm/kernel")
top=$(realpath -m "$3")
mkdir -p "$top/SOURCES"
install -m644 "$1" "$top/SOURCES/SHA256SUMS"
cp "$pkg/deploy-control/verify-installed" "$top/SOURCES/"
(cd "$top/SOURCES";sha256sum SHA256SUMS verify-installed >inputs.sha256)
rpmbuild -ba --define "_topdir $top" --define 'dist .fc46' \
    --define "pc_version $version" --define "pc_family $family" --define "pc_revision $2" "$pkg/pc-deploy-control.spec"
