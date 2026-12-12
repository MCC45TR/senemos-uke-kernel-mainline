#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Inspect one signed core RPM offline. Export metadata only, never modules.
set -Eeuo pipefail
export LC_ALL=C
umask 077
if [[ $# != 5 ]]; then
    echo "Usage: ${0##*/} TRUST_DB CORE_RPM CORE_SHA256 PREPARED_LINUX_TREE NEW_OUTPUT" >&2
    exit 2
fi
trust=$(realpath -e -- "$1")
core=$(realpath -e -- "$2")
tree=$(realpath -e -- "$4")
check=$tree/native-profile/tests/kernel-module-signatures-contract.sh
[[ -d $trust && -f $core && $3 =~ ^[a-f0-9]{64}$ && -x $tree/scripts/extract-module-sig.pl &&
   -s $check && ! -e $5 && ! -L $5 ]]
output=$(realpath -m -- "$5")
tmp=$(mktemp -d -- "$output.tmp.XXXXXXXX")
trap 'find "$tmp" -depth -delete' EXIT
cd "$tmp"
digest() { sha256sum < "$1" | cut -d ' ' -f1; }
cp --reflink=auto -- "$core" core.rpm
[[ $(digest core.rpm) == "$3" ]]
rpmkeys --dbpath "$trust" -Kv core.rpm > signatures
key=2204a661ea630a5303500085538797e72a3e4eca
for part in Header Legacy; do
    grep -Eq "^[[:space:]]+$part OpenPGP .+ signature, key fingerprint: $key: OK$" signatures
done
read -r name arch version revision < <(rpm --dbpath "$trust" -qp --qf '%{NAME} %{ARCH} %{VERSION} %{RELEASE}\n' core.rpm)
[[ $name == senemos-uke-linux-kernel-mainline-unstable-core && $arch == aarch64 &&
   $version =~ ^[0-9]+[.][0-9]+[.][0-9]+$ && $revision =~ ^[1-9][0-9]*[.]fc[0-9]+$ ]]
release=$version-${revision%%.*}-unstable
bundle=usr/share/senemos/uke/$release
root=usr/lib/modules/$release
rpm2cpio core.rpm | cpio -idm --quiet --no-absolute-filenames --no-preserve-owner \
    "./$bundle/module-signing.x509" "./$bundle/unified/"{modules.sha256,unified-boot-manifest.json} \
    "./$root/kernel/*.ko*" "./$root/"{config,modules.dep,modules.builtin}
cert=$bundle/module-signing.x509
manifest=$bundle/unified/unified-boot-manifest.json
inventory=$bundle/unified/modules.sha256
sha=$(digest "$inventory")
key_sha=$(digest "$cert")
jq -se --arg release "$release" --arg sha "$sha" --arg key "$key_sha" '
    length==1 and (.[0] | .schema_version==1 and .architecture=="aarch64" and
    .release_id==$release and .module_inventory_sha256==$sha and .module_certificate_sha256==$key)
' "$manifest" > /dev/null
grep -Fxq CONFIG_MODULE_SIG_FORCE=y "$root/config"
awk 'NF!=2 || length($1)!=64 || $1!~/^[a-f0-9]+$/ ||
    $2!~/^kernel\/([A-Za-z0-9_+-]+\/)*[A-Za-z0-9_+-]+[.]ko[.]zst$/ || seen[$2]++ { exit 1 }
    {print $2} END{if(!NR)exit 1}' "$inventory" | sort > files
(
    cd "$root"
    find kernel -type f | sort | cmp - "$tmp/files"
    [[ -z $(find kernel ! -type f ! -type d -print -quit) ]]
    sha256sum -c --strict --status "$tmp/$inventory"
)
mkdir result
bash "$check" "$tree" "$root" "$cert" > signature-check
count=$(wc -l < files)
grep -Eq "^Verified $count module signatures([; ]|$)" signature-check
awk '
    NR==FNR {hash[$2]=$1; next}
    {
        if (!sub(/:$/, "", $1) || !($1 in hash) || seen[$1]++) exit 1
        printf "%s\t%s", $1, hash[$1]
        for(i=2;i<=NF;i++){
            if(!($i in hash) || $1==$i || edge[$1,$i]++) exit 1
            printf "\t%s",$i
        }
        print ""
    }
    END {if(length(hash)!=length(seen)) exit 1}
' "$inventory" "$root/modules.dep" | sort > result/modules.tsv
sort "$root/modules.builtin" > result/builtin.txt
jq -n --arg release "$release" --arg core "$3" --arg sha "$sha" --arg cert "$key_sha" \
    --argjson count "$count" --arg tsv "$(digest result/modules.tsv)" --arg builtins "$(digest result/builtin.txt)" \
    --arg checker "$(digest "$check")" --arg parser "$(digest "$tree/scripts/extract-module-sig.pl")" \
    '{schema_version:1,scope:"offline-core-module-signatures",release_id:$release,core_sha256:$core,
      module_inventory_sha256:$sha,module_certificate_sha256:$cert,verified_modules:$count,
      modules_tsv_sha256:$tsv,builtin_txt_sha256:$builtins,signature_check_sha256:$checker,
      signature_extractor_sha256:$parser}' > result/audit.json
mv -T --no-clobber -- result "$output"
[[ ! -e result ]]
