# SPDX-License-Identifier: MIT
# Join only a signed-core helper and the independently admitted GMS system.
def sha: type=="string" and test("^[0-9a-f]{64}$") and (test("^0+$")|not);
def valid_image: (.sha256|sha) and (.verity_root_digest|sha);
def gms: .schema_version==1 and .profile_id=="axionos-2.9-20261208-gms-uke" and
    .fastboot_sha256=="2a521ffc838593889fc4eaa46e4e8a13a17d99402d60461dd308b06006cc116a" and
    (has("ota_sha256")|not);
select(all([$manifest,$system,$vendor,$pins,$image][];length==1)) |
$manifest[0] as $m | $system[0] as $s | $vendor[0] as $v | $pins[0] as $p |
$image[0] as $i | $m.android_bootstrap as $a | $s.init_rpm as $r |
select(($p|gms) and ($s|gms) and ($v|gms) and ($a|gms) and
       ($p.release_id|test("^[0-9]+[.][0-9]+[.][0-9]+-[1-9][0-9]*-unstable$")) and
       ($p|all(.core_sha256,.srpm_sha256,.source644_sha256,.vbmeta_system_sha256,.avbpubkey_sha256,
            .system_prelink_sha256,.logical_images_sha256,.init_rpm_sha256;sha))) |
select($i.evidence=="offline-image-comparison" and
       ($i|all(.common_image_sha256,.android_boot_sha256,.module_inventory_sha256,.config_sha256;sha)) and
       $i.config_sha256==$m.config_sha256 and
       $i.core_sha256==$p.core_sha256 and $i.srpm_sha256==$p.srpm_sha256 and $i.release==$p.release_id and
       $m.release_id==$p.release_id and $m.boot_profile=="systemd-shared-v1" and $m.proof_only==true and
       $m.boot.kernel_sha256==$i.common_image_sha256 and $m.boot.boot_sha256==$i.android_boot_sha256 and
       $m.module_inventory_sha256==$i.module_inventory_sha256 and
       $a.release_id==$p.release_id and $a.evidence_class=="prelink" and $a.persist_block_readonly==true and
       $a.storage_admission=="uke-separate-fedora-v1" and $a.metadata_encryption=="wrappedkey_v0" and
       $a.tee_driver=="qcomtee" and $a.snapshot_backend=="dm-snapshot" and
       $a.native_hardware_loader=="firmware-readback-v1" and ($a.boot_modules_helper_sha256|sha) and
       $a.reference_vbmeta_system_sha256=="599addde0f0edd5b42a998094780975201443e8b63c6f580129620985ec624be" and
       $a.reference_vbmeta_system_sha256==$s.reference_vbmeta_system_sha256 and
       $a.vbmeta_system_sha256==$p.vbmeta_system_sha256 and $a.vbmeta_system_sha256!=$a.reference_vbmeta_system_sha256) |
select($s.stage=="prelink" and ($s.images|keys)==["system.img"] and ($s.images["system.img"]|valid_image) and
       $r.schema_version==1 and $r.nevra=="uke-axion-init-1.0.0-1.fc46.aarch64" and
       $r.platform_manifest_sha256=="f76ba83dbc9c235c81c9c75e9d40ebb1707246dca6756889d18c4fb4b46597b0" and
       $r.rpm_sha256==$p.init_rpm_sha256 and $r.signing_key_fingerprint=="2204a661ea630a5303500085538797e72a3e4eca" and
       ($r.init_sha256|sha) and $r.init_sha256!="4cad4622a62bc277145c9ec0f770586d00c4c01dd8af5f0fe9c9036a8951ea09") |
select(($v|has("init_rpm") or has("system_companion") or has("late_modules")|not) and
       ($v.images|keys)==["odm.img","vendor.img"] and all($v.images[];valid_image) and
       $v.stock_images["vendor.img"]=="dcd04081f694806d3dceed514c7756bc6be2bae7abe0bdcf74a8c7be2b66c18f" and
       $v.stock_images["odm.img"]=="b8dafb283bc4a4b4b7cbbf20e626e550fafc5cd61efbbee899ac5fa56b5c5302" and
       $v.usb_udc==$a.usb_udc and $a.usb_udc=="a600000.ssusb" and
       $v.qtee=={version:"0.4.0",requires_listeners:true} and
       $v.transport_rpm_sha256=="eb91c5fa5de163b739f2caa0284914e6a89bdae10d239e9ed22edbdc64cf9ffd" and
       $v.metadata_key_init.delete_all_keys==false and
       ($v.metadata_key_init.vendor_build_prop_sha256|sha) and
       ($v.persist_mount|.path=="/mnt/vendor/persist" and .readonly==true and
        .journal_replay==false and .fsck==false and (.fstab_sha256|sha)) and
       $v.boot_module_gate_staged==true and $v.boot_modules.release_id==$p.release_id and
       $v.boot_modules.boot_sha256==$i.android_boot_sha256 and
       $v.boot_modules.helper_sha256==$a.boot_modules_helper_sha256 and
       $v.boot_modules.vbmeta_system_sha256==$a.vbmeta_system_sha256 and
       $v.boot_modules.ready_property=="vendor.senemos.boot_modules.ready") |
$v | .images+=$s.images | .init_rpm=$r |
.system_companion={release_id:$p.release_id,boot_sha256:$i.android_boot_sha256,
    system_sha256:$s.images["system.img"].sha256, init_sha256:$r.init_sha256}
