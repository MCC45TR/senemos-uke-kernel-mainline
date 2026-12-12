#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Run on the source worker. A local replay accepts the same signed artifacts.
set -Eeuo pipefail
export LC_ALL=C
umask 077
trap 'echo "deploy-control failed at line $LINENO" >&2' ERR
[[ $# == 5 || $# == 6 ]] || { echo "Usage: $0 BUILD_ID VERSION-REV MEMBERS_SHA256 KEY OUTPUT [REPLAY_DIR]" >&2; exit 2; }
id=$1 nvr=$2 members=$3 key=$(realpath -e "$4") output=$(realpath -m "$5")
[[ $id =~ ^[1-9][0-9]{6,9}$ && $nvr =~ ^7[.]3[.]8-[1-9][0-9]*$ && $members =~ ^[a-f0-9]{64}$ ]]
[[ ! -e $5 && ! -L $5 ]]
family=senemos-uke-linux-kernel-mainline-unstable
krel=$nvr-unstable
evr=$nvr.fc46
project=mcc45tr/uke-linux-unstable
chroot=fedora-rawhide-aarch64
repo=https://download.copr.fedorainfracloud.org/results/$project
url=$repo/$chroot/$id-$family/
api=https://copr.fedorainfracloud.org/api_3
fingerprint=2204a661ea630a5303500085538797e72a3e4eca
src=$family-$evr.src.rpm
here=$(dirname "$(realpath -e "$0")")
replay=
if [[ $# == 6 ]]; then replay=$(realpath -e "$6"); fi
work=$(mktemp -d "$PWD/.deploy.XXXXXXXX")
trap 'rm -rf -- "$work"' EXIT
cd "$work"
df -Pk . | awk 'NR==2 {exit ($4<5*1024*1024)}'
df -Pi . | awk 'NR==2 && $2>0 {exit ($4<60000)}'
export TMPDIR=$work
mkdir trust root signed
printf '%s  %s\n' 09612473936422a20ac218402142f6e40b903e42f78d6d9bc13c1812db435d50 "$key" | sha256sum -c --strict --quiet -
rpmkeys --dbpath "$work/trust" --import "$key"
rpmq=(rpm --dbpath "$work/trust" -qp)
fetch() {
    if [[ -n $replay ]]; then
        ln -s -- "$replay/$2" "$2"
    else
        curl -qfsSL --proto '=https' --connect-timeout 15 --max-time 300 --max-filesize "$3" -o "$2" "$1"
    fi
}
fetch "$api/build/$id" build-status.json 1000000
fetch "$api/build-chroot/list?build_id=$id" chroot-status.json 1000000
jq -e --argjson id "$id" --arg name "$family" --arg v "$nvr" --arg url "$repo/srpm-builds/$id/$src" '
    .id==$id and .ownername=="mcc45tr" and .projectname=="uke-linux-unstable" and .state=="succeeded"
    and .source_package.name==$name and .source_package.version==$v and .source_package.url==$url
' build-status.json >/dev/null
jq -e --arg url "$url" --arg name "$chroot" '
    [.items[] | select(.name==$name and .result_url==$url and .state=="succeeded")] | length==1
' chroot-status.json >/dev/null
verify_rpm() {
    local name=$1 arch=$2 rpmfile=signed/$1-$evr.$2.rpm
    fetch "$url${rpmfile#signed/}" "$rpmfile" 650000000
    rpmkeys --dbpath "$work/trust" --checksig --verbose "$rpmfile" >signature
    [[ $(grep -Fc "key fingerprint: $fingerprint: OK" signature) == 2 ]]
    grep -Fq 'Payload SHA256 digest: OK' signature
    [[ $("${rpmq[@]}" --qf '%{NAME}-%{VERSION}-%{RELEASE}.%{ARCH}' "$rpmfile") == "$name-$evr.${arch/src/aarch64}" ]]
    if [[ $arch == src ]]; then
        [[ $("${rpmq[@]}" --qf '%{SOURCEPACKAGE}' "$rpmfile") == 1 ]]
        return
    fi
    [[ $("${rpmq[@]}" --qf '%{SOURCERPM}' "$rpmfile") == "$src" ]]
    "${rpmq[@]}" --requires "$rpmfile" >requires
    if grep -Ei 'python|pypy' requires; then exit 1; fi
    "${rpmq[@]}" -l "$rpmfile" >>paths
    rpm2cpio "$rpmfile" | (cd root; cpio -idm --quiet --no-preserve-owner --no-absolute-filenames)
}
verify_rpm "$family" src
"${rpmq[@]}" --qf '[%{FILENAMES}\t%{FILEDIGESTS}\n]' "signed/$src" | sort >members
printf '%s  members\n' "$members" | sha256sum -c --strict -
rpm2cpio "signed/$src" | cpio -idm --quiet --no-preserve-owner --no-absolute-filenames \
    ./senemos-native-profile-7.3.5.tar.xz ./o82-ambient.tar.xz
tar -xJf senemos-native-profile-7.3.5.tar.xz native-profile/tests/kernel-module-signatures-contract.sh
echo 'a59653c438da0af5a2f77191a4d92d5bcc27e3cfa8407b4c27f0a7a61bb0922a  native-profile/tests/kernel-module-signatures-contract.sh' | sha256sum --strict -c -
tar -xJf o82-ambient.tar.xz o82-ambient/retained-modules.txt o82-ambient/retain-modules.sh
verify_rpm "$family" aarch64
verify_rpm "$family-core" aarch64
verify_rpm "$family-singleboot" aarch64
verify_rpm "$family-devel" noarch
bash "$here/check-tree.sh" "$krel"
bash "$here/check-boot.sh" "$krel"
bash native-profile/tests/kernel-module-signatures-contract.sh "$work/root/usr/src/kernels/$krel" \
    "$work/root/usr/lib/modules/$krel" "$work/root/usr/share/senemos/uke/$krel/module-signing.x509"
# Only paths that belong to the installed core, including the exact module set.
(
    cd root
    find "usr/lib/modules/$krel/kernel" "usr/lib/modules/$krel/dtb" "usr/lib/senemos/kernel-updates/$krel" \
        "usr/lib/modules/$krel"/{vmlinuz,modules.builtin,config,System.map,uke-boot-selector} \
        "usr/share/senemos/uke/$krel/module-signing.x509" -type f -print0 |
        sort -z | xargs -0 -r sha256sum
) >inventory
[[ -s inventory ]]
bash "$here/verify-installed" root "$krel" "$work/inventory"
install -m644 inventory "$output"
