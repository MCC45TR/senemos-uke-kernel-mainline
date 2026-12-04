#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Check an offline, privacy-minimized AxionOS bring-up witness.
set -Eeuo pipefail
export LC_ALL=C
evidence_class=physical
if [[ ${1:-} == --fixture ]]; then
    evidence_class=fixture
    shift
fi
if (( $# != 3 )); then
    printf 'Usage: %s [--fixture] VERIFIED_UNIFIED_DIR VERIFIED_AVB_DIR WITNESS_JSON\n' "${0##*/}" >&2
    exit 64
fi
reject() { printf 'AxionOS P3 evidence refused. %s\n' "$1" >&2; exit 1; }
digest() { sha256sum < "$1" | cut -d ' ' -f 1; }

unified_dir=$(realpath -e -- "$1")
avb_dir=$(realpath -e -- "$2")
[[ -f $3 && ! -L $3 && $(stat -c %s -- "$3") -le 16384 ]] || reject 'A bounded witness file is required.'
witness=$(realpath -e -- "$3")
boot=$unified_dir/senemos-uke-unified.boot.img
manifest=$unified_dir/unified-boot-manifest.json
receipt=$avb_dir/avb-receipt.json
here=$(cd -- "$(dirname -- "$0")" && pwd)
lock=$here/../initramfs/android/axion-uke-20261123.json
for artifact in "$boot" "$manifest" "$receipt" "$avb_dir/"{vbmeta.img,vbmeta_system.img,signing-key.avbpubkey,SHA256SUMS}; do
    [[ -f $artifact && ! -L $artifact ]] || reject 'The verified common image set is incomplete.'
done
(
    cd -- "$avb_dir"
    # Use only this producer's fixed files from the preverified receipt inventory.
    awk '
        $2 ~ /^(vbmeta[.]img|vbmeta_system[.]img|avb-receipt[.]json|signing-key[.]avbpubkey)$/ {
            if (++seen[$2] != 1) exit 1
            print
        }
        END { if (length(seen) != 4) exit 1 }
    ' SHA256SUMS | sha256sum --check --strict --status
) || reject 'The AVB receipt inventory does not match.'

boot_sha256=$(digest "$boot")
receipt_sha256=$(digest "$receipt")
child_sha256=$(digest "$avb_dir/vbmeta_system.img")
if ! jq -en --slurpfile locks "$lock" --slurpfile manifests "$manifest" --slurpfile receipts "$receipt" \
    --arg boot "$boot_sha256" --arg child "$child_sha256" --arg evidence_class "$evidence_class" '
    def hash: type == "string" and test("^[a-f0-9]{64}$");
    $locks[0] as $lock | $manifests[0] as $boot_manifest | $receipts[0] as $receipt |
    $receipt.system_companion as $system |
    all($manifests, $receipts; length == 1) and
    ($boot_manifest | .schema_version == 1 and .architecture == "aarch64" and
        (.release_id | test("^[0-9]+[.][0-9]+[.][0-9]+-[1-9][0-9]*-unstable$")) and
        .boot.boot_sha256 == $boot and (.module_inventory_sha256 | hash) and
        (.android_bootstrap | .release_id == $boot_manifest.release_id and
            .profile_id == $lock.profile_id and .ota_sha256 == $lock.ota_sha256 and
            (if has("donor_fstab_sha256") then
                .donor_fstab_sha256 == $lock.files["fstab.qcom"] and
                .fstab_sha256 == $lock.system_chain_fstab_sha256
             else .fstab_sha256 == $lock.files["fstab.qcom"] end) and
            .metadata_encryption == "wrappedkey_v0" and .tee_driver == "qcomtee" and
            .usb_udc == $lock.usb.udc)) and
    ($receipt | .schema_version == 1 and .proof_only == true and .vbmeta_flags == 0 and
        .profile_id == $lock.profile_id and .ota_sha256 == $lock.ota_sha256 and .boot_sha256 == $boot and
        .usb_udc == $lock.usb.udc and .module_inventory_sha256 == $boot_manifest.module_inventory_sha256 and
        all("init_boot.img", "vendor_boot.img", "dtbo.img";
            . as $name | $receipt.fixed_auxiliary[$name] == $lock.files[$name]) and
        all(.logical_images["vendor.img"], .logical_images["odm.img"]; hash) and
        .logical_images["system.img"] == $system.system_sha256) and
    ($system | .release_id == $boot_manifest.release_id and .boot_sha256 == $boot and
        .vbmeta_system_sha256 == $child and all(.system_sha256, .init_sha256; hash)) and
    (if $evidence_class == "physical" then
        ($receipt.metadata_key_init | .delete_all_keys == false and (.vendor_build_prop_sha256 | hash)) and
        ($system.init_rpm | .schema_version == 1 and .init_sha256 == $system.init_sha256 and
            (.nevra | test("^uke-axion-init-[0-9]+[.][0-9]+[.][0-9]+-1[.]fc[0-9]+[.]aarch64$")) and
            .signing_key_fingerprint == "2204a661ea630a5303500085538797e72a3e4eca" and
            all(.rpm_sha256, .platform_manifest_sha256; hash))
    else true end)
' >/dev/null; then
    reject 'The common boot and AVB receipt must match, with the signed source-built init for physical evidence.'
fi
vbmeta_digest=$(avbtool calculate_vbmeta_digest --hash_algorithm sha256 --image "$avb_dir/vbmeta.img")
[[ $vbmeta_digest =~ ^[a-f0-9]{64}$ ]] || reject 'The chained vbmeta digest could not be read.'
release=$(jq -er .release_id "$manifest")
profile=$(jq -er .profile_id "$lock")

if ! jq -se --arg class "$evidence_class" --arg release "$release" --arg profile "$profile" \
    --arg boot "$boot_sha256" --arg receipt "$receipt_sha256" --arg vbmeta "$vbmeta_digest" '
    def valid_state: . == null or . == "stopped" or . == "stopping" or . == "running" or . == "restarting";
    def valid_property: . == null or . == "0" or . == "1";
    length == 1 and (.[0] |
        .evidence_class == $class and
        (if $class == "physical" and (.schema_version == 3 or .schema_version == 4 or .schema_version == 5) then
            keys == ["adb","boot","evidence_class","runtime","schema_version","storage"] and
            (.runtime | keys == ["boot_completed","checkpoint_committed","update_engine","update_verifier"] and
                all(.boot_completed,.checkpoint_committed; valid_property) and
                all(.update_engine,.update_verifier; valid_state))
         else
            keys == ["adb","boot","evidence_class","schema_version","storage"] and
            .schema_version == (if $class == "physical" then 2 else 1 end)
         end) and
        (.boot | (if $class == "physical" then
                      .boot_device == "1d84000.ufshc" and .boot_devices == "soc/1d84000.ufshc" and
                      .boot_control == "android.hardware.boot.IBootControl/default"
                  else
                      true
                  end) and
            ((if $class == "physical" then del(.boot_control,.boot_device,.boot_devices) else . end) |
              keys == ["abi","architecture","avb_receipt_sha256","axion_version","board_compatible",
            "boot_sha256","device","flash_locked","pid1","product_device","profile_id","release_id",
            "selinux","slot_suffix","soc_compatible","soc_id","vbmeta_device_state","vbmeta_digest",
            "verifiedbootstate","veritymode"]) and
            .abi == "arm64-v8a" and .architecture == "aarch64" and .avb_receipt_sha256 == $receipt and
            .axion_version == "2.9-NOESIS-20261123-OFFICIAL-VANILLA-uke" and
            .board_compatible == "xiaomi,uke" and .boot_sha256 == $boot and .device == "uke" and
            .flash_locked == "0" and .pid1 == "init" and .product_device == "uke" and
            .profile_id == $profile and .release_id == $release and .selinux == "Enforcing" and
            (.slot_suffix == "_a" or .slot_suffix == "_b") and
            .soc_compatible == "qcom,sm7675" and .soc_id == 643 and
            .vbmeta_device_state == "unlocked" and .vbmeta_digest == $vbmeta and
            .verifiedbootstate == "orange" and .veritymode == "enforcing"))
' "$witness" >/dev/null; then
    reject 'A matching Uke and SM7675 boot observation is required, including fitted UFS and BootControl for physical evidence.'
fi

if ! jq -e --slurpfile receipts "$receipt" '
    def device_number: type == "string" and test("^[1-9][0-9]{0,7}:(0|[1-9][0-9]{0,7})$");
    ($receipts[0] | has("metadata_key_init")) as $preserve_keys |
    .schema_version as $schema |
    .storage |
    (if $preserve_keys then .ro_crypto_metadata_init_delete_all_keys == "false"
     else has("ro_crypto_metadata_init_delete_all_keys") | not end) and
    (del(.ro_crypto_metadata_init_delete_all_keys) |
        keys == ["binder_services","data","metadata","ro_crypto_metadata_enabled","ro_crypto_state","ro_crypto_type"]) and
    .ro_crypto_metadata_enabled == "true" and .ro_crypto_state == "encrypted" and .ro_crypto_type == "file" and
    (.binder_services | sort == ["android.hardware.security.keymint.IKeyMintDevice/default","vold"]) and
    (if $schema == 5 then
        (.data.device | device_number) and (.metadata.device | device_number) and
        .data.mapper_device == .data.device and .data.device != .metadata.device and
        .data.mapper_target == ("/dev/block/dm-" + (.data.device | split(":")[1]))
     else true end) and
    (.data | (if $schema == 5 then del(.device,.mapper_device,.mapper_target) else . end) |
        keys == ["filesystem","root","source","super_options"] and
        .filesystem == "f2fs" and .root == "/" and .source == "/dev/block/mapper/userdata" and
        (.super_options | type == "array" and length == 2 and sort == ["inlinecrypt","rw"])) and
    (.metadata | (if $schema == 5 then del(.device) else . end) | keys == ["filesystem","root","source"] and
        .filesystem == "f2fs" and .root == "/" and
        (.source == "/dev/block/by-name/metadata" or .source == "/dev/block/bootdevice/by-name/metadata"))
' "$witness" >/dev/null; then
    reject 'The fitted storage evidence must show the encrypted userdata mapper mount, KeyMint, vold and the expected key provisioning policy.'
fi

if ! jq -e --slurpfile receipts "$receipt" '
    def hash: type == "string" and test("^[a-f0-9]{64}$");
    def usb_state: type == "string" and test("^[a-z0-9_,]{1,64}$");
    def reports_adb: (.usb_state | usb_state and (split(",") | index("adb") != null));
    # The Qualcomm Gadget HAL does not publish the legacy init state.
    # The USB exchanges below still prove the bound transport and key handling.
    def valid_usb_gadget:
        .usb_gadget as $gadget |
        "android.hardware.usb.gadget.IUsbGadget/default" as $service |
        ($gadget | keys == ["configfs","service"]) and
        (if $gadget.configfs == "2" then
            $gadget.service == $service and (.usb_state == null or (.usb_state | usb_state))
         else
            $gadget.configfs == "1" and ($gadget.service == null or $gadget.service == $service) and reports_adb
         end);
    def approved:
        keys == ["boot_id_sha256","challenge","key_sha256","response","shell_uid","state","transport","usb_port_sha256"] and
        all(.boot_id_sha256, .key_sha256, .usb_port_sha256; hash) and
        (.challenge | type == "string" and test("^[a-f0-9]{32}$")) and .response == .challenge and
        .shell_uid == 2000 and .state == "device" and .transport == "usb";
    $receipts[0].lab_adb_product as $lab |
    .schema_version as $schema |
    .adb |
    (if $schema >= 4 then valid_usb_gadget else (has("usb_gadget") | not) and reports_adb end) and
    (del(.usb_gadget) | keys == ["approved_after","approved_before","ro_adb_secure","ro_debuggable","ro_secure","unknown","usb_state"]) and
    .ro_adb_secure == "1" and .ro_debuggable == "0" and .ro_secure == "1" and
    (.approved_before | approved) and (.approved_after | approved) and
    .approved_before.challenge != .approved_after.challenge and
    .approved_before.boot_id_sha256 == .approved_after.boot_id_sha256 and
    .approved_before.usb_port_sha256 == .approved_after.usb_port_sha256 and
    .approved_before.key_sha256 == .approved_after.key_sha256 and
    (.approved_before as $approved | .unknown |
        keys == ["key_sha256","shell_result","state","transport","usb_port_sha256"] and
        (.key_sha256 | hash) and .key_sha256 != $approved.key_sha256 and
        .usb_port_sha256 == $approved.usb_port_sha256 and
        .state == "unauthorized" and .shell_result == "device unauthorized" and .transport == "usb") and
    (if $lab == null then true else
        $lab.activation == "keys-only" and $lab.usb_enabled_by_companion == false and
        $lab.owner_public_key_sha256 == .approved_before.key_sha256
    end)
' "$witness" >/dev/null; then
    reject 'USB-only known and unknown host observations on the same boot are required.'
fi

if [[ $evidence_class == fixture ]]; then
    printf 'AxionOS P3 fixture witness validated.\n'
else
    printf 'Supplied physical AxionOS P3 witness validated.\n'
fi
