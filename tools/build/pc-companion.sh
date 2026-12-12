#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
umask 077
[[ $# == 3 && $2 =~ ^[1-9][0-9]*$ && ! -e $3 ]]
pkg=$(realpath -e "$(dirname "$0")/../../packaging/rpm/kernel")
top=$(realpath -m "$3")
mkdir -p "$top/SOURCES"
install -m644 "$1" "$top/SOURCES/SHA256SUMS"
cp "$pkg/deploy-control/verify-installed" "$top/SOURCES/"
(cd "$top/SOURCES";sha256sum SHA256SUMS verify-installed >inputs.sha256)
rpmbuild -ba --define "_topdir $top" --define 'dist .fc46' \
    --define "pc_revision $2" "$pkg/pc-deploy-control.spec"
