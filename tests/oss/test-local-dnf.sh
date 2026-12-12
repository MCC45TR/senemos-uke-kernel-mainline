#!/usr/bin/bash
# SPDX-License-Identifier: MIT
# PC only. Install the signed development pair into a disposable DNF root.
set -euo pipefail
export LC_ALL=C
umask 077
[[ $# == 2 && $(uname -m) == x86_64 && $EUID != 0 ]]
output=$(realpath -e -- "$1")
fingerprint=$(<"$2")
[[ $fingerprint =~ ^[0-9A-F]{40}$ && $(<"$output/kernel.release") == 7.3.8-uke-local ]]
exec 9<"$(dirname "$output")"
flock -sn 9
(( $(df -Pk . | awk 'NR==2 {print $4}') > 25*1024*1024 ))
df -Pi . | awk 'NR==2 && $2>0 && $4<15000 {exit 1}'
work=$(mktemp -d "$PWD/dnf-uke.XXXXXXXX")
trap 'rm -rf --one-file-system -- "$work"' EXIT
cd "$work"
rpms=$output/rpms
(cd "$output"; sha256sum --quiet -c --strict SHA256SUMS)
(cd "$rpms"; sha256sum --quiet -c --strict SHA256SUMS)
revision=$(<"$rpms/REVISION")
[[ $revision =~ ^[1-9][0-9]*$ ]]
grep -Eq "^[0-9a-f]{64}  REVISION$" "$rpms/SHA256SUMS"
pair=("$rpms"/*.rpm)
[[ ${#pair[@]} == 2 && ${pair[0]} == *-local-core-*.aarch64.rpm && ${pair[1]} == *-local-modules-*.aarch64.rpm ]]
mkdir trust root
for file in "${pair[@]}"; do
    if rpmkeys --dbpath "$PWD/trust" --checksig "$file" >untrusted 2>&1; then exit 1; fi
done
rpmkeys --dbpath "$PWD/trust" --import "$rpms/local-rpm-key.asc"
for file in "${pair[@]}"; do
    rpmkeys --dbpath "$PWD/trust" --checksig --verbose "$file" >signature
    grep -Fiq "key fingerprint: $fingerprint: OK" signature
    grep -Fq 'Payload SHA256 digest: OK' signature
    package=(rpm --dbpath "$PWD/trust" -qp "$file")
    [[ $("${package[@]}" --qf "%{VERSION}-%{RELEASE} %{ARCH}") == "7.3.8-$revision.fc46 aarch64" ]]
    [[ -z $("${package[@]}" --scripts --triggers) ]]
    "${package[@]}" -l | awk -v dir=/usr/lib/senemos/development/7.3.8-uke-local '
        $0!=dir && index($0,dir"/")!=1 {exit 1}
        /[.]py[co]?$|\/python|\/libpython/ {exit 1}'
done
echo 'PASS isolated signature and installation path checks'
unshare --user --map-root-user bash -s -- "$rpms" "${pair[@]}" <<'DNF'
set -euo pipefail
root=$PWD/root
mkdir -p "$root/usr/lib/sysimage/rpm"
rpmkeys --dbpath "$root/usr/lib/sysimage/rpm" --import "$1/local-rpm-key.asc"
shift
cmd=(dnf5 --installroot="$root" --releasever=46 --forcearch=aarch64 --cacheonly
     --setopt=localpkg_gpgcheck=1 --no-plugins -y)
if "${cmd[@]}" --setopt=tsflags=test install "$1" >missing 2>&1; then exit 1; fi
grep -q 'local-modules' missing
"${cmd[@]}" --setopt=tsflags=test install "$@"
"${cmd[@]}" install "$@"
rpm --root "$root" -Va
rpm --root "$root" -qa --qf '%{NAME} %{VERSION}-%{RELEASE} %{ARCH}\n' |sort >installed
awk '$1 ~ /-local-(core|modules)$/ && $3=="aarch64" { versions[$2]++; n++ }
    END {if(n!=2 || length(versions)!=1) exit 1}' installed
cat installed
DNF
installed=$PWD/root/usr/lib/senemos/development/7.3.8-uke-local
for f in config Image kernel.release sm7675-xiaomi-uke.dtb System.map Module.symvers signing_key.x509; do
    cmp "$installed/$f" "$output/$f"
done
[[ ! -e root/boot && ! -e root/usr/lib/modules ]]
(
    cd "$installed"
    find kernel -type f -name '*.ko' | LC_ALL=C sort >"$work/list"
    tar --zstd -tf "$output/modules.tar.zst" | sed -n 's,^lib/modules/7.3.8-uke-local/\(kernel/.*[.]ko\)$,\1,p' |
        LC_ALL=C sort | cmp - "$work/list"
    test -s "$work/list"
    tar --zstd -xOf "$output/modules.tar.zst" | sha256sum >"$work/packed"
    tar --zstd -tf "$output/modules.tar.zst" |
        sed -n 's,^lib/modules/7.3.8-uke-local/\(.*[^/]\)$,\1,p' |
        xargs -d '\n' cat -- | sha256sum | cmp - "$work/packed"
)
echo 'PASS offline AArch64 DNF install, dependency refusal and module comparison'
