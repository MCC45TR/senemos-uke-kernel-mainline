#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Prepare vendor and ODM replacements on a PC. Never install or run the RPM.
set -Eeuo pipefail
umask 077
export LC_ALL=C
[[ $# == 5 ]] || {
    echo "Usage: $0 BUILDER_REPOSITORY ROM_MOUNT_TREE SIGNED_TRANSPORT_RPM TRUST_DB NEW_OUTPUT" >&2
    exit 2
}
builder=$(realpath -e -- "$1")
stock=$(realpath -e -- "$2")
rpm=$(realpath -e -- "$3")
trust=$(realpath -e -- "$4")
parent=$(realpath -e -- "$(dirname -- "$5")")
output=$parent/$(basename -- "$5")
[[ -d $builder && -d $stock && -f $rpm && -d $trust && ! -e $output && ! -L $output ]]
for part in vendor odm system system_ext product; do
    [[ -d $stock/$part && ! -L $stock/$part ]]
done
base=$(cd -- "$(dirname -- "$0")" && pwd)
rom=$base/evolutionx-uke-20260821.json
lock=$base/evolutionx-uke-20260821-qtee.json
revision=bc226cfffe94c0876502e95e9ac7cfaebc6c9ac0
digest() { sha256sum < "$1" | cut -d' ' -f1; }
[[ $(digest "$rom") == 738addf429fa5d86d20f17f867cddde241f3c4395a2f1f3d8ee14fb94059afb2 ]]
[[ $(digest "$lock") == 3bdef2234cfe91500880b97b2125649ddd5f798eb7c32878e761fa7c2ed5b5e1 ]]
jq -se 'length==2 and .[0].device=="uke" and .[0].android_api==37 and
    .[0].profile_id==.[1].profile_id and .[0].archive_sha256==.[1].archive_sha256 and
    .[1].policy.mapping_version=="202604" and .[1].transport.transport_version=="0.4.0"' \
    "$rom" "$lock" >/dev/null

work=$(mktemp -d -- "$parent/.uke-tee.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
# Take only the reviewed project helpers from the named Git object.
# The caller's Builder checkout and its product definitions are untouched.
for file in axionos/{stage-uke-qtee-{transport,policy}.sh,uke-2.9-20261123/qtee-gatekeeper.cil} \
        googlebookos/keymint/{stage-qtee-{client,listeners}.sh,mica-202604/qtee.cil}; do
    mkdir -p "$work/${file%/*}"
    git --no-replace-objects -C "$builder" cat-file blob "$revision:src/device/$file" > "$work/$file"
done
helper=$work/axionos
profile=$helper/uke-17
mkdir "$profile"
jq '.transport + {ota_sha256:.archive_sha256}' "$lock" > "$profile/qtee-lock.json"
jq '.policy + {ota_sha256:.archive_sha256}' "$lock" > "$profile/qtee-policy-lock.json"
cat > "$helper/select-uke-profile.sh" <<'PROFILE'
profile=$here/uke-17
identity=.ota_sha256
profile_args=(--android17)
PROFILE
# Match the platform attribute in the listener property setter assertion.
# Keep the listener reader checks and secilc neverallow enforcement.
policy=$helper/stage-uke-qtee-policy.sh
[[ $(grep -Fc 'tee_202504 vendor_tee_listener_prop' "$policy") == 1 ]]
sed -i 's/tee_202504 vendor_tee_listener_prop/tee_202604 vendor_tee_listener_prop/' "$policy"
bash "$helper/stage-uke-qtee-transport.sh" "$stock/vendor" "$rpm" "$trust" "$work/transport"
bash "$policy" "$stock" "$work/policy"
result=$work/result
mkdir "$result"
for item in transport policy; do
    (cd "$work/$item"; sha256sum --strict --quiet -c SHA256SUMS)
    cp -R "$work/$item/vendor" "$result/"
done
cp -R "$work/policy/odm" "$result/"
for service in android.hardware.{security.keymint,gatekeeper}-service-qti; do
    grep -Fxq '    setenv UKE_QTEE_REQUIRE_LISTENERS 1' "$result/vendor/etc/init/$service.rc"
done
jq -n --slurpfile source "$lock" --arg builder "$revision" \
    '{schema_version:1, evidence_class:"product-inputs", builder_revision:$builder,
      profile_id:$source[0].profile_id, archive_sha256:$source[0].archive_sha256,
      transport_version:$source[0].transport.transport_version,
      transport_rpm_sha256:$source[0].transport.transport_rpm_sha256,
      mapping_version:$source[0].policy.mapping_version, requires_listeners:true}' \
    > "$result/qtee-provenance.json"
(
    cd "$result"
    find vendor odm -type f -print0 | sort -z | xargs -0 sha256sum > SHA256SUMS
    sha256sum qtee-provenance.json >> SHA256SUMS
    sha256sum --quiet --strict -c SHA256SUMS
)
mv -nT -- "$result" "$output"
[[ ! -e $result ]]
echo 'Prepared Android 17 QTEE product inputs. Hardware and encrypted storage remain untested.'
