#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Sourced only by android17-init-vm.sh inside a disposable tmpfs.
[[ ${BASH_SOURCE[0]} != "$0" && $PWD == /dev/shm/uke-init-vm.* && $PWD == "$work" ]] || exit 2

system_root() {
    avbtool print_partition_digests --image "$1" --json |
        jq -er '[.partitions[] | select(.name=="system") | .digest] | select(length==1) | .[0]'
}

make_vm_chain() {
    local part key size
    local -a child=() root=() lp=()
    for key in root child; do
        local bits=2048
        if [[ $key == root ]]; then bits=4096; fi
        openssl genpkey -algorithm RSA -pkeyopt rsa_keygen_bits:"$bits" -out "$key.pem" 2>keygen.log
    done
    avbtool extract_public_key --key child.pem --output child.avbpubkey
    for part in "${logical[@]}"; do
        if [[ $part == system && $mode == --system ]]; then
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
            truncate -s 12M "$part.img"
            mkfs.ext4 -qF -b 4096 -d "$part.fs" "$part.img"
            avbtool add_hashtree_footer --image "$part.img" --partition_name "$part" \
                --partition_size 16777216 --hash_algorithm sha256 --do_not_generate_fec
        fi
        case $part in
            system|system_ext|product) child+=(--include_descriptors_from_image "$part.img");;
            *) root+=(--include_descriptors_from_image "$part.img");;
        esac
        size=$(stat -c%s "$part.img")
        lp+=(-p "${part}_a:readonly:$size" -i "${part}_a=$part.img")
    done
    avbtool make_vbmeta_image --key child.pem --algorithm SHA256_RSA2048 \
        "${child[@]}" --output vbmeta_system.img
    avbtool make_vbmeta_image --key root.pem --algorithm SHA256_RSA4096 \
        --chain_partition vbmeta_system:1:child.avbpubkey "${root[@]}" --output vbmeta.img
    "$inspector" --check-android-avb-policy vbmeta.img vbmeta_system.img
    avbtool verify_image --image vbmeta.img --key root.pem \
        --expected_chain_partition vbmeta_system:1:child.avbpubkey
    avbtool verify_image --image vbmeta_system.img --key child.pem
    unlink root.pem
    unlink child.pem
    if [[ $mode == --system ]]; then
        check "$inputs/vbmeta_system.img" "$(jq -er '.files["vbmeta_system.img"]' "$profile")"
        expected_root=$(system_root "$inputs/vbmeta_system.img")
        [[ $expected_root =~ ^[0-9a-f]{64}$ && $(system_root vbmeta_system.img) == "$expected_root" ]]
    fi
    vm_digest=$(avbtool calculate_vbmeta_digest --image vbmeta.img --hash_algorithm sha256)
    [[ $vm_digest =~ ^[0-9a-f]{64}$ && $(cat vbmeta.img vbmeta_system.img | sha256sum | cut -d' ' -f1) == "$vm_digest" ]]
    vm_size=$(( $(stat -c%s vbmeta.img) + $(stat -c%s vbmeta_system.img) ))
    cp vbmeta.img root.avb
    cp vbmeta_system.img child.avb
    lpmake -F --virtual-ab -d "$((super_mb*1048576))" -m 65536 -s 3 "${lp[@]}" -o super.test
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
        grep -Fq 'init: Failed to read /vendor/etc/selinux/plat_sepolicy_vers.txt' normalized
        grep -Fq '/system/bin/init (android::init::SetupSelinux(' normalized
        grep -Fq "reboot: Restarting system with command 'recovery'" normalized
        if grep -Eq 'Kernel panic|Could not read default fstab' normalized; then return 1; fi
        echo 'system: mounted the pinned Android 17 root, reached SELinux setup, missing vendor policy requested recovery'
    fi
}
