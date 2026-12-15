#!/usr/bin/bash
# Render the Dev package family from a verified cumulative RPM input set.
# Boot payloads, the -unstable ABI and the original charge RPM key stay pinned.
set -euo pipefail
export LC_ALL=C
umask 077
[[ $# == 2 && ! -e $2 && ! -L $2 ]]
src=$(realpath -e "$1")
dest=$(realpath -m "$2")
(cd "$src"; sha256sum --strict --quiet -c inputs.sha256 srpm.sha256)
mkdir -p "$dest"/rpm/{SOURCES,SPECS,SRPMS}
cd "$dest"
old=senemos-uke-linux-kernel-mainline-unstable
new=senemos-uke-linux-kernel-mainline-dev
spec=rpm/SPECS/$new.spec
cp -a --reflink=auto "$src"/rpm/SOURCES/. rpm/SOURCES/
sed -e "s/^Name: $old$/Name: $new/" \
    -e "/^Release:/a Provides: $old = %{version}-%{release}" \
    -e "/^%package core$/a Provides: $old-core = %{version}-%{release}" \
    -e "/^%package singleboot$/a Provides: $old-singleboot = %{version}-%{release}\nObsoletes: $old-singleboot < %{version}-%{release}" \
    -e "/^%package devel$/a Provides: $old-devel = %{version}-%{release}" \
    "$src/rpm/SPECS/$old.spec" >"$spec"
for file in rpm/SOURCES/unstable-{boot-family-,}merged-contract.sh; do
    before=$(sha256sum <"$file" | cut -d' ' -f1)
    sed -i "s/$old/$new/g" "$file"
    if [[ $file == */unstable-merged-contract.sh ]]; then
        # shellcheck disable=SC2016
        sed -i '/^\[\[ \$obsoletes == /c\
expected_obsoletes=$(printf "%s\\t%s\\n" "%package singleboot" "Obsoletes: senemos-uke-linux-kernel-mainline-unstable-singleboot < $evr" "%package singleboot" "Obsoletes: uke-senemos-dtbo <= 1.0-1$dist")\n[[ $obsoletes == "$expected_obsoletes" ]]' "$file"
        grep -Fq "$before" "$spec"
    fi
    bash -n "$file"
    after=$(sha256sum <"$file" | cut -d' ' -f1)
    [[ $before != "$after" ]]
    sed -i "s/$before/$after/g" "$spec"
done
rpmspec -P --target aarch64 --define 'dist .fc46' "$spec" >expanded
grep -Fxq "Name: $new" expanded
grep -Fxq "Requires: $new-deploy-control = $(rpmspec -q --srpm --target aarch64 --define 'dist .fc46' --qf '%{VERSION}-%{RELEASE}' "$spec")" expanded
grep -Eq '^Provides: kernel-uname-r\(7\.3\.8-[1-9][0-9]*-unstable\)$' expanded
sha256sum rpm/SPECS/* rpm/SOURCES/* >inputs.sha256
rpmbuild -bs --nodeps --target aarch64 --define 'dist .fc46' --define "_topdir $dest/rpm" "$spec" >srpm.log 2>&1
sha256sum rpm/SRPMS/*.src.rpm >srpm.sha256
rpm -qp --qf '[%{FILENAMES}\t%{FILEDIGESTS}\n]' rpm/SRPMS/*.src.rpm |sort >rpm/submitted-members.tsv
for f in "$src"/rpm/SRPMS/*.src.rpm rpm/SRPMS/*.src.rpm; do
    rpm -qp --qf '[%{FILENAMES}\t%{FILEDIGESTS}\n]' "$f" |sort |grep -vE '^(senemos-uke-linux-kernel-mainline-(unstable|dev)\.spec|unstable-(boot-family-)?merged-contract\.sh)[[:space:]]' >"${f##*/}.list"
done
cmp ./*.list
cat srpm.sha256
