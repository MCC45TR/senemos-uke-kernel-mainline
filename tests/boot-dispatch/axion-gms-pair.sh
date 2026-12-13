#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Offline receipt compatibility only. Fixtures never pass RPM admission.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 1 ]] || { echo "Usage: $0 GMS_LOGICAL_PREVIEW_JSON" >&2; exit 2; }
repo=$(cd -- "$(dirname -- "$0")/../.." && pwd)
preview=$(realpath -e -- "$1")
tmp=$(mktemp -d)
trap 'find "$tmp" -depth -delete' EXIT
cd "$tmp"
jq -en --slurpfile v "$preview" '
    def hash: tostring * 64;
    $v[0] as $d | ($d | {schema_version,profile_id,fastboot_sha256}) as $g |
    "7.3.8-999-unstable" as $r | "599addde0f0edd5b42a998094780975201443e8b63c6f580129620985ec624be" as $child |
    select($d.boot_module_gate_staged==false) |
    {pins:($g+{release_id:$r,core_sha256:(1|hash),srpm_sha256:(2|hash),source644_sha256:(3|hash),
       vbmeta_system_sha256:(4|hash),avbpubkey_sha256:(5|hash),system_prelink_sha256:(6|hash),
       logical_images_sha256:(7|hash),init_rpm_sha256:(8|hash)}),
     image:{evidence:"offline-image-comparison",common_image_sha256:(9|hash),core_sha256:(1|hash),config_sha256:(7|hash),
       srpm_sha256:(2|hash),release:$r,android_boot_sha256:("a"|hash),module_inventory_sha256:("b"|hash)},
     manifest:{release_id:$r,proof_only:true,boot_profile:"systemd-shared-v1",
       boot:{kernel_sha256:(9|hash),boot_sha256:("a"|hash)},module_inventory_sha256:("b"|hash),config_sha256:(7|hash),
       android_bootstrap:($g+{release_id:$r,evidence_class:"prelink",persist_block_readonly:true,
         storage_admission:"uke-separate-fedora-v1",metadata_encryption:"wrappedkey_v0",
         tee_driver:"qcomtee",snapshot_backend:"dm-snapshot",native_hardware_loader:"firmware-readback-v1",
         boot_modules_helper_sha256:("c"|hash),reference_vbmeta_system_sha256:$child,
         vbmeta_system_sha256:(4|hash),usb_udc:$d.usb_udc})},
     system:($g+{stage:"prelink",reference_vbmeta_system_sha256:$child,
       images:{"system.img":{sha256:("d"|hash),verity_root_digest:("e"|hash)}},
       init_rpm:{schema_version:1,nevra:"uke-axion-init-1.0.0-1.fc46.aarch64",
         rpm_sha256:(8|hash),init_sha256:("f"|hash),
         signing_key_fingerprint:"2204a661ea630a5303500085538797e72a3e4eca",
         platform_manifest_sha256:"f76ba83dbc9c235c81c9c75e9d40ebb1707246dca6756889d18c4fb4b46597b0"}}),
     vendor:($d+{boot_module_gate_staged:true,boot_modules:{release_id:$r,boot_sha256:("a"|hash),
         helper_sha256:("c"|hash),vbmeta_system_sha256:(4|hash),ready_property:"vendor.senemos.boot_modules.ready"}})}
' > original
pair() {
    local args=()
    for item in image pins manifest system vendor; do
        jq -e ".$item" "$1" > "$item"
        args+=(--slurpfile "$item" "$item")
    done
    jq -en "${args[@]}" -f "$repo/boot/image/axion-gms-pair.jq"
}
pair original > result
jq -e '(.images|length)==3 and .system_companion.init_sha256==.init_rpm.init_sha256 and
    .system_companion.system_sha256==.images["system.img"].sha256 and
    .system_companion.boot_sha256==.boot_modules.boot_sha256' result >/dev/null
count=0
for change in '.image.srpm_sha256=.image.core_sha256' '.image.common_image_sha256="bad"' \
    '.image.android_boot_sha256=""' \
    '(.image.android_boot_sha256,.manifest.boot.boot_sha256,.vendor.boot_modules.boot_sha256)=""' \
    '(.image.module_inventory_sha256,.manifest.module_inventory_sha256)="0"*64' \
    'del(.image.module_inventory_sha256,.manifest.module_inventory_sha256)' \
    '.manifest.config_sha256=.image.common_image_sha256' \
    'del(.image.config_sha256,.manifest.config_sha256)' \
    '.pins.release_id="7.3.8-33-unstable"' '.pins.avbpubkey_sha256="0"*64' \
    '.system.profile_id="axionos-2.9-20261123-uke"' '.vendor.ota_sha256=.pins.fastboot_sha256' \
    '.system.init_rpm.signing_key_fingerprint="unknown"' '.system.init_rpm.rpm_sha256=.pins.srpm_sha256' \
    '.system.init_rpm.init_sha256="4cad4622a62bc277145c9ec0f770586d00c4c01dd8af5f0fe9c9036a8951ea09"' \
    '.vendor.boot_module_gate_staged=false' '.vendor.boot_modules.vbmeta_system_sha256=.pins.srpm_sha256' \
    '.vendor.boot_modules.helper_sha256=.pins.core_sha256' '.vendor.boot_modules.boot_sha256=.pins.core_sha256' \
    '.vendor.qtee.requires_listeners=false' '.vendor.persist_mount.journal_replay=true' \
    '.vendor.persist_mount.fsck=true' '.vendor.persist_mount.readonly=false' \
    '.vendor.metadata_key_init.delete_all_keys=true' '.vendor.init_rpm=.system.init_rpm' \
    '.vendor.images["system.img"]=.system.images["system.img"]' '.manifest.android_bootstrap.tee_driver="other"' \
    '.manifest.android_bootstrap.persist_block_readonly=false' '.manifest.android_bootstrap.metadata_encryption=""'; do
    jq -e "$change" original > changed
    if pair changed > unexpected; then echo "Accepted invalid metadata $change" >&2; exit 1; fi
    [[ ! -s unexpected ]]
    count=$((count+1))
done
printf 'GMS logical receipt control passed and %d conflicting records were refused.\n' "$count"
