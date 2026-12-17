#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC only. Use the reviewed transport without importing another ROM's policy.
set -Eeuo pipefail
export LC_ALL=C
umask 077
here=$(cd -- "$(dirname -- "$0")" && pwd)/qtee
base=vendor/uke/qtee
common=vendor/xiaomi/sm8635-common
fail() { echo "PenguinOS QTEE: $*" >&2; exit 1; }
verify_transport() (
    cd "$1"
    sha256sum --strict -c --quiet "$here/transport.sha256"
    for rc in vendor/etc/init/android.hardware.{security.keymint,gatekeeper}-service-qti.rc;do
        grep -Fxq '    setenv UKE_QTEE_REQUIRE_LISTENERS 1' "$rc"
    done
)
prepare() {
    local source dest path sum
    source=$(realpath -e "$1")
    dest=$(realpath -e "$(dirname "$4")")/$(basename "$4")
    [[ ! -e $dest && ! -L $dest ]] || fail 'output already exists'
    # The original private receipt covers provenance and the signed RPM digest.
    echo "624acee7a518e4251328f808832b5d82b4e85c7fd4d3c1fcab7bfc8dcf17ff7a  $source/SHA256SUMS" | sha256sum --strict -c --quiet -
    (cd "$source";sha256sum --strict -c --quiet SHA256SUMS)
    verify_transport "$source"
    tmp=$(mktemp -d "$(dirname "$dest")/.qtee.XXXXXXXX")
    trap 'if [[ -d $tmp ]];then find "$tmp" -depth -delete;fi' EXIT
    while read -r sum path;do
        [[ $(realpath -e "$source/$path") == "$source/$path" && -f $source/$path ]]
        install -Dm644 "$source/$path" "$tmp/$path"
    done <"$here/transport.sha256"
    chmod 755 "$tmp/vendor/bin/qseecomd"
    install -m755 "$here/../vendor_modprobe.sh" "$tmp/vendor/bin/"
    install -m644 "$here/Android.bp.in" "$tmp/Android.bp"
    cp -R "$here/sepolicy" "$tmp/"
    bash "$here/../display-firmware.sh" stage "$2" "$3" "$tmp"
    verify_transport "$tmp"
    mv -nT "$tmp" "$dest"
    [[ ! -e $tmp ]]
}
apply_inputs() {
    # Called after the normal FM, namespace and ONNX transformations.
    local save=$1 lock=$here/../../../initramfs/android/evolutionx-uke-20260821-qtee.json
    local sum path
    [[ -d $base && ! -L $base && ! -L $common && -d $save ]]
    [[ -z $(find "$base" ! -type f ! -type d -print -quit) ]]
    verify_transport "$base"
    bash "$here/../display-firmware.sh" verify "$base"
    cmp "$here/Android.bp.in" "$base/Android.bp"
    cmp "$here/../vendor_modprobe.sh" "$base/vendor/bin/vendor_modprobe.sh"
    diff -r --no-dereference "$here/sepolicy" "$base/sepolicy"
    sha256sum --strict -c --quiet - <<SUM
3bdef2234cfe91500880b97b2125649ddd5f798eb7c32878e761fa7c2ed5b5e1  $lock
8e3bb6ddc1a7494ac97b54941533a2361a7d0705fd84efa3cfb65d5899baa197  $save/0.next
5a3b1007896534aa3b3456fc15d1458d66ab77369648bc6fcd55f57a80a619ed  $save/3.next
185433456d21b0538befcc123ee1eebd8592ec7b671cd0d03a574fc66046da96  $save/4.next
84304f744c14bfccf8423c9661950e366529bde82412aa754e62dbf0ef3b8b0b  $common/proprietary/vendor/etc/ueventd.rc
e2e6515034391bce6887cb6014ef957505461547692895510efbac901b73ed60  device/uke/penguin/aospa_uke_senemos.mk
SUM
    # The HIDL 4.1 library is built by hardware/interfaces for this target.
    # Never take the reference binary or conflate it with the Xiaomi blobs.
    jq -er '.transport | (.vendor_files|to_entries[]|select(.key!="lib64/android.hardware.keymaster@4.1.so")|.value+"  "+.key),
           (.listener_files|to_entries[]|.value+"  lib64/"+.key)' "$lock" > "$save/new"
    [[ $(wc -l <"$save/new") == 21 ]]
    while read -r sum path;do
        path=$common/proprietary/vendor/$path
        [[ $(realpath -e "$path") == "$PWD/$path" && -f $path ]]
        echo "$sum  $path" | sha256sum --strict -c --quiet -
    done <"$save/new"
    grep -Fxq '    name: "android.hardware.keymaster@4.1",' hardware/interfaces/keymaster/4.1/Android.bp
    [[ ! -e $common/proprietary/vendor/lib64/android.hardware.keymaster@4.1.so ]]
    sed -E 's/^PRODUCT_BUILD_(VENDOR|ODM)_IMAGE := false$/PRODUCT_BUILD_\1_IMAGE := true/' \
        device/uke/penguin/aospa_uke_senemos.mk >"$save/30.next"
    [[ $(grep -c 'IMAGE := true$' "$save/30.next") == 2 ]]
    cat >> "$save/0.next" <<'BOARD'
BOARD_VENDOR_SEPOLICY_DIRS += vendor/uke/qtee/sepolicy
BOARD_AVB_VENDOR_ADD_HASHTREE_FOOTER_ARGS += --hash_algorithm sha256
BOARD_AVB_ODM_ADD_HASHTREE_FOOTER_ARGS += --hash_algorithm sha256
BOARD
    # Retain the original sh_binary name, destination and init service.
    # Its stock loader searches only the root of lib/modules.
    grep -Fxq '    vendor_modprobe \' "$save/4.next"
    # Only the two binaries that switch transport need new DT_NEEDED lists.
    # All service names, package selections and ELF checks remain in place.
    awk '
        /^    src: "proprietary\/vendor\/bin\/vendor_modprobe[.]sh",$/ {
            print "    src: \":uke_senemos_modprobe\","
            loader++
            next
        }
        /^    name: "qseecomd",$/ {daemon=1}
        /^    name: "libkeymasterdeviceutils",$/ {client=1}
        /^}$/ {daemon=0;client=0}
        daemon && /"proprietary\/vendor\/bin\/qseecomd"/ {
            sub(/proprietary\/vendor\/bin\/qseecomd/,":uke_qtee_daemon"); a++
        }
        client && /"proprietary\/vendor\/lib64\/libkeymasterdeviceutils.so"/ {
            sub(/proprietary\/vendor\/lib64\/libkeymasterdeviceutils[.]so/,":uke_qtee_keymaster"); b++
        }
        # The client brings in libminkdescriptor at runtime. Soong also
        # needs its exports directly to check TimedRetryForwarder_new.
        client && /"libminkdescriptor",/ {print "                \"libukeqtee-client\","; c++}
        daemon && /shared_libs: \[/ {
            print
            print "                \"libminkadaptor\","
            print "                \"libc\","
            print "                \"libm\","
            print "                \"libdl\","
            print "                \"liblog\","
            while (getline > 0 && $0 !~ /^            \],/) {}
            d++
        }
        {print}
        END{if(a!=1 || b!=1 || c!=1 || d!=1 || loader!=1)exit 1}' "$save/3.next" >"$save/new"
    cat "$here/modules.bp.in" >>"$save/new"
    mv -fT "$save/new" "$save/3.next"
    sed -i -E 's|vendor/xiaomi/sm8635-common/proprietary/vendor/etc/(ueventd[.]rc:)|vendor/uke/qtee/vendor/etc/\1|;
        s#vendor/xiaomi/sm8635-common/proprietary/vendor/etc/init/(android[.]hardware[.](gatekeeper|security[.]keymint)-service-qti[.]rc:)#vendor/uke/qtee/vendor/etc/init/\1#' "$save/4.next"
    # Select the kernel init copy with the direct firmware path before
    # vendor.modprobe. All storage actions and service declarations stay pinned.
    sed -i 's|vendor/xiaomi/sm8635-common/proprietary/vendor/etc/init/hw/init[.]qti[.]kernel[.]rc:|vendor/uke/qtee/vendor/etc/init/hw/init.qti.kernel.rc:|' "$save/4.next"
    [[ $(grep -Fc 'vendor/uke/qtee/vendor/etc/' "$save/4.next") == 4 ]]
    bash "$here/../display-firmware.sh" make >>"$save/4.next"
    printf '\nPRODUCT_PACKAGES += libqcomtee libminkadaptor libukeqtee-client\n' >> "$save/4.next"
}
verify_output() (
    cd "$1"
    verify_transport .
    bash "$here/../display-firmware.sh" verify .
    local ctx=vendor/etc/selinux/vendor_file_contexts
    # Check exact expressions as well as the xattrs in the final image.
    # A broader pattern could grant firmware_load to unrelated files.
    [[ $(grep -c 'u:object_r:vendor_uke_display_fw:s0' "$ctx") == 5 ]]
    diff -u <(awk '$NF=="u:object_r:vendor_uke_display_fw:s0" {print $1,$NF}' "$here/sepolicy/file_contexts" | sort) \
            <(awk '$NF=="u:object_r:vendor_uke_display_fw:s0" {print $1,$NF}' "$ctx" | sort)
    cmp "$here/../vendor_modprobe.sh" vendor/bin/vendor_modprobe.sh
    [[ -x vendor/bin/vendor_modprobe.sh && -x vendor/bin/sh && -x vendor/bin/toolbox ]]
    grep -Fxq 'service vendor.modprobe /vendor/bin/vendor_modprobe.sh' vendor/etc/init/hw/init.qti.kernel.rc
    grep -Fxq '    wait_for_prop vendor.all.modules.ready 1' vendor/etc/init/hw/init.qti.kernel.rc
    grep -Eq '^vendor[.]all[.]modules[.]ready +u:object_r:vendor_modprobe_prop:s0$' vendor/etc/selinux/vendor_property_contexts
    local props=() prop
    for prop in vendor/{,etc/}build.prop odm/{,etc/}build.prop;do
        if [[ -s $prop ]];then props+=("$prop");fi
    done
    [[ -s vendor/build.prop || -s vendor/etc/build.prop ]]
    awk -F= '$1=="ro.vendor.qti.load_dlkm.service" && $2!="" {exit 1}' "${props[@]}" ||
        fail 'alternate module loader enabled'
    # The pinned Gatekeeper init service stays disabled until this trigger.
    awk -F= '$1=="vendor.gatekeeper.is_security_level_spu" {
                 if ($0!="vendor.gatekeeper.is_security_level_spu=0") exit 1
                 enabled++
             } END {if (enabled!=1) exit 1}' "${props[@]}" ||
        fail 'missing or conflicting Gatekeeper selector'
    local keymaster=vendor/lib64/android.hardware.keymaster@4.1.so
    local file service path lock=$here/../../../initramfs/android/evolutionx-uke-20260821-qtee.json
    local policy=vendor/etc/selinux/vendor_sepolicy.cil
    for file in "$keymaster" vendor/lib64/{libqtikeymint,libkeymasterdeviceutils,libminkadaptor,libqcomtee,libukeqtee-client}.so \
            vendor/bin/qseecomd vendor/bin/hw/android.hardware.{gatekeeper,security.keymint}-service-qti;do
        [[ -s $file && ! -L $file ]]
        readelf -hW "$file" | grep -Eq 'Machine: +AArch64$'
    done
    readelf -dW vendor/lib64/libukeqtee-client.so | grep -F 'Shared library: [libminkdescriptor.so]' >/dev/null
    nm -D --defined-only vendor/lib64/libminkdescriptor.so | grep -F ' T _Z23TimedRetryForwarder_newmm6ObjectPS_' >/dev/null
    readelf -dW "$keymaster" | grep -Fq 'Library soname: [android.hardware.keymaster@4.1.so]'
    readelf -dW "$keymaster" | grep -Fq 'Shared library: [android.hardware.keymaster@4.0.so]'
    readelf --dyn-syms --wide "$keymaster" | awk '$7!="UND" && $8 ~ /keymaster4V4_116IKeymasterDevice8castFrom/ {found=1} END{exit !found}'
    readelf -dW vendor/lib64/libqtikeymint.so | grep -Fq 'Shared library: [android.hardware.keymaster@4.1.so]'
    # These remain Xiaomi inputs. Verify installed files after Soong,
    # including the init service and the runtime-loaded listener providers.
    jq -er '.transport |
        (.vendor_files|to_entries[]|select(.key=="etc/init/qseecomd.rc" or
            (.key|startswith("bin/hw/")) or .key=="lib64/libQSEEComAPI.so" or
            .key=="lib64/libminkdescriptor.so" or .key=="lib64/libqtikeymint.so" or
            .key=="lib64/hw/libqtigatekeeper.so")|.value+"  vendor/"+.key),
        (.listener_files|to_entries[]|.value+"  vendor/lib64/"+.key)' "$lock" |
        sha256sum --strict -c --quiet -
    # Android ueventd uses the sysfs basename for BSG devices. Fedora's
    # /dev/bsg hierarchy does not describe their Android device paths.
    awk 'BEGIN {
             required["/dev/block/platform/soc/1d84000.ufshc/by-name/ssd"]="vendor_ssd_block_device"
             required["/dev/ufs-bsg.*"]="vendor_bsg_device"
             required["/dev/0:0:0:49476"]="vendor_bsg_device"
             required["/dev/0:0:0:4"]="vendor_ufs_lun4_bsg_device"
         }
         $1 in required {
             if ($2!="u:object_r:" required[$1] ":s0") exit 1
             seen[$1]++
         }
         END {for (path in required) if (seen[path]!=1) exit 1}' "$ctx" ||
        fail 'missing or conflicting UFS listener label'
    grep -Eq '^/dev/tee\[0-9\][+] +u:object_r:tee_device:s0$' vendor/etc/selinux/vendor_file_contexts
    grep -Eq '^vendor[.]sys[.]listeners[.]registered +u:object_r:vendor_tee_listener_prop:s0$' vendor/etc/selinux/vendor_property_contexts
    grep -Fxq '(allow tee_202604 vendor_tee_listener_prop (property_service (set)))' "$policy"
    for service in vendor_hal_gatekeeper_qti vendor_hal_keymint_qti;do
        grep -Fxq "(allow $service vendor_tee_listener_prop (file (read getattr map open)))" "$policy"
    done
    for path in /class/tee /devices/virtual/tee;do
        grep -Eq "^\\(genfscon sysfs \"?$path\"? .*vendor_sysfs_uke_tee " "$policy"
    done
    grep -Fxq '(type vendor_sysfs_uke_tee)' "$policy"
    # Primary and render minors resolve to this platform device. Neither
    # discovery rule should label all GPU controls or the rest of sysfs.
    local gpu=/devices/platform/soc/3d00000.qcom,kgsl-3d0
    grep -Fxq "(genfscon sysfs \"$gpu/uevent\" file (u object_r sysfs_gpu ((s0) (s0))))" "$policy"
    grep -Fxq "(genfscon sysfs \"$gpu/drm\" dir (u object_r sysfs_gpu ((s0) (s0))))" "$policy"
    [[ $(grep -c '^[(]genfscon sysfs .* object_r sysfs_gpu ' "$policy") == 2 ]]
    [[ -s odm/etc/selinux/precompiled_sepolicy ]]
    for path in plat system_ext product;do
        local origin=$path
        if [[ $path == plat ]];then origin=system;fi
        file=${path}_sepolicy_and_mapping.sha256
        cmp "$origin/etc/selinux/$file" "odm/etc/selinux/precompiled_sepolicy.$file"
    done
    echo 'Verified ARM64 QTEE inputs, listener files, Keymaster ABI markers and policy pairing.'
)
# Verify the default AIDL instances in the installed device manifest and
# Xiaomi fragment. Version 1 is implicit for unversioned AIDL entries.
require_instance() {
    local file=$1 package=$2 interface=$3 version=$4 selector valid
    [[ -s $file && -f $file && $(realpath -e "$file") == "$PWD/$file" ]] || fail "missing staged $file"
    selector="/manifest[@type='device']/hal[name='android.hardware.$package']/fqname[.='$interface/default']"
    valid="@format='aidl' and not(@override='true') and count(name)=1 and
        ((count(version)=1 and version='$version') or (not(version) and $version=1))"
    [[ $(xmllint --nonet --xpath "count($selector)=1 and $selector/parent::hal[$valid]" "$file") == true ]] ||
        fail "missing or conflicting VINTF $interface"
}
# Compare the actual raw ext4 payload to the checked staging tree. Never
# mount a filesystem or use host ownership as Android delivery evidence.
verify_images() (
    local raw dir path part file mode gid label image
    local lock=$here/../../../initramfs/android/evolutionx-uke-20260821-qtee.json
    raw=$(realpath -e "$2")
    cd "$1"
    verify_output . >&2
    # Android imports both rule files. The vendor digest is part of
    # transport.sha256. The paired ODM file must not redirect BSG or TEE.
    echo '23205642da85c49bb3fc5216fc702ebcd6fbbb6faad853400b5c9de3ffd3694c  odm/etc/ueventd.rc' |
        sha256sum --strict --quiet -c -
    [[ -s vendor/build.prop && -s odm/etc/build.prop ]] || fail 'missing Uke build properties'
    local manifest=vendor/etc/vintf/manifest.xml
    local keymint=vendor/etc/vintf/manifest/android.hardware.security.keymint-service-qti.xml
    require_instance "$manifest" gatekeeper IGatekeeper 1
    require_instance "$keymint" security.keymint IKeyMintDevice 3
    require_instance "$keymint" security.keymint IRemotelyProvisionedComponent 3
    require_instance "$keymint" security.sharedsecret ISharedSecret 1
    require_instance "$keymint" security.secureclock ISecureClock 1
    dir=$(mktemp -d)
    trap 'find "$dir" -depth -delete' EXIT
    jq -er '.transport | (.vendor_files|keys[]|"vendor/"+.),
        (.listener_files|keys[]|"vendor/lib64/"+.)' "$lock" >"$dir/paths"
    awk '{print $2}' "$here/transport.sha256" >>"$dir/paths"
    printf '%s\n' "$manifest" "$keymint" odm/etc/ueventd.rc vendor/etc/selinux/vendor_{sepolicy.cil,file_contexts,property_contexts} \
        odm/etc/selinux/{odm_sepolicy.cil,precompiled_sepolicy} \
        odm/etc/selinux/precompiled_sepolicy.{plat,system_ext,product}_sepolicy_and_mapping.sha256 >>"$dir/paths"
    for file in vendor/{,etc/}build.prop odm/{,etc/}build.prop;do
        if [[ -s $file ]];then echo "$file" >>"$dir/paths";fi
    done
    sort -u "$dir/paths" >"$dir/sorted"
    read_image() {
        (ulimit -f 32768; debugfs -R "$1" /proc/self/fd/8) >"$dir/out" 2>"$dir/log"
        if grep -qv '^debugfs [0-9]' "$dir/log";then fail "cannot read $file from $part.img";fi
    }
    for part in vendor odm;do
        image=$raw/$part.img
        [[ -f $image && ! -L $image && -s $image ]]
        exec 8<"$image"
        while read -r file;do
            [[ $file == "$part/"* ]] || continue
            [[ $file =~ ^(vendor|odm)/[a-zA-Z0-9._@/-]+$ && $file != *..* ]]
            [[ -f $file && -s $file && $(realpath -e "$file") == "$PWD/$file" ]] || fail "missing staged $file"
            path=/${file#*/}
            mode=0644
            gid=0
            case "$path" in
                /bin/qseecomd) label=tee_exec;;
                /bin/hw/android.hardware.gatekeeper-service-qti) label=vendor_hal_gatekeeper_qti_exec;;
                /bin/hw/android.hardware.security.keymint-service-qti) label=vendor_hal_keymint_qti_exec;;
                /lib64/*) label=vendor_file;;
                /etc/selinux/precompiled_sepolicy|/etc/selinux/odm_sepolicy.cil) label=sepolicy_file;;
                /build.prop) mode=0600; label=vendor_file;;
                /etc/build.prop) label=vendor_configs_file; if [[ $part == odm ]];then mode=0600;fi;;
                /etc/*) label=vendor_configs_file;;
                *) fail "unexpected transport file $file";;
            esac
            if [[ $path == /bin/* ]];then mode=0755;gid=2000;fi
            read_image "stat $path"
            grep -Eq "^Inode: +[0-9]+ +Type: regular +Mode: +$mode " "$dir/out" || fail "wrong mode for $file"
            grep -Eq "^User: +0 +Group: +$gid " "$dir/out" || fail "wrong owner for $file"
            read_image "ea_get -f $dir/label $path security.selinux"
            printf 'u:object_r:%s:s0\0' "$label" | cmp -s - "$dir/label" || fail "wrong label for $file"
            unlink "$dir/label"
            read_image "cat $path"
            cmp -s "$dir/out" "$file" || fail "packaged bytes differ for $file"
            printf '%s\t%s\t%s\t%s\t%s\n' "$file" "$(sha256sum <"$dir/out" | cut -d' ' -f1)" \
                "$mode" "$gid" "$label" >>"$dir/verified"
        done <"$dir/sorted"
        exec 8<&-
    done
    cut -f1 "$dir/verified" | sort | cmp - "$dir/sorted"
    jq -Rn '[inputs | split("\t") | {key:.[0],value:{sha256:.[1],mode:.[2],
        uid:0,gid:(.[3]|tonumber),selinux_type:.[4]}}] | from_entries' <"$dir/verified"
)
case ${1:-} in
    prepare) [[ $# == 5 ]];prepare "$2" "$3" "$4" "$5";;
    apply) [[ $# == 2 ]];apply_inputs "$2";;
    verify) [[ $# == 2 ]];verify_output "$2";;
    images) [[ $# == 3 ]];verify_images "$2" "$3";;
    *) fail 'expected prepare TRANSPORT FIRMWARE STORAGE NEW_OUTPUT, apply SAVE_DIR, verify PRODUCT_OUT or images PRODUCT_OUT RAW_DIR';;
esac
