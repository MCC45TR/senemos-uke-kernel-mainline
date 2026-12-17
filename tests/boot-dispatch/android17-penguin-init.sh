#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# ARM64 VM only. Test the actual PenguinOS init against signed scratch
# filesystems. No physical block device, persistent key or network.
set -Eeuo pipefail
export LC_ALL=C
umask 077
services=
tee_overlay=
userdata_mb=0
ufs_test=0
vendor_shell=
graphics_out=
graphics_rc=0
allocator_support=
softpipe=
penguin_images=
standalone=0
penguin_full=0
boot_chain=0
soc_guest=0
factory_soc=0
boot_unit=512
factory_split=0
reject_ext4=0
guest_cpus=2
machine=virt,gic-version=3
factory_super=
factory_avb=
if [[ ${1:-} == --standalone ]];then
    shift
    standalone=1
    if [[ ${1:-} == --boot-chain ]];then
        dtbo=$(realpath -e "$2")
        geometry=$(realpath -e "$3")
        boot_chain=1
        shift 3
    fi
    if [[ ${1:-} == --full ]];then penguin_full=1;shift;fi
    if [[ ${1:-} == --soc-guest ]];then
        (( penguin_full && boot_chain ))
        soc_guest=1
        shift
    fi
    if [[ ${1:-} == --super ]];then
        (( penguin_full && boot_chain && !soc_guest )) || {
            echo 'Use --factory-soc after --factory-avb for exact factory readback.' >&2
            exit 2
        }
        factory_super=$(realpath -e "$2")
        shift 2
        if [[ ${1:-} == --factory-avb ]];then
            factory_avb=$(realpath -e "$2")
            factory_pin=$3
            factory_root=$4
            factory_recovery=$(realpath -e "$5")
            [[ -f $factory_recovery && $(stat -c%s "$factory_recovery") -le 104787968 ]]
            shift 5
            if [[ ${1:-} == --factory-soc ]];then
                shift
                soc_guest=1
                factory_soc=1
                machine+=,virtio-mmio-transports=1
                if [[ ${1:-} == --factory-4k || ${1:-} == --factory-split ]]; then
                    if [[ $1 == --factory-split ]];then
                        # Reduce races between asynchronous SCSI probes. Still
                        # require the actual Uke disk names in the boot log.
                        factory_split=1
                        guest_cpus=1
                    fi
                    boot_unit=4096
                    shift
                    if (( factory_split )) && [[ ${1:-} == --expect-ext4-rejection ]];then
                        reject_ext4=1
                        shift
                    fi
                fi
            fi
        fi
    fi
    [[ ( ${1:-} == --framework && $# == 9 ) ||
       ( ${1:-} == --slot-b && ${2:-} == --framework && $# == 10 ) ]] || {
        echo 'Use --standalone [--boot-chain DTBO GEOMETRY] [--full [--soc-guest] [--super DIR [--factory-avb SIGNED PIN ROOT_PIN RECOVERY [--factory-soc [--factory-4k|--factory-split [--expect-ext4-rejection]]]]]] [--slot-b] --framework PRODUCT DEV MODULES INIT FSTAB INSPECTOR ARCHIVE_DIR LOGS' >&2
        exit 2
    }
fi
slot=a
if [[ ${1:-} == --slot-b ]];then
    [[ ${2:-} == --framework && ( $# == 10 || ( ${4:-} == --storage && ${6:-} == --ufs ) ) ]] || {
        echo 'Use --slot-b with the framework-only virtio test or split UFS' >&2
        exit 2
    }
    slot=b
    shift
fi
if [[ ${1:-} == --framework ]];then
    penguin_images=$(realpath -e "$2")
    shift 2
    if [[ ${1:-} == --storage ]];then
        inputs=$(realpath -e "$2")
        services=$inputs/services
        data_test=1
        userdata_mb=512
        shift 2
        if [[ ${1:-} == --ufs ]];then
            ufs_test=1
            shift
            if [[ ${1:-} == --vendor-shell ]];then
                vendor_shell=$(realpath -e "$2")
                shift 2
            fi
            if [[ ${1:-} == --qtee ]];then
                tee_overlay=$(realpath -e "$2")
                shift 2
                if [[ ${1:-} == --graphics ]];then
                    graphics_out=$(realpath -e "$2")
                    allocator_support=$(realpath -e "$3")
                    shift 3
                    if [[ ${1:-} == --softpipe ]];then
                        softpipe=$(realpath -e "$2")
                        shift 2
                    fi
                fi
            fi
        fi
    fi
fi
[[ $# == 7 ]] || { echo "Usage: $0 [--slot-b] [--framework PRODUCT_OUT [--storage UKE_REFERENCE [--ufs [--vendor-shell SHELL] [--qtee TRANSPORT [--graphics GRAPHICS_OUT ALLOCATOR_SUPPORT [--softpipe LIBDIR]]]]]] DEV MODULES INIT FSTAB INSPECTOR LAUNCHER NEW_LOG_DIR" >&2; exit 2; }
repo=$(cd "$(dirname "$0")/../.." && pwd)
dev=$(realpath -e "$1")
modules=$(realpath -e "$2")
init=$(realpath -e "$3")
fstab=$(realpath -e "$4")
inspector=$(realpath -e "$5")
launcher=$(realpath -e "$6")
mkdir "$7"
logs=$(realpath -e "$7")
qemu=$(command -v "${QEMU_SYSTEM_AARCH64:-qemu-system-aarch64}")
[[ $(stat -f -c %T /dev/shm) == tmpfs && $(df --output=avail -B1 /dev/shm|tail -1) -gt 1073741824 ]]
work=$(mktemp -d /dev/shm/uke-init-vm.XXXXXXXX)
scratch=
cleanup(){
    find "$work" -depth -delete
    if [[ -n $scratch ]];then find "$scratch" -depth -delete;fi
}
trap cleanup EXIT
cd "$work"
export TMPDIR=$work
if (( factory_soc ));then
    # Fail before creating a scratch disk on a stock machine. This guest
    # expects a single virtual transport outside the resized flash window.
    "$qemu" -machine "$machine,dumpdtb=virt.dtb" -cpu max -smp "$guest_cpus" -m 1536M \
        -accel tcg -nodefaults -display none -monitor none -nic none
    [[ $(fdtget -l virt.dtb / |grep '^usb@') == usb@1d84000 &&
       $(fdtget virt.dtb /usb@1d84000 compatible) == generic-xhci &&
       $(fdtget -tx virt.dtb /flash@0 reg) == '0 0 0 800000 0 800000 0 800000' &&
       $(fdtget -tx virt.dtb /usb@1d84000 interrupts) == '0 10 4' &&
       $(fdtget -tx virt.dtb /usb@1d84000 reg) == '0 1d84000 0 4000' ]] || {
        echo 'Need the PC Uke virtual transport at 0x1d84000' >&2
        exit 1
    }
    sha256sum "$qemu" >"$logs/emulator.sha256"
fi
release=$(<"$dev/kernel.release")
[[ $release == 7.3.9-uke-local ]]
(cd "$dev";sha256sum --strict --quiet -c SHA256SUMS)
if (( ufs_test ));then
    if [[ -n $tee_overlay ]];then
        grep -Fxq CONFIG_FTRACE_SYSCALLS=y "$dev/config"
        grep -Fxq CONFIG_HW_RANDOM_VIRTIO=y "$dev/config"
        grep -Fxq CONFIG_PM_WAKELOCKS=y "$dev/config"
    fi
    for key in SCSI_UFSHCD_PCI BLK_DEV_SD PCI_HOST_GENERIC;do
        grep -Fxq "CONFIG_$key=y" "$dev/config" || { echo "Need built-in $key in guest kernel" >&2;exit 1; }
    done
fi
(cd "$modules";sha256sum --strict --quiet -c SHA256SUMS)
grep -Fxq "release=$release" "$modules/senemos.txt"
grep '  Image$' "$modules/senemos.txt" | (cd "$dev";sha256sum --strict -c -)
file "$init" |grep -q 'ARM aarch64.*statically linked.*Android 37'
if (( standalone ));then
    grep -Fxq 'boot_profile=penguin-standalone-v4' "$modules/senemos.txt"
    grep -Fxq 'CONFIG_CMDLINE=""' "$dev/config"
    (cd "$launcher";sha256sum --strict --quiet -c SHA256SUMS)
    profile=--payload-only
    if [[ -e $launcher/boot.img ]];then profile=--split-v4;fi
    if (( penguin_full || boot_chain ));then [[ $profile == --split-v4 ]];fi
    bash "$repo/boot/android17/penguin/first-stage.sh" "$profile" "${GEN_INIT_CPIO:?}" \
        "$inspector" "$dev" "$modules" "$penguin_images" "$fstab" packed
    cmp packed/android-ramdisk.json "$launcher/android-ramdisk.json"
    if [[ $profile == --split-v4 ]];then
        for part in boot init_boot vendor_boot;do
            unpack_bootimg --boot_img "$launcher/$part.img" --out "$part" >"$logs/$part.header"
        done
        cmp "$dev/Image" boot/kernel
        echo 'a821ef8a65487a850744194ff8c9749d526b11dd1762a56119188883603e5cb5  vendor_boot/bootconfig' |
            sha256sum --strict --quiet -c -
        cmp packed/platform.cpio.gz vendor_boot/vendor_ramdisk00
        cmp packed/generic.cpio.gz init_boot/ramdisk
        cat vendor_boot/vendor_ramdisk00 init_boot/ramdisk >packed/abl.cpio.gz
        cmp packed/abl.cpio.gz "$launcher/abl.cpio.gz"
        if (( boot_chain ));then
            bash "$repo/boot/android17/penguin/standalone-leaves.sh" "$launcher" \
                "$(sha256sum <"$launcher/SHA256SUMS"|cut -d' ' -f1)" "$dtbo" "$geometry" leaves
            cp "$launcher"/{boot.img,init_boot.img,vendor_boot.img} .
            cp "$dtbo" dtbo.img
            sha256sum --strict --quiet -c leaves/inputs.sha256
            cp -r leaves "$logs/"
        fi
        launcher=$PWD/packed/abl.cpio.gz
    else
        cmp packed/first-stage.cpio.gz "$launcher/first-stage.cpio.gz"
        launcher=$PWD/packed/first-stage.cpio.gz
    fi
    cp packed/android-ramdisk.json "$logs/"
fi
sha256sum "$init" "$launcher" "$inspector" "$fstab" "$dev/Image" > "$logs/inputs"
mkdir -p guest/first_stage_ramdisk
if (( !ufs_test && !standalone ));then
    mkdir -p guest/{sbin,dev,proc,sys,run,tmp,mnt,debug_ramdisk,second_stage_resources,metadata}
    cp -r "$modules/first_stage_ramdisk/lib" guest/
    install -m755 "$launcher" guest/sbin/init
    install -m755 "$init" guest/init
fi
install -m644 "$fstab" guest/first_stage_ramdisk/fstab.qcom
ln -s guest early
mode=--signed
minigbm= graphics_test=0 composer_test=0
super_mb=128
if [[ -n $graphics_out ]];then
    super_mb=224
    source "$repo/tests/boot-dispatch/android17-penguin-graphics.sh"
fi
logical=(system system_ext system_dlkm vendor vendor_dlkm product odm)
source "$repo/tests/boot-dispatch/android17-avb-vm.sh"
check() {
    [[ -f $1 && ! -L $1 && $2 =~ ^[a-f0-9]{64}$ ]]
    echo "$2  $1" | sha256sum --strict --quiet -c -
}

# Include the private Uke VINTF and Boot Control fixtures only in the
# storage guest. Keep the framework and the compiled policy together.
penguin_storage_files() {
    local part=$1 digest perm context path
    while read -r digest perm context path;do
        if [[ $path == "$part/build.prop" || $path == "$part/etc/build.prop" ]];then
            [[ $perm == 0600 ]]
            check "$services/$path" "$digest"
            install -Dm600 "$services/$path" "$part.fs/${path#*/}"
            check "$part.fs/${path#*/}" "$digest"
            continue
        fi
        [[ $path == "$part/etc/vintf/"* ]] || continue
        if [[ -n $graphics_out && $part == vendor ]];then
            case $path in
                vendor/etc/vintf/manifest/vendor.qti.hardware.display.allocator-service.xml|\
                vendor/etc/vintf/manifest/vendor.qti.hardware.display.composer-service.xml) continue;;
                vendor/etc/vintf/manifest/android.hardware.graphics.mapper-impl-qti-display.xml) continue;;
            esac
        fi
        [[ $path =~ ^(vendor|odm)/etc/vintf/(manifest/)?[a-zA-Z0-9._@+-]+[.]xml$ ]]
        [[ $perm == 0644 && -f $services/$path && ! -L $services/$path ]]
        install -Dm644 "$services/$path" "$part.fs/${path#*/}"
        echo "$digest  $part.fs/${path#*/}" | sha256sum --strict --quiet -c -
    done <"$repo/tests/boot-dispatch/android17-vm-services.tsv"
    [[ $part == vendor ]] || return 0
    [[ -s vendor.fs/etc/vintf/manifest.xml ]]
    grep -Fxq 'ro.product.first_api_level=32' vendor.fs/build.prop
    awk '$2=="/data" {n++;if ($1!="/dev/block/bootdevice/by-name/userdata" || $3!="f2fs" ||
        $5!~/wrappedkey_v0/ || $5~/formattable/) exit 1} END{if(n!=1)exit 1}' vendor.fs/etc/fstab.qcom
    install -d -m755 vendor.fs/etc/init
    cat >vendor.fs/etc/init/vm-storage.rc <<'RC'
on early-init
    symlink /dev/block/platform/${ro.boot.boot_devices} /dev/block/bootdevice
on late-fs
    wait_for_prop hwservicemanager.ready true
    mount_all /vendor/etc/fstab.qcom --late
RC
    chmod 0644 vendor.fs/etc/init/vm-storage.rc
    if (( ufs_test ));then
        install -d -m755 vendor.fs/{firmware_mnt,dsp,bt_firmware}
        sed -i '/^on late-fs/i\
on fs\
    mount_all /vendor/etc/fstab.qcom --early' vendor.fs/etc/init/vm-storage.rc
        # Map only the synthetic PCI UFS aliases to the product's existing
        # platform partition types. Do not introduce new access rights.
        local contexts=vendor.fs/etc/selinux/vendor_file_contexts name label
        local labels=(persist "modem_$slot" "dsp_$slot" "bluetooth_$slot" qmcs spunvm)
        if [[ -n $tee_overlay ]];then
            labels+=(ssd)
            # Preserve the product import order and its on-init alias.
            # The VM controller lives under platform instead of platform/soc.
            # Use the discovered PCI path for the symlink and keep the
            # UFS alias for the Qualcomm boot control disk selection.
            sed -i '1,2d' vendor.fs/etc/init/vm-storage.rc
            install -d -m755 vendor.fs/etc/init/hw
            echo 'import /vendor/etc/init/hw/init.target.rc' >vendor.fs/etc/init/hw/init.qcom.rc
            cat >vendor.fs/etc/init/hw/init.target.rc <<'RC'
on init
    wait /dev/block/platform/${ro.boot.boot_devices}
    symlink /dev/block/platform/${ro.boot.boot_devices} /dev/block/bootdevice
RC
            chmod 0644 vendor.fs/etc/init/hw/init.{qcom,target}.rc
        fi
        for name in "${labels[@]}";do
            label=$(matchpathcon -n -f "$contexts" "/dev/block/platform/soc/1d84000.ufshc/by-name/$name")
            [[ $label =~ ^u:object_r:vendor_[a-z_]+_block_device:s0$ ]]
            printf '\n/dev/block/by-name/%s %s\n' "$name" "$label" >>"$contexts"
        done
        # Capture the actual vdc result before mount_all reuses it.
        sed -i '/^    mount_all .* --late$/i\    exec - system system -- /system/bin/vdc checkpoint needsCheckpoint' vendor.fs/etc/init/vm-storage.rc
        # LU 4 appears as the second SCSI disk when only two LUs exist.
        grep -Eq '^/dev/block/sda +u:object_r:vendor_gpt_block_device:s0$' vendor.fs/etc/selinux/vendor_file_contexts
        printf '\n%s\n' '/dev/block/sdb u:object_r:vendor_gpt_block_device:s0' \
            '/dev/block/by-name/boot_[ab] u:object_r:boot_block_device:s0' >>vendor.fs/etc/selinux/vendor_file_contexts
    fi
    printf '\n%s\n' '/dev/block/by-name/misc u:object_r:misc_block_device:s0' \
        '/dev/block/by-name/userdata u:object_r:userdata_block_device:s0' \
        '/dev/block/by-name/metadata u:object_r:metadata_block_device:s0' >>vendor.fs/etc/selinux/vendor_file_contexts
}

penguin_policy_files() {
    local part=$1 path label digest
    [[ $part == vendor || $part == odm ]] || return 0
    while read -r digest path;do
        [[ $digest =~ ^[0-9a-f]{64}$ && $path =~ ^(vendor|odm)/etc/selinux/[a-zA-Z0-9_][a-zA-Z0-9._-]*$ ]]
        [[ $path == "$part/"* ]] || continue
        [[ -f $penguin_images/$path && ! -L $penguin_images/$path ]]
        install -Dm644 "$penguin_images/$path" "$part.fs/${path#*/}"
        echo "$digest  $part.fs/${path#*/}" | sha256sum --strict --quiet -c -
    done <"$penguin_images/policy.sha256"
    if [[ -n $graphics_out ]];then
        if [[ $part == odm ]];then
            cmp base.policy odm.fs/etc/selinux/precompiled_sepolicy
            install -m644 vkms.policy odm.fs/etc/selinux/precompiled_sepolicy
        else
            penguin_vkms_contexts
        fi
    fi
    if [[ -n $services ]];then penguin_storage_files "$part";fi
    find "$part.fs" -printf '/%P\n' | sort > "$part.paths"
    while read -r path;do
        label=$(matchpathcon -n -f plat.contexts "/$part${path%/}")
        [[ $label =~ ^u:object_r:([a-zA-Z0-9_]+):s0$ ]]
        echo "${BASH_REMATCH[1]} $path"
    done < "$part.paths" >"$part.labels"
    if [[ -n $services && $part == vendor ]];then
        bootctl_payload
        if (( ufs_test ));then
            local toolbox=$inputs/graphics/vendor/bin/toolbox
            check "$toolbox" fc09233acccd194bc48a7b4d12761f1f567cd7b94600dc5ba818311208630e77
            install -m755 "$toolbox" vendor.fs/bin/toolbox
            echo 'vendor_toolbox_exec /bin/toolbox' >>vendor.labels
            if [[ -n $vendor_shell ]];then
                check "$vendor_shell" fdde0368bfe7912da60fdb485aeed3a48d9a61241b20983f657e1389204feeca
                install -m755 "$vendor_shell" vendor.fs/bin/sh
                cmp "$repo/boot/android17/penguin/vendor_modprobe.sh" "$penguin_images/vendor/bin/vendor_modprobe.sh"
                install -m755 "$penguin_images/vendor/bin/vendor_modprobe.sh" vendor.fs/bin/vendor_modprobe.sh
                echo 'vendor_shell_exec /bin/sh' >>vendor.labels
                echo 'vendor_modinstall-sh_exec /bin/vendor_modprobe.sh' >>vendor.labels
                local android=$repo/boot/initramfs/android
                bash "$repo/boot/android17/penguin/display-firmware.sh" verify "$penguin_images"
                display_firmware "$penguin_images"
                # Only the module trigger, service and wait are relevant to
                # this guest. Read the kernel path back before starting it.
                awk '
                    /^on early-init && property:ro.vendor.qti.load_dlkm.service=""$/ {print}
                    /^    write \/sys\/module\/firmware_class\/parameters\/path / {
                        print
                        print "    copy /sys/module/firmware_class/parameters/path /dev/kmsg"
                        n++
                    }
                    /^    start vendor[.]modprobe$/ {print;print "";n++}
                    /^    wait_for_prop vendor.all.modules.ready 1$/ {print "on post-fs";print;print "";n++}
                    /^service vendor[.]modprobe / {svc=1;n++}
                    svc {print}
                    svc && /^    oneshot$/ {svc=0}
                    END {if (svc || n!=4) exit 1}
                ' "$penguin_images/vendor/etc/init/hw/init.qti.kernel.rc" >>vendor.fs/etc/init/vm-storage.rc
            else
                install -m644 "$repo/boot/initramfs/android/uke-android17-display.rc" vendor.fs/etc/init/
                echo 'vendor_configs_file /etc/init/uke-android17-display.rc' >>vendor.labels
            fi
        fi
        if [[ -n $tee_overlay ]];then
            # This private transport targets the mainline TEE device.
            # Keep the PenguinOS policy and its matching ODM binary.
            check "$tee_overlay/SHA256SUMS" 624acee7a518e4251328f808832b5d82b4e85c7fd4d3c1fcab7bfc8dcf17ff7a
            (cd "$tee_overlay";sha256sum -c --quiet --strict SHA256SUMS)
            local tee_context='/dev/tee[0-9]+    u:object_r:tee_device:s0'
            local contexts=vendor.fs/etc/selinux/vendor_file_contexts
            if ! grep -Fq '/dev/tee[' "$contexts";then
                grep -Fx "$tee_context" "$tee_overlay/vendor/etc/selinux/vendor_file_contexts" >>"$contexts"
            fi
            [[ $(grep -Fc '/dev/tee[' "$contexts") == 1 ]]
            [[ $(matchpathcon -n -f "$contexts" /dev/tee0) == u:object_r:tee_device:s0 ]]
            tee_vendor_files --penguin
            if [[ -n $graphics_out ]];then penguin_graphics_files;fi
            cmp vendor.fs/etc/selinux/vendor_sepolicy.cil "$penguin_images/vendor/etc/selinux/vendor_sepolicy.cil"
        fi
    fi
}
if [[ -n $penguin_images ]];then
    # Keep the temporary private keys in tmpfs. Only disposable copies
    # of large, read-only image inputs and virtual disks need PC storage.
    [[ $(df --output=avail -B1 "$logs"|tail -1) -gt 48000000000 ]]
    scratch=$(mktemp -d "$logs/scratch.XXXXXXXX")
    (cd "$penguin_images"; sha256sum --strict --quiet -c framework.sha256 -c init.sha256)
    cmp "$init" "$penguin_images/ramdisk/init"
    partitions=(system system_ext product)
    if (( penguin_full ));then
        (cd "$penguin_images"; sha256sum --strict --quiet -c vendor.sha256)
        bash "$repo/boot/android17/penguin/verify-storage.sh" --qtee "$penguin_images" >"$logs/vendor-storage.json"
        cmp "$penguin_images/vendor-storage.json" "$logs/vendor-storage.json"
        partitions+=(vendor odm)
    fi
    for part in "${partitions[@]}";do
        src=$penguin_images/$part.img
        [[ -f $src && ! -L $src ]]
        if [[ $(od -An -N4 -tx4 "$src"|tr -d ' ') == ed26ff3a ]];then
            simg2img "$src" "$scratch/$part.img"
        else
            cp --reflink=auto --sparse=always "$src" "$scratch/$part.img"
        fi
        ln -s "$scratch/$part.img" "$part.img"
        size=$(stat -Lc%s "$part.img")
        (( size > 0 && size <= 8321499136 && size % 4096 == 0 ))
        super_mb=$((super_mb + (size+1048575)/1048576))
        avbtool info_image --image "$part.img" > "$logs/$part.info"
        grep -Eq "Partition Name: +$part$" "$logs/$part.info"
        grep -Eq 'Hash Algorithm: +sha256$' "$logs/$part.info"
        avbtool verify_image --image "$part.img"
        if [[ $part == vendor && $soc_guest == 1 && $factory_soc == 0 ]];then
            source "$repo/tests/boot-dispatch/android17-penguin-soc.sh"
            penguin_guest_labels
        fi
    done
    (( super_mb <= 7936 ))
    (cd "$penguin_images"; sha256sum --strict --quiet -c policy.sha256)
    debugfs -R 'cat /system/etc/selinux/plat_file_contexts' system.img > plat.contexts 2>debugfs.log
    [[ -s plat.contexts ]]
    debugfs -R 'cat /system/bin/init' system.img 2>>debugfs.log | cmp - "$penguin_images/system/bin/init"
    debugfs -R 'cat /system/build.prop' system.img >build.prop 2>>debugfs.log
    for prop in ro.product.system.device=uke ro.build.version.sdk=37 ro.build.version.release=17;do
        grep -Fx "$prop" build.prop
    done
    for apk in PenguinSystemUI Launcher3QuickStep Settings;do
        debugfs -R "ls -p /priv-app/$apk" system_ext.img 2>>debugfs.log |
            awk -F/ -v file="$apk.apk" '$3=="100644" && $6==file && $7>0 {found++} END{exit found!=1}'
    done
    policy=$(awk '$2 ~ /\/precompiled_sepolicy$/ {print $2}' "$penguin_images/policy.sha256")
    [[ $policy =~ ^(odm|vendor)/etc/selinux/precompiled_sepolicy$ ]]
    for part in system system_ext product;do
        key=$part
        prefix=
        if [[ $part == system ]];then key=plat;prefix=/system;fi
        file=${key}_sepolicy_and_mapping.sha256
        debugfs -R "cat $prefix/etc/selinux/$file" "$part.img" 2>>debugfs.log |
            cmp - "$penguin_images/$policy.$file"
    done
    if [[ -n $graphics_out ]];then penguin_vkms_policy;fi
    if (( factory_split ));then
        mkdir -m700 "$scratch/disks"
        bash "$repo/tests/boot-dispatch/android17-penguin-disks.sh" "$scratch/disks"
        ln -s "$scratch/disks/lu0.raw" boot.raw
        for n in 1 2 3 4 5;do ln -s "$scratch/disks/lu$n.raw" "lu$n.raw";done
    else
        ln -s "$scratch/boot.raw" boot.raw
    fi
    ln -s "$scratch/super.test" super.test
fi
if [[ $slot == b ]];then
    # Exercise the measured Uke super capacity and both vbmeta pairs.
    # Both disk models use a disposable super with only B populated.
    super_mb=10752
    make_vm_chain --penguin-framework b
    lpdump --slot=1 super.test >"$logs/super-b.txt"
    grep -Fxq '  Size: 11274289152 bytes' "$logs/super-b.txt"
    grep -Fxq '  Maximum size: 8317304832 bytes' "$logs/super-b.txt"
    [[ $(grep -Fc '  Group: xiaomi_dynamic_partitions_b' "$logs/super-b.txt") == 7 ]]
    for part in "${logical[@]}";do
        grep -Eq "^super: .*: ${part}_b " "$logs/super-b.txt"
    done
    if grep -Eq '^super: .*: .*_a ' "$logs/super-b.txt";then exit 1;fi
elif [[ -n $penguin_images ]];then
    if [[ -n $factory_super ]];then super_mb=10752;fi
    make_vm_chain --penguin-framework
else make_vm_chain;fi
if (( ufs_test ));then
    # No loose Android /init, fstab or modules on the virtio launcher.
    # Bind the archive to the actual child built for these seven volumes.
    bash "$repo/boot/android17/penguin/first-stage.sh" "${GEN_INIT_CPIO:?set GEN_INIT_CPIO}" \
        "$inspector" "$dev" "$modules" "$penguin_images" "$fstab" vbmeta_system.img packed
    (cd packed;sha256sum --strict --quiet -c SHA256SUMS)
    cp packed/{manifest,android-ramdisk.json} vbmeta_system.img "$logs/"
    mkdir -p launcher/{dev,proc,sys,sbin,handoff}
    install -m755 "$launcher" launcher/sbin/init
    install -m400 packed/{manifest,first-stage.cpio.gz} launcher/handoff/
fi
truncate -s 64M metadata.test
if (( reject_ext4 ));then
    # A disposable incompatible metadata volume. No change to the ROM or fstab.
    mkfs.ext4 -qF -b4096 -L metadata metadata.test
else
    mkfs.f2fs -q -f metadata.test
fi
drives=(-drive if=none,id=os,format=raw,file=boot.raw,snapshot=on -device virtio-blk-device,drive=os)
if (( factory_soc ));then
    if (( factory_split ));then
        # Contiguous LUNs preserve the vendor disk names on this controller.
        drives=(-device usb-bot,id=uke)
        for n in 0 1 2 3 4 5;do
            disk=lu$n.raw
            if (( n == 0 ));then disk=boot.raw;fi
            drives+=(-drive "if=none,id=d$n,format=raw,file=$disk,snapshot=on"
                -device "scsi-hd,bus=uke.0,scsi-id=0,lun=$n,drive=d$n,logical_block_size=4096,physical_block_size=4096")
        done
    else
        drives=(-drive if=none,id=os,format=raw,file=boot.raw,snapshot=on
                -device "usb-storage,drive=os,logical_block_size=$boot_unit,physical_block_size=$boot_unit")
    fi
    drives+=(-object rng-random,filename=/dev/urandom,id=entropy
             -device virtio-rng-pci,rng=entropy)
fi
if [[ -n $tee_overlay ]];then
    # No SMCCC firmware in this VM. Android prng_seeder needs /dev/hwrng
    # before logd and the Android data filesystem are available.
    drives+=(-object rng-random,filename=/dev/urandom,id=entropy
             -device virtio-rng-device,rng=entropy)
fi
disks=(boot.raw)
unit=$boot_unit
boot_mb=$((super_mb+224+userdata_mb))
if (( boot_chain ));then boot_mb=$((super_mb+768));fi
if (( soc_guest ));then boot_mb=$((boot_mb+1024));fi
if (( ufs_test ));then
    # The Linux launcher stays on virtio. All Android partitions must
    # come from the two independent UFS logical units in this mode.
    unit=4096
    boot_mb=100
    ln -s "$scratch/lu0.raw" lu0.raw
    ln -s "$scratch" write-layer
    truncate -s "$((super_mb+400+userdata_mb))M" lu0.raw
    truncate -s 64M lu4.raw
    {
        echo 'label: gpt'
        echo 'size=64M, name=metadata'
        echo 'size=4M, name=misc'
        echo "size=${super_mb}M, name=super"
        echo "size=4M, name=vbmeta_system_$slot"
        echo "size=${userdata_mb}M, name=userdata"
        echo 'size=64M, name=fedora_fixture'
        echo 'size=32M, name=persist'
        for part in "modem_$slot" "dsp_$slot" "bluetooth_$slot" qmcs spunvm;do
            echo "size=32M, name=$part"
        done
        if [[ -n $tee_overlay ]];then echo 'size=8, name=ssd';fi
        if [[ $slot == b ]];then echo 'size=4M, name=vbmeta_system_a';fi
    } | sfdisk -q --sector-size "$unit" --no-reread --no-tell-kernel lu0.raw
    {
        echo 'label: gpt'
        for part in boot_a boot_b "dtbo_$slot" "init_boot_$slot" "recovery_$slot" "vendor_boot_$slot" "vbmeta_$slot";do
            echo "size=4M, name=$part"
        done
        if [[ $slot == b ]];then echo 'size=4M, name=vbmeta_a';fi
    } | sfdisk -q --sector-size "$unit" --no-reread --no-tell-kernel lu4.raw
    disks+=(lu0.raw lu4.raw)
    # Keep the guest's actual write layer until it has been inspected.
    # Only disposable regular files in this test's private workspace.
    drives+=(-drive if=none,id=main,format=raw,file=write-layer/active.raw
             -drive if=none,id=slots,format=raw,file=write-layer/slots.raw
             -device ufs,id=ufs0,serial=vm-test
             -device ufs-lu,bus=ufs0,drive=main,lun=0
             -device ufs-lu,bus=ufs0,drive=slots,lun=4)
fi
if (( factory_split ));then
    disks+=(lu4.raw lu5.raw)
else
truncate -s "${boot_mb}M" boot.raw
{
    echo 'label: gpt'
    if (( !standalone ));then echo 'start=2048, size=196608, type=L, name=linux';fi
    if [[ ( $slot == b && $ufs_test == 0 ) || $boot_chain == 1 ]];then
        echo 'size=64M, name=metadata'
        echo "size=${super_mb}M, name=super"
        if (( soc_guest ));then
            echo 'size=4M, name=misc'
            echo 'size=512M, name=userdata'
            for p in persist "modem_$slot" "dsp_$slot" "bluetooth_$slot" qmcs spunvm;do
                echo "size=32M, name=$p"
            done
            # QSEECom initializes its SSD provider before opening QTEE.
            # Use only an empty 32 KiB region in the snapshot guest.
            if (( factory_soc ));then echo "size=$((32768/boot_unit)), name=ssd";fi
        fi
        for suffix in a b;do
            for part in boot dtbo init_boot recovery vendor_boot;do
                size=4
                if (( boot_chain ));then
                    case $part in
                        boot|vendor_boot) size=96;;
                        init_boot) size=8;;
                        recovery) size=100;;
                        dtbo) size=24;;
                    esac
                    jq -e --arg p "${part}_$suffix" --argjson mb "$size" \
                        '.partitions[$p]==$mb*1048576' "$geometry" >/dev/null
                fi
                echo "size=${size}M, name=${part}_$suffix"
            done
            echo "size=128K, name=vbmeta_$suffix"
            echo "size=128K, name=vbmeta_system_$suffix"
        done
    elif (( !ufs_test ));then
        for part in boot_a dtbo_a init_boot_a metadata recovery_a vbmeta_a vbmeta_system_a vendor_boot_a super;do
            case $part in metadata) size=64;; super) size=$super_mb;; *) size=4;; esac
            echo "size=${size}M, name=$part"
        done
        if (( userdata_mb ));then
            echo "size=4M, name=misc"
            echo "size=${userdata_mb}M, name=userdata"
        fi
    fi
} | sfdisk -q --sector-size "$boot_unit" --no-reread --no-tell-kernel boot.raw
fi
if (( ufs_test ));then
    # Build separately so debugfs can set the root ownership required
    # by read_manifest without privileged mounts or a device node.
    mkfs.ext4 -qF -b4096 -E no_copy_xattrs -d launcher launcher.ext4 24576
    for file in /handoff/manifest /handoff/first-stage.cpio.gz /sbin/init;do
        for field in uid gid;do
            debugfs -w -R "set_inode_field $file $field 0" launcher.ext4 2>>debugfs.log
        done
    done
    dd if=launcher.ext4 of=boot.raw bs=1M seek=1 conv=notrunc,sparse status=none
elif (( !standalone ));then
    mkfs.ext4 -qF -b4096 -E offset=1048576,no_copy_xattrs -d guest boot.raw 24576
fi
for disk in "${disks[@]}";do
    block_size=$unit
    if [[ $disk == boot.raw ]];then block_size=$boot_unit;fi
    sfdisk --sector-size "$block_size" -J "$disk" >"$disk.table"
done
fat_state=()
images=(metadata super "vbmeta_$slot" "vbmeta_system_$slot")
if (( boot_chain ));then images+=("boot_$slot" "init_boot_$slot" "vendor_boot_$slot" "dtbo_$slot");fi
if [[ -n $factory_avb ]];then images+=("recovery_$slot");fi
if (( soc_guest ));then
    # Empty virtual filesystems only. No physical calibration or firmware.
    for p in persist "dsp_$slot";do
        blocks=8192
        if [[ $factory_split == 1 && $p == dsp_* ]];then blocks=16384;fi
        mkfs.ext4 -qF -b4096 "$p.test" "$blocks"
    done
    if (( factory_soc ));then
        # An empty ext4 image would report the root as unlabeled.
        awk '$1=="/vendor/dsp(/.*)?" && $2=="u:object_r:adsprpcd_file:s0" {n++} END{exit n!=1}' \
            "$penguin_images/vendor/etc/selinux/vendor_file_contexts"
        printf 'u:object_r:adsprpcd_file:s0\0' >dsp.label
        debugfs -w -R 'ea_set -f dsp.label / security.selinux' "dsp_$slot.test" 2>>debugfs.log
        debugfs -R 'ea_get -f observed.label / security.selinux' "dsp_$slot.test" 2>>debugfs.log
        cmp dsp.label observed.label
    fi
    for p in "modem_$slot" "bluetooth_$slot" qmcs spunvm;do
        kb=32768
        fat=16
        if (( factory_split ));then
            case $p in
                modem_*) kb=206848;;
                bluetooth_*) kb=4096;fat=12;;
                qmcs) kb=30720;;
            esac
        fi
        mkfs.fat -S "$boot_unit" -s 1 -F "$fat" -C "$p.test" "$kb"
    done
    images+=(persist "modem_$slot" "dsp_$slot" "bluetooth_$slot" qmcs spunvm)
fi
if (( ufs_test ));then
    for part in fedora_fixture persist;do
        mkdir "$part.fixture"
        printf 'synthetic %s marker\n' "$part" >"$part.fixture/marker"
    done
    mkfs.ext4 -qF -b4096 -L UKE_LINUX -d fedora_fixture.fixture fedora_fixture.test 16384
    mkfs.ext4 -qF -b4096 -L persist -d persist.fixture persist.test 8192
    mkfs.ext4 -qF -b4096 "dsp_$slot.test" 8192
    for part in "modem_$slot" "bluetooth_$slot" qmcs spunvm;do
        mkfs.fat -S "$unit" -s 1 -F 16 -C "$part.test" 32768
    done
    images+=(fedora_fixture persist "modem_$slot" "dsp_$slot" "bluetooth_$slot" qmcs spunvm)
fi
for part in "${images[@]}";do
    case $part in
        vbmeta_*|boot_*|init_boot_*|vendor_boot_*|dtbo_*|recovery_*) src=${part%_*}.img;;
        *) src=$part.test;;
    esac
    disk=boot.raw
    if (( factory_split ));then
        case $part in
            metadata|super|vbmeta_system_*) ;;
            persist) disk=lu5.raw;;
            *) disk=lu4.raw;;
        esac
    fi
    if (( ufs_test ));then
        disk=lu0.raw
        if [[ $part == "vbmeta_$slot" ]];then disk=lu4.raw;fi
    fi
    read -r sector count < <(jq -er --arg p "$part" --argjson unit "$unit" '.partitiontable | select(.sectorsize==$unit) | .partitions[]|select(.name==$p)|[.start,.size]|@tsv' "$disk.table")
    (( $(stat -Lc%s "$src") <= count*unit ))
    if (( factory_split ));then
        case $part in
            boot_*|dtbo_*|init_boot_*|vendor_boot_*|vbmeta_*|recovery_*)
                jq -e --arg p "$part" --argjson size "$((count*unit))" '.partitions[$p]==$size' "$geometry" >/dev/null;;
            *) (( $(stat -Lc%s "$src") == count*unit ));;
        esac
    fi
    if (( ufs_test ));then
        case $part in
            metadata) meta_start=$((sector*unit));meta_end=$(((sector+count)*unit));;
            fedora_fixture) linux_start=$((sector*unit));;
            persist) persist_start=$((sector*unit));;
            qmcs|spunvm) fat_state+=("$((sector*unit+37))");;
        esac
    fi
    dd if="$src" of="$disk" bs=1M seek="$((sector*unit))" oflag=seek_bytes conv=notrunc,sparse status=none
done
if (( factory_soc ));then
    ssd=$(jq -er --argjson unit "$boot_unit" '.partitiontable | select(.sectorsize==$unit) |
        [.partitions[] | select(.name=="ssd")] |
        select(length==1 and .[0].size*$unit==32768) | .[0].start' boot.raw.table)
    dd if=boot.raw bs="$boot_unit" skip="$ssd" count=$((32768/boot_unit)) status=none |cmp -n 32768 - /dev/zero
fi
check_lu0() {
    # Signed init mounts F2FS metadata. Compare every other byte with
    # the expected post-boot contents, including both GPT copies.
    if [[ $1 != signed ]];then
        cmp -s lu0.raw write-layer/active.raw
        return
    fi
    cmp -s -n "$meta_start" write-layer/expected.raw write-layer/active.raw &&
        cmp -s -i "$meta_end" write-layer/expected.raw write-layer/active.raw
}
report_lu0() {
    local name sector count start length
    while read -r name sector count;do
        start=$((sector*unit))
        length=$((count*unit))
        if ! cmp -s -i "$start" -n "$length" lu0.raw write-layer/active.raw;then
            echo "$name changed (start $start)"
            if [[ $name != metadata ]];then
                cmp -l -i "$start" -n "$length" lu0.raw write-layer/active.raw | head -32 || :
            fi
        fi
    done < <(jq -r '.partitiontable.partitions[]|[.name,.start,.size]|@tsv' lu0.raw.table)
}
if (( ufs_test ));then
    # bootloader_message_core.h, SYSTEM_SPACE_OFFSET_IN_MISC and
    # InitMiscVirtualAbMessageIfNeeded, version 2, little endian 0x56740ab0.
    misc=$(jq -er '.partitiontable.partitions[]|select(.name=="misc" and .size==1024)|.start' lu0.raw.table)
    ab_offset=$((misc*unit+32768))
    cp -L --reflink=auto --sparse=always lu0.raw write-layer/expected.raw
    printf '\x02\xb0\x0a\x74\x56' | dd of=write-layer/expected.raw bs=1 seek="$ab_offset" conv=notrunc status=none
    # These two empty FAT16 fixtures are mounted rw until QEMU stops.
    # Linux fat_set_state sets FAT_STATE_DIRTY in each FAT16 boot sector.
    [[ ${#fat_state[@]} == 2 ]]
    for offset in "${fat_state[@]}";do
        printf '\x01' | dd of=write-layer/expected.raw bs=1 seek="$offset" conv=notrunc status=none
    done
    if [[ -n $tee_overlay ]];then
        ssd=$(jq -er '.partitiontable.partitions[12] | select(.name=="ssd" and .size==8) | .start' lu0.raw.table)
        (( ssd*unit > persist_start ))
        dd if=lu0.raw bs="$unit" skip="$ssd" count=8 status=none |cmp -n 32768 - /dev/zero
        cp --reflink=auto --sparse=always write-layer/expected.raw write-layer/active.raw
        printf X | dd of=write-layer/active.raw bs=1 seek="$((ssd*unit))" conv=notrunc status=none
        if check_lu0 signed;then echo 'Undetected synthetic SSD change' >&2;exit 1;fi
        rm write-layer/active.raw
    fi
    (( meta_start > 0 && meta_end <= misc*unit && ab_offset+64 < linux_start && linux_start < persist_start ))
    for start in "$linux_start" "$persist_start";do
        # Corrupt one byte of ext4 magic and prove the comparison notices.
        cp --reflink=auto --sparse=always write-layer/expected.raw write-layer/active.raw
        printf '\0' | dd of=write-layer/active.raw bs=1 seek="$((start+1080))" conv=notrunc status=none
        if check_lu0 signed;then echo 'Undetected ext4 change' >&2;exit 1;fi
        rm write-layer/active.raw
    done
fi
sha256sum "${disks[@]}" >disk.sha256
cases=(discover mismatch signed)
kernel_args=()
if (( standalone ));then
    cases=(mismatch signed)
    kernel_args=(-append 'console=ttyAMA0 bootconfig printk.devkmsg=on')
    # The full vendor init changes the console log level during early-init.
    # Keep the guest serial trace visible without altering the vendor image.
    if (( penguin_full ));then kernel_args[1]+=' ignore_loglevel';fi
    # QEMU virt allocates the single virtio disk on the last MMIO bus.
    # The UUID probe returns an empty controller for this non-PCI path.
    if (( !factory_soc ));then
        "$qemu" -machine "$machine,dumpdtb=virt.dtb" -cpu max -smp 2 -m 1536M \
            -accel tcg -nodefaults -display none -monitor none -nic none
    fi
    if (( factory_soc ));then
        node=1d84000
        transport=usb
        compatible=generic-xhci
        name=ufshc
    else
        node=$(fdtget -l virt.dtb / |sed -n 's/^virtio_mmio@//p' |sort -r |head -1)
        transport=virtio_mmio
        compatible=virtio,mmio
        name=$transport
        [[ $node == a003e00 ]]
    fi
    controller=$node.$name
    if (( soc_guest ));then
        # Model init.target.rc's /dev/block/platform/soc/<controller>.
        # Keep the guest MMIO address, interrupt and device type intact.
        dtc -q -I dtb -O dts virt.dtb |awk -v node="$node" -v name="$name" -v transport="$transport" '
            $1==transport "@" node && $2=="{" {
                print "soc { compatible = \"simple-bus\"; #address-cells = <2>; #size-cells = <2>; ranges;"
                $1=name "@" node
                copy=1
            }
            {print}
            copy && /^[[:space:]]*};$/ {print "};"; copy=0; n++}
            END {if(n!=1 || copy)exit 1}' |dtc -q -I dts -O dtb -o soc.dtb
        [[ $(fdtget soc.dtb "/soc/$name@$node" compatible) == "$compatible" ]]
        for prop in reg interrupts;do
            before=$(fdtget -tx virt.dtb "/$transport@$node" "$prop")
            after=$(fdtget -tx soc.dtb "/soc/$name@$node" "$prop")
            [[ -n $before && $before == "$after" ]]
        done
        cp soc.dtb "$logs/"
        kernel_args+=(-dtb soc.dtb)
        controller=soc/$controller
    fi
    jq -e 'all(.partitiontable.partitions[]; .name!="linux")' boot.raw.table >/dev/null
    cp boot.raw.table "$logs/"
    if (( factory_split ));then cp lu4.raw.table lu5.raw.table "$logs/";fi
fi
if [[ $slot == b && $ufs_test == 1 ]];then cases=(wrong-slot "${cases[@]}");fi
if (( reject_ext4 ));then cases=(signed);fi
for test in "${cases[@]}";do
    cat >args <<CONFIG
uke.vm_test = "isolated-android17"
kernel.printk.devkmsg = "on"
androidboot.hardware = "qcom"
androidboot.slot_suffix = "_$slot"
androidboot.fstab_suffix = "qcom"
CONFIG
    if (( standalone )) && [[ $profile == --split-v4 ]];then
        sed -i '/^androidboot\.hardware = /d' args
        cat vendor_boot/bootconfig >>args
    fi
    if (( soc_guest ));then
        echo "androidboot.bootdevice = \"${controller#soc/}\"" >>args
    fi
    if (( ufs_test ));then
        echo 'androidboot.bootdevice = "qemu.ufshc"' >>args
        echo 'uke.vm_guard = "isolated-ufs"' >>args
    fi
    if [[ $test == signed && -n $tee_overlay ]];then
        printf '%s\n' 'kernel.tp_printk = 1' 'uke.vm_listener = "isolated-ssd"' >>args
    fi
    if [[ $test == wrong-slot ]];then
        sed -i 's/^androidboot.slot_suffix = "_b"$/androidboot.slot_suffix = "_a"/' args
    elif [[ $test == discover && $ufs_test == 1 ]];then
        uuid=$(jq -er --arg boot "boot_$slot" '.partitiontable.partitions[]|select(.name==$boot)|.uuid' lu4.raw.table)
        printf 'androidboot.boot_part_uuid = "%s"\n' "${uuid,,}" >>args
        vm_avb_args "$test"
    elif [[ $test == discover ]];then
        echo 'androidboot.boot_devices = "unmapped"' >>args
    else
        echo "androidboot.boot_devices = \"$controller\"" >>args
        vm_avb_args "$test"
    fi
    : >cfg
    if (( standalone ));then cat "$launcher" >cfg;fi
    bootconfig -a args cfg >/dev/null
    rc=0
    limit=30
    # The six physical Qualcomm partitions are absent on the virtio guest.
    # fs_mgr waits up to 20 seconds for each before moving to the next stage.
    if [[ $test == signed && $penguin_full == 1 ]];then limit=210;fi
    if [[ $test == signed && $soc_guest == 1 ]];then limit=95;fi
    if [[ $test == signed && -n $services ]];then limit=55;fi
    if [[ $test == signed && -n $softpipe ]];then limit=220;fi
    if (( ufs_test ));then
        cp -L --reflink=auto --sparse=always lu0.raw write-layer/active.raw
        cp --sparse=always lu4.raw write-layer/slots.raw
        [[ -f write-layer/active.raw && ! -L write-layer/active.raw && ! write-layer/active.raw -ef lu0.raw ]]
    fi
    # Cap the log independently of writes to the large disposable disk.
    timeout -k 3 "$limit" "$qemu" -machine "$machine" -cpu max -smp "$guest_cpus" -m 1536M \
        -accel tcg -no-reboot -nodefaults -display none -monitor none -serial stdio -nic none \
        -kernel "$dev/Image" "${kernel_args[@]}" -initrd cfg "${drives[@]}" 2>&1 | head -c 4194304 >"$logs/$test.log" || rc=$?
    [[ $rc == 0 || $rc == 124 ]]
    (( $(stat -c%s "$logs/$test.log") < 4194304 ))
    if (( ufs_test ));then
        cmp lu4.raw write-layer/slots.raw
        check_lu0 "$test" || { report_lu0 >"$logs/$test.changes";echo "$test unexpected LU 0 difference" >&2;exit 1; }
        echo "ufs: $test Fedora, persist, userdata and slot disk unchanged."
        rm write-layer/{active,slots}.raw
    fi
    sha256sum --quiet -c disk.sha256
    tr -d '\r' <"$logs/$test.log" >normalized
    if [[ $test == wrong-slot ]];then
        grep -Fxq 'vm-init: archive refused: guest vbmeta_system slot mismatch' normalized
        if grep -Eq 'executing /init|init: init first stage started!' normalized;then exit 1;fi
        echo 'PASS stale slot A bootconfig refused before Android init'
        continue
    fi
    if (( standalone ));then
        grep -Fq "Linux version $release " normalized
        grep -Fq 'Run /init as init process' normalized
        if grep -Eq 'vm-init:|Run /sbin/init|systemd\[1\]' normalized;then exit 1;fi
    else
        grep -Fxq "vm-init: kernel $release, executing /init as PID 1" normalized
    fi
    if (( ufs_test ));then
        grep -Fxq 'vm-init: Fedora and persist writes refused, userdata and LU writable' normalized
        grep -Fxq "vm-init: verified UFS vbmeta_system_$slot" normalized
        grep -Fxq 'vm-init: switched to verified Android archive on tmpfs' normalized
    fi
    grep -Fq 'init: init first stage started!' normalized
    mode=shared
    if (( standalone ));then mode=standalone;fi
    bash "$repo/boot/android17/penguin/early-modules.sh" "$mode" >early.expected
    grep -Fq "init: Loaded $(wc -l <early.expected) modules from /lib/modules/$release" normalized
    # Check the actual argument passed by Android init, including the
    # discovery and invalid AVB cases. QEMU cannot attest Qualcomm HWKM.
    awk -v expected="qcom_ice.ko with args 'use_wrapped_keys=1'" '
        /init: Loading module .*\/qcom_ice\.ko / {if (++ice != 1 || !index($0, expected)) bad=1}
        /init: Loaded kernel module .*\/qcom_ice\.ko$/ {ready=ice}
        /init: Loading module .*\/ufs-qcom\.ko / {if (!ready || ++ufs != 1) bad=1}
        END {exit bad || !ufs}' normalized
    sed -n 's@^.*init: Loaded kernel module /lib/modules/[^/]*/\(kernel/.*\.ko\)$@\1@p' normalized >loaded
    sort loaded |cmp - <(sort early.expected)
    if (( standalone ));then
        grep -E '/(nvmem_qcom-spmi-sdam|nvmem-reboot-mode|qcom-pon)\.ko$' loaded |cmp - <(tail -3 early.expected)
    fi
    if [[ $test == discover ]]; then
        if (( ufs_test ));then
            controller=$(sed -nE 's@^.*init: Boot device ([a-f0-9]+\.pcie)/pci[^ ]+:4 found via partition UUID.*@\1@p' normalized)
            [[ $controller =~ ^[a-f0-9]+\.pcie$ ]]
            [[ $(sed -n 's/^.*partition(s) not found after polling timeout: //p' normalized) == "metadata, super, vbmeta_system_$slot" ]]
            grep -Fq 'Failed to create devices required for first stage mount' normalized
            if grep -Fq "Switching root to '/system'" normalized;then exit 1;fi
            echo 'PASS boot UUID alone cannot reach the second UFS logical unit'
            continue
        fi
        controller=$(sed -nE 's@^vm-init: virtual disk \.\./\.\./devices/platform/([a-f0-9]+\.virtio_mmio)/virtio[0-9]+/block/vda.*@\1@p' normalized)
        [[ $controller =~ ^[a-f0-9]+\.virtio_mmio$ ]]
        continue
    fi
    if (( reject_ext4 ));then
        grep -Fq "Invalid f2fs superblock on '/dev/block/by-name/metadata'" normalized
        if grep -Eq 'target=/(metadata|data),type=.*\)=0: Success' normalized;then exit 1;fi
    else
        grep -Fq 'target=/metadata,type=f2fs)=0: Success' normalized
    fi
    for part in "${logical[@]}";do grep -Fq "Created logical partition ${part}_$slot on device /dev/block/dm-" normalized;done
    if [[ $slot == b ]] && grep -Eq 'Created logical partition .*_a on device' normalized;then exit 1;fi
    if [[ $test == signed ]];then
        if grep -E 'Built verity table: .*check_at_most_once' normalized;then exit 1;fi
        if [[ -n $penguin_images ]];then
            grep -Fq 'Returning avb_handle with status: Success' normalized
            grep -Fq "Switching root to '/system'" normalized
            [[ $(grep -c 'Built verity table: .* sha256 .* restart_on_corruption' normalized) == 7 ]]
            for part in "${logical[@]}";do
                grep -Eq "__mount\(source=/dev/block/dm-[0-9]+,target=/$part,type=(erofs|ext4)\)=0: Success" normalized
            done
            grep -Fq 'init: Opening SELinux policy' normalized
            grep -Fq 'init: Loading SELinux policy' normalized
            grep -Eq 'enforcing=1 .*enabled=1 .*res=1' normalized
            grep -Fq 'init: init second stage started!' normalized
            if (( penguin_full ));then
                if grep -E 'VINTF parse error|NULL VINTF MANIFEST' normalized;then exit 1;fi
                for manifest in Device Framework;do
                    grep -Fq "get${manifest}HalManifest: Successfully processed VINTF information" normalized
                done
                if (( soc_guest ));then
                    for p in persist "modem_$slot" "dsp_$slot" "bluetooth_$slot" qmcs spunvm;do
                        grep -Eq "__mount\(source=/dev/block/bootdevice/by-name/$p,target=.*\)=0: Success" normalized
                    done
                    grep -Fq 'android.hardware.boot-service.qti: IBootControl AIDL service running' normalized
                    if grep -Eq "Service 'vendor.boot-qti' .* (received|exited)|avc: +denied.*hal_bootctl_default|Could not read merge status" normalized;then exit 1;fi
                    if (( factory_soc ));then
                        bash "$repo/tests/boot-dispatch/android17-penguin-modprobe.sh" --factory \
                            "$logs/vendor-storage.json" vendor.modprobe dlkm/modules.load "$logs/$test.log"
                        grep -Eq 'init: Loaded kernel module .*/tee/qcomtee/qcomtee.ko$' normalized
                        grep -Fq "started service 'vendor.qseecomd' has pid" normalized
                        grep -Fq "started service 'vendor.keymint-qti' has pid" normalized
                        if grep -Eq 'avc: +denied.*(vendor_ssd_block_device|vendor_bsg_device|tee_device|vendor_sysfs_uke_tee|vendor_tee_listener_prop)' normalized;then exit 1;fi
                        grep -Fq '[sda] Attached SCSI disk' normalized
                        grep -Eq "\\[sda\\] [0-9]+ ${boot_unit}-byte logical blocks" normalized
                        if (( factory_split ));then
                            for mapping in 0:sda 4:sde 5:sdf;do
                                grep -Eq "sd 0:0:0:${mapping%:*}: \\[${mapping#*:}\\] [0-9]+ 4096-byte logical blocks" normalized
                            done
                            grep -Fq 'sda: sda2 sda12 sda17 sda18 sda21 sda31 sda32' normalized
                            grep -Fq 'sde: sde6 sde7 sde9 sde11 sde14 sde15 sde21 sde22 sde24 sde26 sde34 sde35 sde37 sde39 sde42 sde43 sde49 sde51 sde53 sde64' normalized
                            grep -Fq 'sdf: sdf7' normalized
                        fi
                        grep -Fq "started service 'prng_seeder' has pid" normalized
                        grep -Fq 'hal_bootctl_default:s0) Found android.hardware.boot.IBootControl/default' normalized
                        grep -Fq 'Calling: /system/bin/vdc checkpoint needsCheckpoint' normalized
                        grep -Fq 'Calling: /system/bin/vdc cryptfs mountFstab /dev/block/bootdevice/by-name/userdata /data' normalized
                        if grep -Eq "IsSlotMarkedSuccessful.*failed|gpt-utils: .*Failed|bootcontrolhal: .*Failed to get disk info|prng_seeder: (Hanging forever|launch terminated)|init: Service 'prng_seeder' |HWRNG read failed" normalized;then exit 1;fi
                        if (( reject_ext4 ));then
                            grep -Fq 'vold: Failed to create /metadata/vold: Read-only file system' normalized
                            grep -Fq 'vold: read_key failed in mountFstab' normalized
                            grep -Eq 'vdc: Command: cryptfs mountFstab .* /data .*Failed:' normalized
                            echo 'PASS negative test only. Ext4 metadata rejected and encrypted data unavailable.'
                        else
                            echo 'PASS signed factory guest reached the encrypted data mount request'
                        fi
                    fi
                    echo 'PASS six isolated mounts and Boot Control registration. No physical slot result.'
                fi
            fi
            grep -Eq 'apexd-bootstrap: Activated [1-9][0-9]* packages' normalized
            grep -Eq "Service 'apexd-bootstrap' .*exited with status 0 " normalized
            for service in logd lmkd servicemanager hwservicemanager vold;do
                grep -Eq "started service '$service' has pid [1-9]" normalized
                if grep -Eq "Service '$service' .* (received SIG|exited)" normalized;then exit 1;fi
            done
            if grep -Eq 'Kernel panic|InitFatalReboot|verity: .*corrupted|Failed to setup verity|enforcing=0 old_enforcing=1' normalized;then exit 1;fi
            echo 'PASS PenguinOS framework verified and second stage started with enforcing SELinux'
            if [[ -n $services ]];then
                for hal in Device Framework;do
                    grep -Fq "servicemanager: get${hal}HalManifest: Successfully processed VINTF information" normalized
                done
                if (( ufs_test ));then
                    if [[ -n $tee_overlay ]];then
                        bash "$repo/tests/boot-dispatch/android17-penguin-listener.sh" "$logs/$test.log"
                    fi
                    loader=vendor.uke-display-modules
                    if [[ -n $vendor_shell ]];then loader=vendor.modprobe;fi
                    bash "$repo/tests/boot-dispatch/android17-penguin-modprobe.sh" "$loader" dlkm/modules.load "$logs/$test.log"
                    # Android can report mount_all success after a failed mount.
                    for mount in persist,/mnt/vendor/persist,ext4 "modem_$slot,/vendor/firmware_mnt,vfat" \
                                 "dsp_$slot,/vendor/dsp,ext4" "bluetooth_$slot,/vendor/bt_firmware,vfat" \
                                 qmcs,/mnt/vendor/qmcs,vfat spunvm,/mnt/vendor/spunvm,vfat;do
                        IFS=, read -r name target type <<<"$mount"
                        pattern="__mount(source=/dev/block/bootdevice/by-name/$name,target=$target,type=$type)"
                        [[ $(grep -Fc "$pattern" normalized) == 1 ]]
                        grep -Fq "$pattern=0: Success" normalized
                    done
                    echo 'PASS six early vendor mounts and unchanged Fedora, persist and slot contents'
                    if [[ -n $graphics_out ]];then
                        check_penguin_graphics || graphics_rc=$?
                        if (( graphics_rc ));then echo "Graphics test failed ($graphics_rc)" >&2;fi
                    fi
                    check_vm_bootctl
                else
                    check_vm_bootctl --mount-all
                    check_vm_data
                fi
            fi
        else
            check_vm_mounts
        fi
    else
        grep -Fq 'vbmeta digest mismatch' normalized
        grep -Fq "Failed to setup verity for '/system'" normalized
        if grep -Fq "Switching root to '/system'" normalized;then exit 1;fi
        echo 'PASS incorrect AVB digest rejected before switching root'
    fi
done
sha256sum --quiet -c "$logs/inputs"
exit "$graphics_rc"
