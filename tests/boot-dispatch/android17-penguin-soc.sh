#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Sourced by the full PenguinOS VM test only. Map four virtual partition
# names to existing Uke types. Never write through a product symlink.
penguin_guest_labels() (
    set -Eeuo pipefail
    [[ $soc_guest == 1 && $penguin_full == 1 && -z $factory_super ]]
    [[ $scratch == "$logs"/scratch.???????? && ! -L $scratch ]]
    cd "$scratch"
    [[ -f vendor.img && ! -L vendor.img && ! vendor.img -ef $penguin_images/vendor.img ]]
    [[ $(stat -c%h vendor.img) == 1 ]]
    local size path original p kind label
    size=$(stat -c%s vendor.img)
    path=/etc/selinux/vendor_file_contexts
    original=$penguin_images/vendor$path
    debugfs -R "cat $path" vendor.img 2>/dev/null |cmp - "$original"
    debugfs -R "ea_get -f label $path security.selinux" vendor.img 2>/dev/null
    printf 'u:object_r:vendor_configs_file:s0\0' |cmp - label
    cp "$original" contexts
    chmod 0644 contexts
    if grep -Fq 'virtio_mmio' contexts;then exit 1;fi
    for p in misc userdata metadata 'boot_[ab]';do
        kind=$p
        if [[ $p == 'boot_[ab]' ]];then kind=boot;fi
        label=u:object_r:${kind}_block_device:s0
        awk -v path="/dev/block/platform/soc/1d84000.ufshc/by-name/$p" -v label="$label" \
            '$1==path && $2==label {n++} END{exit n!=1}' "$original"
        printf '/dev/block/platform/soc/a003e00\\.virtio_mmio/by-name/%s %s\n' "$p" "$label" >>contexts
    done
    avbtool erase_footer --image vendor.img
    debugfs -w -f - vendor.img <<DBG
rm $path
write contexts $path
ea_set -f label $path security.selinux
DBG
    debugfs -R "cat $path" vendor.img 2>/dev/null |cmp - contexts
    debugfs -R "ea_get -f observed $path security.selinux" vendor.img 2>/dev/null
    cmp observed label
    e2fsck -fn vendor.img
    # Regenerate the guest tree with FEC. No tablet key or production props.
    avbtool add_hashtree_footer --image vendor.img --partition_name vendor --partition_size "$size" \
        --hash_algorithm sha256 --fec_num_roots 2 --salt "$(sha256sum <vendor.img|cut -d' ' -f1)"
    avbtool verify_image --image vendor.img
    source "$repo/boot/android17/penguin/verity.sh"
    penguin_check_fec vendor.img
    sha256sum contexts vendor.img >"$logs/guest-only.sha256"
)
