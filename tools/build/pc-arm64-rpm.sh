#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Internal helper. The caller holds the state lock and owns work/ cleanup.
set -Eeuo pipefail
export LC_ALL=C
umask 077
trap 'echo "Local RPM preparation failed at line $LINENO" >&2' ERR
state=$1 input=$2 revision=$3
available=$(nproc)
jobs=${JOBS:-$((available < 32 ? available : 32))}
[[ $jobs =~ ^[1-9][0-9]?$ && $jobs -le 32 ]] || { echo "JOBS must be 1 to 32" >&2; exit 2; }
printf "Packaging development RPMs with %d jobs\n" "$jobs"
[[ $revision =~ ^[1-9][0-9]{0,8}$ ]]
[[ $state == "$PWD" && $state == */.senemos-arm64 && -d work && ! -L work &&
   ( $input == "$state/latest" || $input == "$state/work/result" ) ]]
here=$(dirname "$(realpath -e "$0")")
spec=$here/../../packaging/rpm/kernel/pc-arm64.spec
top=$state/work/rpmbuild
dest=$state/work/rpms
abi=7.3.9-uke-local
mkdir -m700 "$top" "$dest"
cp work/.owner "$dest/"
files=(Image sm7675-xiaomi-uke.dtb System.map Module.symvers config kernel.release modules.tar.zst signing_key.x509)
(
    cd "$input"
    for file in "${files[@]}" SHA256SUMS; do [[ -s $file && -f $file && ! -L $file ]]; done
    sha256sum "${files[@]}" | cmp - SHA256SUMS
    [[ $(<kernel.release) == "$abi" ]]
    grep -Fxq CONFIG_ARM64=y config
    grep -Fxq CONFIG_MODULE_SIG_FORCE=y config
    [[ $(od -An -tx1 -j56 -N4 Image | tr -d ' ') == 41524d64 ]]
    [[ $(od -An -tx1 -N4 sm7675-xiaomi-uke.dtb | tr -d ' ') == d00dfeed ]]
    # Allow only directories, regular modules and Kbuild metadata.
    tar --zstd -tvf modules.tar.zst --numeric-owner | awk '
        $1 !~ /^[-d]/ || NF != 6 {exit 1}
        {bytes+=$3}
        END {if (bytes>268435456 || NR>12000) exit 1}'
    tar --zstd -tf modules.tar.zst >"$top/paths"
    awk -v prefix="lib/modules/$abi/" '
        /(^|\/)\.\.?($|\/)/ {exit 1}
        $0=="lib/" || $0=="lib/modules/" {next}
        index($0,prefix)!=1 || seen[$0]++ {exit 1}
        {name=substr($0,length(prefix)+1)}
        name=="" || name ~ /^modules\.(order|builtin|builtin\.modinfo)$/ {next}
        name !~ /^kernel\/[A-Za-z0-9_.+\/-]*(\/|\.ko)$/ && name!="kernel/" {exit 1}
    ' "$top/paths"
)
rpmbuild -bb --quiet --target aarch64 --define "_topdir $top" \
    --define "_smp_build_ncpus $jobs" --define "_smp_mflags -j$jobs" --define "uke_rpm_jobs $jobs" \
    --define "_sourcedir $input" --define "_buildhost senemos-pc" \
    --define "local_revision $revision" "$spec"
packages=("$top"/RPMS/aarch64/*.rpm)
[[ ${#packages[@]} == 2 ]]
# Use a dedicated user-private development key. Never touch system trust or
# the developer's regular GnuPG home. Fail closed if a saved key is missing.
export GNUPGHOME=$state/rpm-keys
if mkdir -m700 "$GNUPGHOME" 2>/dev/null; then
    gpg --batch --quiet --pinentry-mode loopback --passphrase '' --quick-generate-key \
        'Senemos Uke local development RPMs' rsa3072 sign 0
    gpg --batch --quiet --with-colons --list-secret-keys |
        awk -F: '$1=="fpr"{print $10}' >"$GNUPGHOME/fingerprint"
fi
[[ -d $GNUPGHOME && -O $GNUPGHOME && ! -L $GNUPGHOME && $(stat -c %a "$GNUPGHOME") == 700 ]]
[[ -f $GNUPGHOME/fingerprint && ! -L $GNUPGHOME/fingerprint ]]
key=$(<"$GNUPGHOME/fingerprint")
[[ $key =~ ^[A-F0-9]{40}$ ]]
gpg --batch --armor --export "$key" >"$dest/local-rpm-key.asc"
rpmsign --define '_openpgp_sign gpg' --key-id "$key" --addsign "${packages[@]}"
mkdir "$top/trust" "$top/unpacked"
rpmkeys --dbpath "$top/trust" --import "$dest/local-rpm-key.asc"
for package in "${packages[@]}"; do
    rpmkeys --dbpath "$top/trust" --checksig --verbose "$package" >"$top/check"
    grep -Fiq "key fingerprint: $key: OK" "$top/check"
    grep -Fq 'Payload SHA256 digest: OK' "$top/check"
    query=(rpm --dbpath "$top/trust" -qp "$package")
    [[ $("${query[@]}" --qf '%{VERSION}-%{RELEASE}.%{ARCH}') == "7.3.9-$revision$(rpm --eval '%{?dist}').aarch64" ]]
    [[ $("${query[@]}" --qf '%{NAME}-%{VERSION}-%{RELEASE}.%{ARCH}.rpm') == "${package##*/}" ]]
    [[ -z $("${query[@]}" --scripts --triggers) ]]
    "${query[@]}" -l | awk -v dir="/usr/lib/senemos/development/$abi" '
        $0 != dir && index($0,dir"/")!=1 {exit 1}'
    rpm2cpio "$package" | (cd "$top/unpacked"; cpio -idm --quiet --no-preserve-owner --no-absolute-filenames)
done
rpm --dbpath "$top/trust" --ignorearch --test -i "${packages[@]}"
# Compare the packaged bytes, including each signed module, in tar order.
(
    cd "$top/unpacked/usr/lib/senemos/development/$abi"
    for file in "${files[@]}"; do
        if [[ $file != modules.tar.zst ]]; then cmp "$file" "$input/$file"; fi
    done
    sed -e '/\/$/d' -e 's|^lib/modules/[^/]*/||' "$top/paths" >"$top/members"
    tar --zstd -xOf "$input/modules.tar.zst" | sha256sum >"$top/archive.sha256"
    xargs -d '\n' cat -- <"$top/members" | sha256sum | cmp - "$top/archive.sha256"
    printf 'Verified %s kernel modules and local RPM signatures\n' "$(wc -l <modules.order)"
)
mv "${packages[@]}" "$dest/"
printf '%s\n' "$revision" >"$dest/REVISION"
(cd "$dest"; sha256sum -- *.rpm local-rpm-key.asc REVISION >SHA256SUMS)
printf 'Local development RPMs only. No boot images or A/B staging. Key %s\n' "$key"
