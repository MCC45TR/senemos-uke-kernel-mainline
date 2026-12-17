#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Sourced by the Android init guest tests inside a disposable tmpfs.
[[ ${BASH_SOURCE[0]} != "$0" && $PWD == /dev/shm/uke-init-vm.* && $PWD == "$work" ]] || exit 2

system_root() {
    avbtool print_partition_digests --image "$1" --json |
        jq -er '[.partitions[] | select(.name=="system") | .digest] | select(length==1) | .[0]'
}

if [[ -n $minigbm ]]; then source "$repo/tests/boot-dispatch/android17-minigbm-vm.sh"; fi

# Only the disposable VM disk gets this translation. Preserve the
# vendor policy and its misc type. Never supply a physical device here.
bootctl_payload() {
    local sum perm label path
    install -d -m751 vendor.fs/bin vendor.fs/bin/hw
    printf '%s\n' 'vendor_file /bin' 'vendor_file /bin/hw' 'vendor_file /lib64' \
        'vendor_configs_file /etc/init' 'vendor_configs_file /etc/init/vm-storage.rc' >> vendor.labels
    while read -r sum perm label path; do
        [[ $path =~ ^vendor/(lib64|bin/hw|etc/init)/[a-zA-Z0-9_@+.-]+$ ]]
        [[ $path != */.. && $path != */. && $label =~ ^[a-z0-9_]+$ && $perm =~ ^0(644|755)$ ]]
        check "$inputs/bootctl/$path" "$sum"
        install -Dm"$perm" "$inputs/bootctl/$path" "vendor.fs/${path#*/}"
        check "vendor.fs/${path#*/}" "$sum"
        echo "$label /${path#*/}" >> vendor.labels
    done < "$repo/tests/boot-dispatch/android17-vm-bootctl.tsv"
}

bootctl_files() {
    bootctl_payload
    if [[ -n $tee_overlay ]]; then tee_vendor_files; fi
    printf '%s\n' 'on early-init' '    symlink /dev/block/platform/${ro.boot.boot_devices} /dev/block/bootdevice' \
        > vendor.fs/etc/init/vm-storage.rc
    chmod 0644 vendor.fs/etc/init/vm-storage.rc
    if (( ufs_test )); then
        # Only these two virtual disks exist. They use the Uke GPT type.
        printf '\n%s\n' '/dev/block/sda u:object_r:vendor_gpt_block_device:s0' \
            '/dev/block/sdb u:object_r:vendor_gpt_block_device:s0' \
            '/dev/block/by-name/misc u:object_r:misc_block_device:s0' \
            '/dev/block/by-name/boot_[ab] u:object_r:boot_block_device:s0' >> vendor.fs/etc/selinux/vendor_file_contexts
        if (( data_test )); then
            printf '%s\n' '/dev/block/by-name/userdata u:object_r:userdata_block_device:s0' \
                '/dev/block/by-name/metadata u:object_r:metadata_block_device:s0' >> vendor.fs/etc/selinux/vendor_file_contexts
            {
                printf '%s\n' 'on late-fs' '    wait_for_prop hwservicemanager.ready true'
                if [[ $graphics_test == 1 && -n $tee_overlay ]]; then
                    # Read back the path from vendor init only in this VM.
                    echo '    copy /sys/module/firmware_class/parameters/path /dev/kmsg'
                fi
                echo '    mount_all /vendor/etc/fstab.qcom --late'
            } >> vendor.fs/etc/init/vm-storage.rc
        fi
        return
    fi
    [[ $controller =~ ^[a-f0-9]+\.virtio_mmio$ ]]
    printf '\n/dev/block/platform/%s\\.virtio_mmio/by-name/misc u:object_r:misc_block_device:s0\n' \
        "${controller%%.*}" >> vendor.fs/etc/selinux/vendor_file_contexts
}

tee_vendor_files() {
    local sum perm label source path file
    echo 'vendor_hal_file /lib64/hw' >> vendor.labels
    while read -r sum perm label source path; do
        [[ $path =~ ^vendor/(lib64(/hw)?|bin(/hw)?|etc(/init|/selinux)?)/[a-zA-Z0-9_@+.-]+$ ]]
        [[ $path != */.. && $path != */. && $label =~ ^[a-z0-9_]+$ && $perm =~ ^0(644|755)$ ]]
        case $source in
            stock) file=$inputs/qtee/$path;;
            overlay) file=$tee_overlay/$path;;
            *) return 1;;
        esac
        if [[ ${1:-} == --penguin && $path == vendor/etc/selinux/vendor_sepolicy.cil ]];then
            continue
        fi
        if [[ $graphics_test == 1 && $path == vendor/etc/selinux/vendor_sepolicy.cil ]]; then
            sum=541162b8fc06fb117fd3eea8bbb2a47de09ea8eccafc2f51cade15eac112b205
        fi
        check "$file" "$sum"
        install -Dm"$perm" "$file" "vendor.fs/${path#*/}"
        check "vendor.fs/${path#*/}" "$sum"
        echo "$label /${path#*/}" >> vendor.labels
    done < "$repo/tests/boot-dispatch/android17-vm-qtee.tsv"
}

display_firmware() {
    local path sum product=${1:-$tee_overlay}
    local fw=$product/vendor/firmware
    local context=$product/vendor/etc/selinux/vendor_file_contexts
    for path in /firmware /firmware/qcom /firmware/qcom/uke /firmware/qcom/uke/touch \
                /firmware/qcom/uke/touch/csot /firmware/qcom/uke/touch/tm; do
        install -dm755 "vendor.fs$path"
        echo "vendor_firmware_file $path" >> vendor.labels
    done
    while read -r sum path; do
        check "$fw/$path" "$sum"
        [[ $(matchpathcon -n -f "$context" "/vendor/firmware/$path") == u:object_r:vendor_uke_display_fw:s0 ]]
        install -m644 "$fw/$path" "vendor.fs/firmware/$path"
        check "vendor.fs/firmware/$path" "$sum"
        echo "vendor_uke_display_fw /firmware/$path" >> vendor.labels
    done < "$android/uke-android17-display.sha256"
    if [[ $# == 0 ]];then
        cmp "$tee_overlay/vendor/etc/init/uke-android17-display.rc" "$android/uke-android17-display.rc"
    fi
}

graphics_files() {
    local part=$1 sum perm label path dest
    case $part in
        vendor)
            if [[ -n $tee_overlay ]]; then display_firmware
            else echo 'vendor_hal_file /lib64/hw' >> vendor.labels; fi
            install -m644 "$android/uke-android17-display.rc" vendor.fs/etc/init/
            echo 'vendor_configs_file /etc/init/uke-android17-display.rc' >> vendor.labels;;
        odm) echo 'vendor_file /lib64' >> odm.labels;;
        *) return 0;;
    esac
    while read -r sum perm label path; do
        [[ $path == "$part/"* ]] || continue
        [[ $path == vendor/bin/vndservicemanager || $path == vendor/bin/toolbox ||
           $path =~ ^(vendor|odm)/(lib64(/hw)?|bin/hw|etc/init)/[a-zA-Z0-9_@+.-]+$ ]]
        [[ $path != */.. && $path != */. && $label =~ ^[a-z0-9_]+$ && $perm =~ ^0(644|755)$ ]]
        dest=$part.fs/${path#*/}
        check "$inputs/graphics/$path" "$sum"
        if [[ -e $dest ]]; then
            # Five VNDK libraries are common to QTEE and graphics.
            [[ -n $tee_overlay && $path == vendor/lib64/* && $perm == 0644 ]]
            check "$dest" "$sum"
            grep -Fxq "$label /${path#*/}" vendor.labels
            continue
        fi
        install -Dm"$perm" "$inputs/graphics/$path" "$dest"
        check "$dest" "$sum"
        echo "$label /${path#*/}" >> "$part.labels"
    done < "$repo/tests/boot-dispatch/android17-vm-graphics.tsv"
}

hardware_manager_files() {
    local src=$inputs/hardware/system_ext
    local binary=bin/hwservicemanager rc=etc/init/hwservicemanager.rc
    local executable=ad01a0f9ce1ea2b6972e5f9e2988ee81025114b154a163a1a6d1dc650ca250c7
    local config=fec3f3312b7cb0f5c22438b62cca189964878874f8aabd47396ae1f4faf8c4f9
    check "$src/$binary" "$executable"
    check "$src/$rc" "$config"
    install -d -m751 system_ext.fs/bin
    install -m755 "$src/$binary" "system_ext.fs/$binary"
    install -m644 "$src/$rc" "system_ext.fs/$rc"
    check "system_ext.fs/$binary" "$executable"
    check "system_ext.fs/$rc" "$config"
    printf '%s\n' 'system_file /bin' "hwservicemanager_exec /$binary" "system_file /$rc" >> system_ext.labels
}

policy_files() {
    local part=$1 sum label path root=system_file etc=system_file
    case $part in
        vendor_dlkm)
            if (( graphics_test )); then local_display_modules; fi
            return;;
        vendor|odm) root=vendor_file; etc=vendor_configs_file;;
        product|system_ext) ;;
        *) return 0;;
    esac
    printf '%s %s\n' "$root" / "$etc" /etc "$etc" /etc/selinux > "$part.labels"
    if [[ $part == vendor ]]; then echo "$etc /etc/fstab.qcom" >> "$part.labels"; fi
    while read -r sum label path; do
        [[ $path == "$part/"* ]] || continue
        [[ $path =~ ^[a-z_]+/etc/selinux/[a-z][a-z0-9_.]+$ && $label =~ ^[a-z_]+$ ]]
        check "$inputs/policy/$path" "$sum"
        install -Dm644 "$inputs/policy/$path" "$part.fs/${path#*/}"
        check "$part.fs/${path#*/}" "$sum"
        echo "$label /${path#*/}" >> "$part.labels"
    done < "$repo/tests/boot-dispatch/android17-vm-policy.tsv"
    if [[ -n $tee_overlay && ( $part == vendor || $part == odm ) ]]; then
        if [[ $part == vendor ]]; then
            path=etc/selinux/vendor_file_contexts
            sum=6fc4b08c223f4d8dfaab36d2aec83ace08cb8657ea344f8698ebed2962a674c2
            if (( graphics_test )); then sum=bd76a495135bc7cd989afd0c0da2588ba18d5213e21761031c232d727a54d2a4; fi
        else
            path=etc/selinux/precompiled_sepolicy
            sum=096dc0dc2138b3638d0b42dbaed4fd1bcfb825c43df3a2b8ebb10e6340d8fed5
            if (( graphics_test )); then sum=80cb63c491dfeb96ab3d75bdf72f2945b38cc9ad1eadbd1bd1b37130f7cd5f2c; fi
        fi
        check "$tee_overlay/$part/$path" "$sum"
        install -m644 "$tee_overlay/$part/$path" "$part.fs/$path"
        check "$part.fs/$path" "$sum"
    fi
    if [[ $mode == --services ]]; then
        local perm
        while read -r sum perm label path; do
            [[ $path == "$part/"* ]] || continue
            [[ $path =~ ^[a-z_]+/(etc/(vintf/(manifest/)?|selinux/)?)?[a-zA-Z0-9_@+.-]+$ ]]
            [[ $path != */.. && $path != */. && $label =~ ^[a-z0-9_]+$ && $perm =~ ^06(44|00)$ ]]
            check "$inputs/services/$path" "$sum"
            if [[ -n $minigbm ]]; then
                if (( composer_test )) && [[ $path == vendor/etc/vintf/manifest/vendor.qti.hardware.display.composer-service.xml ]]; then
                    continue
                fi
                case $path in
                    vendor/etc/vintf/manifest/vendor.qti.hardware.display.allocator-service.xml|\
                    vendor/etc/vintf/manifest/android.hardware.graphics.mapper-impl-qti-display.xml) continue ;;
                esac
            fi
            install -Dm"$perm" "$inputs/services/$path" "$part.fs/${path#*/}"
            check "$part.fs/${path#*/}" "$sum"
            echo "$label /${path#*/}" >> "$part.labels"
        done < "$repo/tests/boot-dispatch/android17-vm-services.tsv"
        for path in /etc/vintf /etc/vintf/manifest; do
            if [[ -d $part.fs$path ]]; then echo "$etc $path" >> "$part.labels"; fi
        done
        if [[ $part == system_ext && $bootctl_test == 1 ]]; then
            install -d -m755 system_ext.fs/etc/init
            printf '%s\n' 'on late-fs' '    exec - system system -- /system/bin/vdc checkpoint needsCheckpoint' \
                > system_ext.fs/etc/init/checkpoint.rc
            if (( graphics_test )); then
                # The disposable guest has no unlocked data volume. Probe
                # these three stock services separately from a normal boot.
                printf '%s\n' '    start vendor.qti.hardware.display.allocator' \
                    '    start vendor.qti.hardware.display.composer' \
                    '    start surfaceflinger' >> system_ext.fs/etc/init/checkpoint.rc
            fi
            chmod 0644 system_ext.fs/etc/init/checkpoint.rc
            printf '%s\n' 'system_file /etc/init' 'system_file /etc/init/checkpoint.rc' >> system_ext.labels
            if (( data_test )); then hardware_manager_files; fi
        fi
        if [[ $part == vendor && $bootctl_test == 1 ]]; then bootctl_files; fi
        if (( graphics_test )); then graphics_files "$part"; fi
        if [[ -n $minigbm ]]; then minigbm_files "$part"; fi
    fi
}

# Apply the image's original label to each fixture inode before hashing
# the filesystem. Fedora xattrs must never leak into the Android guest.
label_fixture() {
    local part=$1 label path gid mode
    [[ -f $part.labels ]] || return 0
    while read -r label path; do
        gid=0
        mode=0644
        if [[ -d $part.fs$path ]]; then
            mode=0755
            if [[ $part == vendor ]]; then gid=2000; fi
            if [[ $path == /bin || $path == /bin/hw ]]; then mode=0751; gid=2000; fi
        elif [[ $path == /bin/hw/* || $path == /bin/hwservicemanager || $path == /bin/qseecomd ||
                $path == /bin/uke-allocator-client || $path == /bin/uke-composer-client ||
                $path == /bin/sh || $path == /bin/vendor_modprobe.sh ||
                $path == /bin/vndservicemanager || $path == /bin/toolbox ]]; then
            mode=0755
            gid=2000
        elif [[ $path == */build.prop ]]; then
            mode=0600
        fi
        debugfs -w -R "set_inode_field $path uid 0" "$part.img" 2>>debugfs.log
        debugfs -w -R "set_inode_field $path gid $gid" "$part.img" 2>>debugfs.log
        debugfs -R "stat $path" "$part.img" 2>>debugfs.log > inode
        grep -Eq "Mode: +$mode " inode
        grep -Eq "^User: +0 +Group: +$gid " inode
        printf 'u:object_r:%s:s0\0' "$label" > context
        debugfs -w -R "ea_set -f context $path security.selinux" "$part.img" 2>>debugfs.log
        debugfs -R "ea_get -f observed $path security.selinux" "$part.img" 2>>debugfs.log
        cmp context observed
        unlink observed
        if [[ $label == vendor_uke_display_fw ]]; then
            debugfs -R "cat $path" "$part.img" 2>>debugfs.log | cmp - "$part.fs$path"
        fi
    done < "$part.labels"
}

check_policy_pair() {
    local part policy=odm.fs/etc/selinux/precompiled_sepolicy
    debugfs -R 'cat /system/etc/selinux/plat_sepolicy_and_mapping.sha256' system.img 2>>debugfs.log |
        cmp - "$policy.plat_sepolicy_and_mapping.sha256"
    for part in product system_ext; do
        cmp "$part.fs/etc/selinux/${part}_sepolicy_and_mapping.sha256" "$policy.${part}_sepolicy_and_mapping.sha256"
    done
}

source "$repo/boot/image/avb-structure.sh"

make_vm_chain() {
    local part key size slot=${2:-a} group=
    local -a child=() root=() lp=()
    if [[ $slot == b ]]; then
        [[ $1 == --penguin-framework && $mode == --signed && $super_mb == 10752 ]]
        # Retain the pinned SM8635 group limit on the larger Uke device.
        group=:xiaomi_dynamic_partitions_b
        lp+=(-g xiaomi_dynamic_partitions_b:8317304832 -g xiaomi_dynamic_partitions_a:8317304832)
    else
        [[ $slot == a ]]
    fi
    if [[ -n ${factory_avb:-} ]]; then
        [[ ${1:-} == --penguin-framework && $mode == --signed && -n $factory_super ]]
        source "$repo/boot/android17/penguin/factory-chain.sh"
        cp "$factory_recovery" recovery.img
        penguin_factory_chain "$factory_avb" "$factory_pin" "$factory_root" "$slot" "$geometry" recovery.img
        grep -Fxq "$(sha256sum <"$factory_super/super.img"|cut -d' ' -f1)  super.img" request.txt
        for part in boot init_boot vendor_boot dtbo;do
            grep -Fxq "$(sha256sum "$part.img")" request.txt
        done
        cp receipt "$logs/factory-avb.sha256"
    else
        for key in root child; do
            local bits=2048
            if [[ $key == root ]]; then bits=4096; fi
            openssl genpkey -algorithm RSA -pkeyopt rsa_keygen_bits:"$bits" -out "$key.pem" 2>keygen.log
        done
        avbtool extract_public_key --key child.pem --output child.avbpubkey
    fi
    for part in "${logical[@]}"; do
        if [[ ${1:-} == --penguin-framework && $mode == --signed &&
              ( $part =~ ^(system|system_ext|product)$ ||
                ( ${penguin_full:-0} == 1 && $part =~ ^(vendor|odm)$ ) ) ]];then
            [[ -L $part.img && -f $part.img && $(readlink "$part.img") == "$scratch/$part.img" ]]
        elif [[ $part == system && $mode != --signed ]]; then
            check "$inputs/logical/system.img" "$(jq -er .logical_partitions.system "$profile")"
            cp -- "$inputs/logical/system.img" system.img
            check system.img "$(jq -er .logical_partitions.system "$profile")"
        else
            mkdir "$part.fs"
            if [[ $part == system ]]; then
                mkdir system.fs/{dev,proc,sys,metadata,mnt,first_stage_ramdisk,debug_ramdisk,second_stage_resources}
                mkdir system.fs/{system,system_ext,system_dlkm,vendor,vendor_dlkm,product,odm}
            elif [[ $part == vendor ]]; then
                install -Dm644 early/first_stage_ramdisk/fstab.qcom vendor.fs/etc/fstab.qcom
            fi
            if [[ $mode == --policy || $mode == --services ]]; then policy_files "$part"; fi
            if [[ ${1:-} == --penguin-framework ]];then penguin_policy_files "$part";fi
            local fs_mb=12
            if [[ ${1:-} == --penguin-framework && $part == vendor && -n $services ]]; then fs_mb=24; fi
            if [[ $part == vendor && -n $minigbm ]]; then fs_mb=24; fi
            if [[ $part == vendor && -n $tee_overlay ]]; then fs_mb=24; fi
            if [[ $part == vendor && $graphics_test == 1 ]]; then fs_mb=24; fi
            if [[ $part == vendor && $graphics_test == 1 && -n $tee_overlay ]]; then fs_mb=48; fi
            if [[ ${1:-} == --penguin-framework && $part == vendor && -n ${graphics_out:-} ]];then fs_mb=96;fi
            if [[ ${1:-} == --penguin-framework && ( $part == system_dlkm || $part == vendor_dlkm ) ]];then
                local pack=dlkm
                local -a flags=()
                if [[ $part == system_dlkm ]];then pack=system-dlkm;flags=(--system);fi
                bash "$repo/boot/android17/penguin/vendor-dlkm.sh" "${flags[@]}" "$dev" "$modules" "$penguin_images" "$pack"
                cp -r "$pack" "$logs/"
                source "$repo/boot/android17/penguin/verity.sh"
                penguin_dlkm_footer "$part" "$pack/$part.img"
                avbtool info_image --image "$part.img" >"$logs/$part.info"
            else
                truncate -s "${fs_mb}M" "$part.img"
                mkfs.ext4 -qF -b 4096 -E no_copy_xattrs -d "$part.fs" "$part.img"
                if [[ $mode == --policy || $mode == --services || ${1:-} == --penguin-framework ]]; then label_fixture "$part"; fi
                if [[ ${1:-} == --penguin-framework && $part == vendor && -n ${vendor_shell:-} ]];then
                    bash "$repo/boot/android17/penguin/display-firmware.sh" image "$part.img"
                fi
                avbtool add_hashtree_footer --image "$part.img" --partition_name "$part" \
                    --partition_size "$(((fs_mb+4)*1048576))" --hash_algorithm sha256 --do_not_generate_fec
            fi
        fi
        case $part in
            system|system_ext|product) child+=(--include_descriptors_from_image "$part.img");;
            *) root+=(--include_descriptors_from_image "$part.img");;
        esac
        size=$(stat -Lc%s "$part.img")
        if [[ $slot == b ]]; then
            lp+=(-p "${part}_a:readonly:0:xiaomi_dynamic_partitions_a")
        fi
        lp+=(-p "${part}_$slot:readonly:$size$group" -i "${part}_$slot=$part.img")
    done
    if [[ $mode == --policy || $mode == --services ]]; then check_policy_pair; fi
    if [[ ${1:-} == --penguin-framework && ${boot_chain:-0} == 1 ]];then
        root+=(--include_descriptors_from_image leaves/boot-descriptors.img)
    fi
    local -a root_key=() child_key=()
    if [[ -z ${factory_avb:-} ]]; then
        avbtool make_vbmeta_image --key child.pem --algorithm SHA256_RSA2048 \
            "${child[@]}" --output vbmeta_system.img
        avbtool make_vbmeta_image --key root.pem --algorithm SHA256_RSA4096 \
            --chain_partition vbmeta_system:1:child.avbpubkey "${root[@]}" --output vbmeta.img
        root_key=(--key root.pem)
        child_key=(--key child.pem)
    fi
    "$inspector" --check-android-avb-policy vbmeta.img vbmeta_system.img
    avbtool verify_image --image vbmeta.img "${root_key[@]}" \
        --expected_chain_partition vbmeta_system:1:child.avbpubkey
    avbtool verify_image --image vbmeta_system.img "${child_key[@]}"
    if [[ -z ${factory_avb:-} ]];then unlink root.pem;unlink child.pem;fi
    if [[ $mode != --signed ]]; then
        check "$inputs/vbmeta_system.img" "$(jq -er '.files["vbmeta_system.img"]' "$profile")"
        expected_root=$(system_root "$inputs/vbmeta_system.img")
        [[ $expected_root =~ ^[0-9a-f]{64}$ && $(system_root vbmeta_system.img) == "$expected_root" ]]
    fi
    vm_digest=$(avbtool calculate_vbmeta_digest --image vbmeta.img --hash_algorithm sha256)
    uke_avb_structure vbmeta.img >handoff.avb
    uke_avb_structure vbmeta_system.img >>handoff.avb
    [[ $vm_digest =~ ^[0-9a-f]{64}$ && $(sha256sum <handoff.avb | cut -d' ' -f1) == "$vm_digest" ]]
    vm_size=$(stat -c%s handoff.avb)
    cp vbmeta.img root.avb
    cp vbmeta_system.img child.avb
    if [[ ${1:-} == --penguin-framework && -n ${factory_super:-} ]];then
        local read_slot=0
        if [[ $slot == b ]];then read_slot=1;fi
        (cd "$factory_super";sha256sum --strict --quiet -c SHA256SUMS)
        [[ -L super.test && $(readlink super.test) == "$scratch/super.test" ]]
        (ulimit -f 11010048; simg2img "$factory_super/super.img" "$scratch/super.test")
        [[ $(stat -Lc%s super.test) == 11274289152 ]]
        mkdir "$scratch/readback"
        lpunpack --slot="$read_slot" super.test "$scratch/readback"
        for part in "${logical[@]}";do
            cmp "$part.img" "$scratch/readback/${part}_$slot.img"
        done
        sha256sum "$factory_super/super.img" >"$logs/factory.sha256"
    else
        lpmake -F --virtual-ab -d "$((super_mb*1048576))" -m 65536 -s 3 "${lp[@]}" -o super.test
    fi
    for part in "${logical[@]}"; do unlink "$part.img"; done
}

vm_avb_args() {
    local expected=$vm_digest
    if [[ $1 == mismatch ]]; then
        if [[ ${expected:0:1} == 0 ]]; then expected=1${expected:1}; else expected=0${expected:1}; fi
    fi
    cat >> args <<CONFIG
androidboot.vbmeta.hash_alg = "sha256"
androidboot.vbmeta.size = "$vm_size"
androidboot.vbmeta.digest = "$expected"
CONFIG
    : > cmdline
    local -a inspect=("$inspector" --check-android-avb-handoff root.avb child.avb cmdline args)
    if [[ $1 == mismatch ]]; then
        if "${inspect[@]}" 2>error; then return 1; fi
        grep -Fq 'Android vbmeta differs from the running boot handoff' error
    else
        "${inspect[@]}"
    fi
}

# AIDL registration and a zero vdc status can coexist with a failed
# slot query. Compare the checkpoint decision before preparation.
check_vm_bootctl() {
    grep -Eq "init: .*started service 'vendor.boot-qti' has pid [1-9]" normalized
    grep -Fq 'hal_bootctl_default:s0) Found android.hardware.boot.IBootControl/default' normalized
    grep -Fq 'android.hardware.boot-service.qti: IBootControl AIDL service running' normalized
    if (( !data_test )); then grep -Eq 'vdc checkpoint prepareCheckpoint.*exited with status 0 ' normalized; fi
    if grep -Eq "Service 'vendor.boot-qti' .* (received|exited)|avc: +denied.*hal_bootctl_default|Could not read merge status|commitChanges" normalized; then
        return 1
    fi
    if (( ufs_test )); then
        grep -Eq 'vdc checkpoint needsCheckpoint.*exited with status 1 ' normalized
        if grep -Eq 'IsSlotMarkedSuccessful.*failed|gpt-utils: .*Failed|bootcontrolhal: .*Failed to get disk info' normalized; then return 1; fi
        echo 'ufs: vold requested a checkpoint on the pending virtual slot.'
        if (( data_test )); then check_vm_data; fi
        return
    fi
    grep -Fq 'gpt_get_header: Failed to open /dev/block/mmcblk0' normalized
    grep -Fq 'vold: IsSlotMarkedSuccessful(0) failed' normalized
    if [[ ${1:-} == --mount-all ]];then
        # The framework guest calls vdc directly inside mount_all. Only
        # the separate init exec in the system_ext fixture logs an exit.
        grep -Fq 'init: Calling: /system/bin/vdc checkpoint needsCheckpoint' normalized
        echo 'bootctl: AIDL started, virtio slot query failed. No A/B acceptance.'
        return
    fi
    grep -Eq 'vdc checkpoint needsCheckpoint.*exited with status 0 ' normalized
    echo 'bootctl: AIDL started, virtual slot query failed as expected despite vdc status 0. No A/B acceptance.'
}

# A manifest lookup comes before registration. Check the calling domain
# and PID without treating this early probe as a usable display.
check_vm_graphics() {
    local service pid allocator loader composer
    local -A seen=()
    for service in vndservicemanager vendor.uke-display-modules vendor.qti.hardware.display.allocator \
            vendor.qti.hardware.display.composer surfaceflinger; do
        pid=$(grep -F "started service '$service' has pid " normalized | awk '{print $NF}') || return 1
        [[ $pid =~ ^[1-9][0-9]*$ && ! -v seen[$pid] ]] || return 1
        seen[$pid]=1
        case $service in
            vendor.uke-display-modules) loader=$pid; continue;;
            *.allocator) allocator=$pid;;
            *.composer) composer=$pid;;
        esac
        if grep -Fq "Service '$service' (pid $pid)" normalized; then return 1; fi
    done
    # A successful init exec_start alone says nothing about modprobe's exit.
    # Require the signed load order between its own start and completion.
    local name=vendor.uke-display-modules
    awk -v start="SVC_EXEC service '$name' pid $loader " \
        -v finish="Service '$name' (pid $loader) exited with status 0 waiting" '
        /vndservicemanager: Starting sm instance on \/dev\/vndbinder$/ { manager++ }
        index($0,start) {
            if (state || !index($0,"context u:r:vendor_modprobe:s0")) exit 1
            state=1
        }
        /modprobe: Loaded kernel module / {
            if (state!=1 || !sub(/^.*modprobe: Loaded kernel module \/vendor_dlkm\/lib\/modules\/uke-display\//,"")) exit 1
            print
        }
        index($0,finish) { if (state!=1) exit 1; state=2 }
        /init: .*started service .*vendor[.]qti[.]hardware[.]display[.](allocator|composer).* has pid / {
            if (state!=2 || manager!=1) exit 1
            started++
        }
        END { if (state!=2 || manager!=1 || started!=2) exit 1 }
    ' normalized > display.loaded || return 1
    sed 's/\.zst$//' "$android/uke-android17-display.modules" | cmp - display.loaded || return 1
    if grep -Eq 'firmware_class/parameters/path.*failed|avc: +denied.*(vendor_uke_display_fw|firmware_load)' normalized; then return 1; fi
    if [[ -n ${tee_overlay:-} ]]; then
        grep -Eq '^\[ *[0-9.]+\] /vendor/firmware$' normalized || return 1
    fi
    if grep -Eq "binder: $composer:[0-9]+ (cannot find target node|transaction .*failed)" normalized; then return 1; fi
    grep -Fq "Caller(pid=$allocator,uid=1000,sid=u:r:hal_graphics_allocator_default:s0) Found android.hardware.graphics.allocator.IAllocator/default in device VINTF manifest." normalized || return 1
    if grep -Eq 'CANNOT LINK EXECUTABLE|avc: +denied.*(hal_graphics_|surfaceflinger|vendor_modprobe|vndservicemanager)|Fatal signal.*(allocator|composer|surfaceflinger|vndservicemanager)|Unknown symbol|module verification failed' normalized; then return 1; fi
    [[ $(grep -Fc 'Waited one second for android.security.maintenance ' normalized) -ge 8 ]] || return 1
    echo 'graphics: vendor Binder started, 21 display modules loaded, three graphics processes and allocator VINTF lookup observed. No registration or scanout proof.'
}

# Check the real late-mount request and its unresolved Binder dependency.
# Empty virtual userdata must never become a formatting request.
check_vm_data() {
    local service
    if [[ -n $tee_overlay ]]; then
        grep -Fq "init: Loaded kernel module /lib/modules/$release/kernel/drivers/tee/qcomtee/qcomtee.ko" normalized || return 1
        grep -Eq "started service 'vendor[.]keymint-qti' has pid [1-9]" normalized || return 1
        grep -Eq "started service 'vendor[.]qseecomd' has pid [1-9]" normalized || return 1
        grep -Eq "Service 'vendor[.]qseecomd' .*exited with status 1$" normalized || return 1
        if grep -Eq "Service 'vendor[.]keymint-qti' .* (received|exited)|CANNOT LINK EXECUTABLE|avc: +denied.*(tee:s0|vendor_hal_keymint_qti|qseecomd)|vendor[.]sys[.]listeners[.]registered.*true" normalized; then return 1; fi
        echo 'qtee: KeyMint started and the listener exited on the guest without secure hardware. No registration proof.'
    fi
    if grep -Eq 'cryptfs encryptFstab|mountFstab .* /data true|target=/data,type=.*Success|prepareCheckpoint.*exited' normalized; then
        echo 'BLOCKED Unexpected formatting, mount or checkpoint operation on the blank guest volume.' >&2
        return 1
    fi
    # Only fixed strings selected by the isolated guest may reach the report.
    if grep -Eq "^VM-KEYSTORE|init: starting service 'vm-keystore-log'" normalized;then
        if [[ $(grep -Fxc VM-KEYSTORE normalized) != 1 || $(grep -Fxc VM-KEYSTORE-END normalized) != 1 ]];then
            echo 'BLOCKED Incomplete or repeated Keystore probe.' >&2
            return 1
        fi
        sed -n '/^VM-KEYSTORE$/,/^VM-KEYSTORE-END$/p' normalized >keystore.probe
        grep -Fxq VM-KEYSTORE-END keystore.probe || return 1
        grep -Fxq 'Keystore2 is starting' keystore.probe || return 1
        if grep -Fxq 'Failed to construct mandatory security level TEE' keystore.probe;then
            echo 'BLOCKED Keystore could not initialize the mandatory TEE security level.' >&2
            return 1
        fi
        if grep -Eq '^(Terminating due to |Failed to |panicked at )' keystore.probe;then
            echo 'BLOCKED Keystore reported a startup failure in the guest system log.' >&2
            return 1
        fi
    fi
    for service in hwservicemanager keystore2; do
        grep -Eq "init: .*started service '$service' has pid [1-9]" normalized || return 1
        if grep -Eq "Service '$service' .* (received|exited)" normalized; then return 1; fi
    done
    # A blocked mount_all can prevent init from logging service death.
    # Preserve the evidence even if the earlier frame checks succeeded.
    if grep -Eq 'avc: +denied .*ptrace.*scontext=u:r:crash_dump:s0 tcontext=u:r:keystore:s0|DEBUG: Cmdline: /system/bin/keystore2' normalized;then
        echo 'BLOCKED Keystore crash diagnostics observed. Cannot confirm service health or encrypted data access.' >&2
        return 1
    fi
    if grep -F 'Too many pending control messages' normalized |grep -F 'android.security.maintenance' >/dev/null;then
        echo 'BLOCKED Android init dropped maintenance service requests.' >&2
        return 1
    fi
    grep -Fq 'init: processing action (late-fs) from (/vendor/etc/init/vm-storage.rc:' normalized || return 1
    grep -Fq 'init: Calling: /system/bin/vdc cryptfs mountFstab /dev/block/bootdevice/by-name/userdata /data false' normalized || return 1
    grep -Fq "sid=u:r:vold:s0) Since 'android.security.maintenance' could not be found" normalized || return 1
    grep -Fq 'Waited one second for android.security.maintenance ' normalized || return 1
    echo 'data: no-format mount requested, waiting for android.security.maintenance. No data mount or encryption proof.'
    if (( graphics_test )); then check_vm_graphics; fi
    if [[ -n $minigbm ]]; then check_minigbm; fi
    if (( composer_test )); then check_composer; fi
}

check_vm_services() {
    local service
    grep -Fq "Setting product property ro.product.device to 'uke' (from ro.product.odm.device)" normalized
    grep -Fq 'Parsing file /system/etc/init/hw/init.zygote64.rc' normalized
    grep -Eq 'apexd-bootstrap: Activated [1-9][0-9]* packages' normalized
    grep -Eq "Service 'apexd-bootstrap' .*exited with status 0 " normalized
    for service in logd lmkd servicemanager vold; do
        grep -Eq "init: .*started service '$service' has pid [1-9]" normalized
        if grep -Eq "Service '$service' .* (received signal|received SIG|exited)" normalized; then return 1; fi
    done
    for service in Device Framework; do
        grep -Fq "servicemanager: get${service}HalManifest: Successfully processed VINTF information" normalized
    done
    grep -Eq 'vdc checkpoint markBootAttempt.*exited with status 0 ' normalized
    grep -Fq 'uid=0,sid=u:r:vold:s0) Found android.hardware.boot.IBootControl/default in device VINTF manifest' normalized
    if grep -Eq 'VINTF parse error|NULL VINTF MANIFEST|InitFatalReboot|user_tmp_t' normalized; then return 1; fi
    if grep -Eq "Property 'ro.boot.(flash.locked|verifiedbootstate|vbmeta.device_state)' set successfully to '(1|green|locked)'" normalized; then
        echo 'Ineligible ROM: init reports a locked or verified state in a VM without a trusted bootloader.' >&2
    fi
    if grep -Eq 'Failed to mount controller cpuset|failed to set task profiles' normalized; then
        echo 'Android task profile support missing in this kernel.' >&2
        [[ $release == 7.3.8-38-unstable ]] || return 1
    fi
    echo 'services: Android APEX bootstrap, device and framework VINTF, vold checkpoint and Binder lookup observed'
    if (( bootctl_test )); then check_vm_bootctl; fi
}

check_vm_mounts() {
    local part
    grep -Fq 'Returning avb_handle with status: Success' normalized
    grep -Fq "Switching root to '/system'" normalized
    [[ $(grep -c 'Built verity table: .* sha256 .* restart_on_corruption' normalized) == 7 ]]
    if grep -Eq 'verity: .*corrupted|Failed to (setup verity|mount required partitions)' normalized; then return 1; fi
    for part in "${logical[@]}"; do
        grep -Eq "__mount\\(source=/dev/block/dm-[0-9]+,target=/$part,type=(erofs|ext4)\\)=0: Success" normalized
    done
    if [[ $mode == --signed ]]; then
        grep -Fq 'execv("/system/bin/init") failed: No such file or directory' normalized
        echo 'signed: seven verified fixtures mounted, switched root, stopped at missing system init'
    else
        grep -E "Built verity table: .* sha256 $expected_root .* fec_roots 2 " normalized >/dev/null
        grep -Fq 'init: Opening SELinux policy' normalized
        if grep -Eq 'Kernel panic|Could not read default fstab' normalized; then return 1; fi
        if [[ $mode == --policy || $mode == --services ]]; then
            grep -Fq 'init: Loading SELinux policy' normalized
            grep -Eq 'enforcing=1 .*enabled=1 .*res=1' normalized
            grep -Fq 'init: init second stage started!' normalized
            if [[ $mode == --services ]]; then
                check_vm_services
                return
            fi
            if grep -Eq 'avc: +denied|Unable to open SELinux policy|user_tmp_t|InitFatalReboot' normalized; then return 1; fi
            echo 'policy: Android 17 loaded its matched SELinux policy and entered second-stage init'
            return
        fi
        grep -Fq 'init: Failed to read /vendor/etc/selinux/plat_sepolicy_vers.txt' normalized
        grep -Fq '/system/bin/init (android::init::SetupSelinux(' normalized
        grep -Fq "reboot: Restarting system with command 'recovery'" normalized
        echo 'system: mounted the pinned Android 17 root, reached SELinux setup, missing vendor policy requested recovery'
    fi
}
