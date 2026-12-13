#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Bind the signed companion and its repository entry to a reviewed source job.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 1 ]]
cd "$1"
sha256sum -c --strict inputs.sha256
id=$(<build-id)
[[ $id =~ ^[1-9][0-9]{6,9}$ && ! -e verified ]]
api=https://copr.fedorainfracloud.org/api_3
repo=https://download.copr.fedorainfracloud.org/results/mcc45tr/uke-linux-unstable
chroot=fedora-rawhide-aarch64
name=senemos-uke-linux-kernel-mainline-unstable-deploy-control
work=$(mktemp -d "$PWD/verify.XXXXXXXX")
trap 'rm -rf -- "$work"' EXIT
cd "$work"
mkdir expected trust src root
rpm2cpio ../worker/*.src.rpm | (cd expected; cpio -idm --quiet --no-absolute-filenames --no-preserve-owner)
read -r kid version members <expected/kernel-input
[[ $version =~ ^7[.]3[.]8-[1-9][0-9]*$ && $kid =~ ^[1-9][0-9]{6,9}$ && $members =~ ^[a-f0-9]{64}$ ]]
krel=$version-unstable
evr=$version.fc46
rpmfile=$name-$evr.noarch.rpm
fetch=(curl -qfsSL --proto '=https' --max-time 45 --max-filesize 4000000)
"${fetch[@]}" "$api/build/$id" >status.json
jq -e --argjson id "$id" --arg name "$name" --arg v "$version" '
    .id==$id and .ownername=="mcc45tr" and .projectname=="uke-linux-unstable" and .state=="succeeded"
    and .source_package.name==$name and .source_package.version==$v' status.json >/dev/null
"${fetch[@]}" "$api/build-chroot/list?build_id=$id" >chroot.json
url=$repo/$chroot/$id-$name/
jq -e --arg url "$url" --arg name "$chroot" '
    [.items[] | select(.name==$name and .result_url==$url and .state=="succeeded")] | length==1
' chroot.json >/dev/null
echo '09612473936422a20ac218402142f6e40b903e42f78d6d9bc13c1812db435d50  expected/project.gpg' | sha256sum -c --strict -
rpmkeys --dbpath "$PWD/trust" --import expected/project.gpg
rpmq=(rpm --dbpath "$PWD/trust" -qp)
for file in "$name-$evr.src.rpm" "$rpmfile"; do
    "${fetch[@]}" "$url$file" -o "$file"
    rpmkeys --dbpath "$PWD/trust" --checksig --verbose "$file" >"$file.signature"
    [[ $(grep -Fc 'key fingerprint: 2204a661ea630a5303500085538797e72a3e4eca: OK' "$file.signature") == 2 ]]
    grep -Fq 'Payload SHA256 digest: OK' "$file.signature"
    [[ $("${rpmq[@]}" --qf '%{NAME}-%{VERSION}-%{RELEASE}' "$file") == "$name-$evr" ]]
    if [[ $file == *.src.rpm ]]; then
        [[ $("${rpmq[@]}" --qf '%{SOURCEPACKAGE}' "$file") == 1 ]]
        dest=src
    else
        [[ $("${rpmq[@]}" --qf '%{ARCH} %{SOURCERPM}' "$file") == "noarch $name-$evr.src.rpm" ]]
        [[ -z $("${rpmq[@]}" --scripts --triggers "$file") ]]
        dest=root
    fi
    rpm2cpio "$file" | (cd "$dest"; cpio -idm --quiet --no-preserve-owner --no-absolute-filenames)
done
diff -qr --no-dereference expected src
dir=usr/libexec/senemos/deploy-control/$krel
cmp "root/$dir/verify" expected/verify-installed
grep -Eq "^[0-9a-f]{64}  usr/lib/modules/$krel/vmlinuz$" "root/$dir/SHA256SUMS"
printf '/%s\n' "$dir" "$dir/SHA256SUMS" "$dir/verify" | cmp - <("${rpmq[@]}" -l "$rpmfile")
"${fetch[@]}" "$repo/$chroot/repodata/repomd.xml" -o repomd.xml
primary="//*[local-name()='data' and @type='primary']"
digest=$(xmllint --nonet --xpath "string($primary/*[local-name()='checksum' and @type='sha256'])" repomd.xml)
href=$(xmllint --nonet --xpath "string($primary/*[local-name()='location']/@href)" repomd.xml)
[[ $digest =~ ^[a-f0-9]{64}$ && $href =~ ^repodata/$digest-primary[.]xml[.](gz|xz|zst)$ ]]
"${fetch[@]}" --max-filesize 30000000 "$repo/$chroot/$href" -o primary
echo "$digest  primary" | sha256sum -c --strict -
case $href in
    *.gz) gzip -dc primary ;;
    *.xz) xz -dc primary ;;
    *.zst) zstd -qdc primary ;;
esac >primary.xml
path="Packages/s/$rpmfile"
match="//*[local-name()='location' and @href='$path']/../*[local-name()='checksum' and @type='sha256']"
checksum=$(xmllint --nonet --xpath "string($match)" primary.xml)
[[ $checksum =~ ^[a-f0-9]{64}$ ]]
echo "$checksum  $rpmfile" | sha256sum --strict -c -
mkdir delivery
mv *.rpm *.signature status.json chroot.json repomd.xml "root/$dir/SHA256SUMS" delivery/
printf '%s%s\n' "$url" "$rpmfile" >delivery/url
mv -T delivery ../verified
printf 'Verified signed deployment control %s for kernel build %s\n' "$id" "$kid"
