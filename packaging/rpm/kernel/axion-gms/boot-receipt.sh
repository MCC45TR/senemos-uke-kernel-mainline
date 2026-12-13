#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Host-side check of the inherited shared boot producer and its actual output.
set -Eeuo pipefail
export LC_ALL=C
umask 077
verify_receipt() {
    jq -se --slurpfile manifest "$2" '
        def digest: type=="string" and test("^[a-f0-9]{64}$") and (test("^0+$")|not);
        select(length==1 and ($manifest|length)==1) |
        $manifest[0] as $m | $m.android_bootstrap as $a |
        $a.evidence_class=="prelink" and $a.release_id==$m.release_id and
        ($m.release_id|test("^[0-9]+[.][0-9]+[.][0-9]+-[1-9][0-9]*-unstable$")) and
        $a.module_inventory_sha256==$m.module_inventory_sha256 and
        $a.module_certificate_sha256==$m.module_certificate_sha256 and
        all($a.module_certificate_sha256,$a.module_inventory_sha256,$a.payload_sha256,
            $a.vbmeta_system_sha256,$m.boot.boot_sha256; digest) and
        .[0]=={schema_version:1,release_id:$m.release_id,boot_sha256:$m.boot.boot_sha256,
            payload_sha256:$a.payload_sha256,vbmeta_system_sha256:$a.vbmeta_system_sha256,
            module_inventory_sha256:$m.module_inventory_sha256,module_certificate_sha256:$m.module_certificate_sha256}
    ' "$1" >/dev/null
}

if [[ ${1:-} == --verify && $# == 3 ]]; then
    verify_receipt "$2" "$3"
    exit 0
fi
[[ ${1:-} == --check-producer && $# == 2 ]] || {
    echo "Usage: $0 --check-producer BUILD_PAYLOAD | --verify RECEIPT MANIFEST" >&2
    exit 2
}
# Extract only the jq program. Never evaluate shell fragments from the recipe.
tmp=$(mktemp -d)
trap 'find "$tmp" -depth -delete' EXIT
awk '
    /^    jq -e --arg release "\$release" --arg image "\$image" / { start++; args=1; next }
    args && /^        --arg module_certificate .*\047$/ { args=0; body=1; next }
    body && /^    \047 "\$android_output\/android-ramdisk.json" > "\$android_output\/senemos-boot.json"$/ {
        end++; body=0; next
    }
    body {print}
    END {if (start!=1 || end!=1 || body || args) exit 1}
' "$2" > "$tmp/producer.jq"
cd "$tmp"
release=1.0.0-1-unstable
printf -v image '%064d' 1
printf -v inventory '%064d' 2
printf -v cert '%064d' 3
jq -n --arg release "$release" --arg image "$image" --arg inventory "$inventory" --arg cert "$cert" '
    {release_id:$release,boot:{boot_sha256:$image},module_inventory_sha256:$inventory,
     module_certificate_sha256:$cert,android_bootstrap:{release_id:$release,evidence_class:"prelink",
     module_inventory_sha256:$inventory,module_certificate_sha256:$cert,
     payload_sha256:("4"*64),vbmeta_system_sha256:("5"*64)}}' > manifest
jq '.android_bootstrap' manifest > prelink
produce() {
    jq -e --arg release "$release" --arg image "$image" --arg module_inventory "$inventory" \
        --arg module_certificate "$cert" -f producer.jq "$1" > receipt
}
produce prelink
verify_receipt receipt manifest
for field in release_id evidence_class module_certificate_sha256 module_inventory_sha256; do
    jq --arg field "$field" '.[$field]="different"' prelink > changed
    if produce changed || [[ -s receipt ]]; then
        echo "Shared producer accepted an inconsistent $field." >&2
        exit 1
    fi
done
