#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Validate a signed full build against a separately pinned key. Never import
# into the host database. The official COPR verifier remains independent.
set -Eeuo pipefail
export LC_ALL=C
umask 077
trap 'echo "ARM64 payload check failed at line $LINENO" >&2' ERR
[[ $# == 7 && $EUID != 0 ]]
here=$(dirname "$(realpath -e "$0")")
ctl=$here/../../packaging/rpm/kernel/deploy-control
dir=$(realpath -e "$1")
srpm=$(realpath -e "$2")
digest=$3
pubkey=$(realpath -e "$4")
fingerprint=$(printf '%s' "$5" | tr A-F a-f)
work=$(realpath -e "$6")
stage=$7
[[ $stage == inventory || $stage == verify ]]
[[ $fingerprint =~ ^[a-f0-9]{40}$ && $digest =~ ^[a-f0-9]{64}$ ]]
[[ $(sha256sum <"$srpm"|cut -d' ' -f1) == "$digest" ]]
cd "$work"
[[ -O . && $(stat -c %a .) == 700 && ! -e root && ! -e trust ]]
mkdir trust root
export TMPDIR=$work
rpmkeys --dbpath "$work/trust" --import "$pubkey"
rpmkeys --dbpath "$work/trust" -l | awk '{print $1}' | grep -Fx "$fingerprint"
query=(rpm --dbpath "$work/trust" -qp)
family=senemos-uke-linux-kernel-mainline-unstable
if [[ ${srpm##*/} == senemos-uke-linux-kernel-mainline-dev-7.3.[89]-*.fc46.src.rpm ]]; then
    family=senemos-uke-linux-kernel-mainline-dev
fi
evr=$("${query[@]}" --qf '%{VERSION}-%{RELEASE}' "$srpm")
[[ $evr =~ ^7[.]3[.][89]-[1-9][0-9]*[.]fc46$ ]]
[[ ${srpm##*/} == "$family-$evr.src.rpm" ]]
[[ $("${query[@]}" --qf '%{NAME}:%{ARCH}:%{SOURCEPACKAGE}' "$srpm") == "$family:aarch64:1" ]]
krel=${evr%.fc46}-unstable
rpm2cpio "$srpm" | cpio -idm --quiet --no-preserve-owner --no-absolute-filenames \
    ./senemos-native-profile-7.3.5.tar.xz ./o82-ambient.tar.xz ./uke-kernel-devel.tar.xz
tar -xJf senemos-native-profile-7.3.5.tar.xz native-profile/tests/kernel-module-signatures-contract.sh
echo 'a59653c438da0af5a2f77191a4d92d5bcc27e3cfa8407b4c27f0a7a61bb0922a  native-profile/tests/kernel-module-signatures-contract.sh' | sha256sum -c --strict -
tar -xJf o82-ambient.tar.xz o82-ambient/retained-modules.txt o82-ambient/retain-modules.sh
verify_rpm() {
    local name=$1 arch=$2 src=$3 file=$dir/$1-$evr.$2.rpm
    [[ -f $file && ! -L $file ]]
    rpmkeys --dbpath "$work/trust" --checksig --verbose "$file" >signature
    grep -Fq "key fingerprint: $fingerprint: OK" signature
    grep -Fq 'Payload SHA256 digest: OK' signature
    [[ $("${query[@]}" --qf '%{NAME}-%{VERSION}-%{RELEASE}.%{ARCH}' "$file") == "$name-$evr.$arch" ]]
    [[ $("${query[@]}" --qf '%{SOURCERPM}' "$file") == "$src-$evr.src.rpm" ]]
    "${query[@]}" --requires "$file" >requires
    if grep -Ei 'python|pypy' requires; then exit 1; fi
    local item
    case $name in
        "$family")
            for item in boot core dtbs modules;do
                grep -Fxq "$family-$item = $evr" requires
            done
            for item in alternating-checkpoint-v2 inactive-slot-no-image-backup-v1 guarded-automatic \
                        transaction-v1 final-transaction-v2 o82-private-color-v5;do
                grep -Fxq "uke-kernel-update($item) >= 1" requires
            done
            grep -Fxq 'uke-control(critical-rollback-v1) >= 1' requires ;;
        "$family-core")
            "${query[@]}" --provides "$file" >provides
            for item in boot core dtbs modules;do
                grep -Fxq "$family-$item = $evr" provides
            done ;;
        "$family-singleboot")
            grep -Fxq "$family = $evr" requires
            grep -Fxq 'uke-kernel-update(root-filesystem-v2) >= 1' requires ;;
    esac
    if [[ $name == "$family-core" || $name == "$family-devel" ]]; then
        # The signed .35 parent predates the hard dependency. Only accept that
        # exact archive for an offline replay with the original COPR signer.
        if [[ $stage == verify && $fingerprint == 2204a661ea630a5303500085538797e72a3e4eca &&
              $digest == 8a8cd78d572f5602205500d460ec22071af8d80d8362f1078aebfab974e9d605 ]]; then
            [[ $evr == 7.3.8-35.fc46 ]]
        else
            grep -Fxq "$family-deploy-control = $evr" requires
        fi
    fi
    "${query[@]}" -l "$file" >>paths
    rpm2cpio "$file" | (cd root; cpio -idm --quiet --no-preserve-owner --no-absolute-filenames)
}
verify_rpm "$family" aarch64 "$family"
verify_rpm "$family-core" aarch64 "$family"
verify_rpm "$family-singleboot" aarch64 "$family"
verify_rpm "$family-devel" noarch "$family"
if [[ $stage == verify ]];then
    verify_rpm "$family-deploy-control" noarch "$family-deploy-control"
fi
bash "$ctl/check-tree.sh" "$krel"
"${query[@]}" --qf '[%{FILEDIGESTS}  %{FILENAMES}\n]' "$srpm" >source-inputs
bash "$here/pc-devel-headers.sh" source-inputs uke-kernel-devel.tar.xz "root/usr/src/kernels/$krel"
bash "$here/pc-oss-check.sh" "$krel" source-inputs \
    "root/usr/share/senemos/uke/$krel/source-composition.json" "root/usr/lib/modules/$krel"
bash "$ctl/check-boot.sh" "$krel"
modules=root/usr/lib/modules/$krel/kernel
find "$modules" -type f -print0 >module-files
total=0
while IFS= read -r -d '' module;do
    case $module in
        *.ko.zst) zstd -qdc -- "$module" >module.ko ;;
        *.ko) cp -- "$module" module.ko ;;
        *) echo "Unexpected module file $module" >&2;exit 1 ;;
    esac
    readelf -h module.ko >header
    grep -Eq 'Machine:[[:space:]]+AArch64$' header
    grep -Eq 'Type:[[:space:]]+REL ' header
    ((++total))
done <module-files
(( total > 0 ))
echo "Verified ARM64 ELF headers for $total kernel modules"
bash native-profile/tests/kernel-module-signatures-contract.sh "$work/root/usr/src/kernels/$krel" \
    "$work/root/usr/lib/modules/$krel" "$work/root/usr/share/senemos/uke/$krel/module-signing.x509"
(
    cd root
    find "usr/lib/modules/$krel/kernel" "usr/lib/modules/$krel/dtb" "usr/lib/senemos/kernel-updates/$krel" \
        "usr/lib/modules/$krel"/{vmlinuz,modules.builtin,config,System.map,uke-boot-selector} \
        "usr/share/senemos/uke/$krel/module-signing.x509" -type f -print0 |
        sort -z | xargs -0 -r sha256sum
) >inventory
bash "$ctl/verify-installed" root "$krel" "$work/inventory"
if [[ $stage == verify ]]; then
    companion=root/usr/libexec/senemos/deploy-control/$krel
    cmp "$ctl/verify-installed" "$companion/verify"
    cmp inventory "$companion/SHA256SUMS"
    bash "$companion/verify" "$work/root"
fi
printf '%s\n' "$krel" >kernel.release
