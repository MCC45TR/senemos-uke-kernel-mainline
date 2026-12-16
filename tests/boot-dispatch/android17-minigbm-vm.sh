# SPDX-License-Identifier: MIT
# ARM64 Android VM only. Load from android17-avb-vm.sh in the private tmpfs.
[[ ${BASH_SOURCE[0]} != "$0" && $PWD == /dev/shm/uke-init-vm.* && $PWD == "$work" ]] || exit 2

# Pin the ROM policy plus test-only rules and the declarations used by
# this fixture. Check the exact selected files without following extra
# paths supplied via the manifest.
check "$minigbm/precompiled_sepolicy" 15a337368cf4ed5752f1d40db0c377c402219619aeb40e6ba0a4687f441ad81e
check "$minigbm/etc/init/allocator.rc" 6399fd2e6ab2b4297a64eac9d3593d9c4dd9c0cfd12094ac75f3858f1ff7ad4e
check "$minigbm/etc/vintf/manifest/allocator.xml" 84c750101c40305411b6ef10fc608352e7751972b51f2273a37f172f2e5ee160
check "$minigbm/etc/vintf/manifest/mapper.minigbm.xml" f0ac3ccce6dc2c0e9e129cad271c92192f7e19d8b3efa7c8f88e2eb80574819f
minigbm_input() {
    local hash
    hash=$(awk -v p="$1" '$2==p {print $1}' "$minigbm/SHA256SUMS")
    [[ $hash =~ ^[0-9a-f]{64}$ ]]
    check "$minigbm/$1" "$hash"
}

minigbm_files() {
    local part=$1 path lib sum mode type
    if [[ $part == odm ]]; then
        install -m644 "$minigbm/precompiled_sepolicy" odm.fs/etc/selinux/precompiled_sepolicy
        return
    fi
    if [[ $part == system_ext ]]; then
        minigbm_input client
        install -m755 "$minigbm/client" system_ext.fs/bin/uke-allocator-client
        echo 'system_file /bin/uke-allocator-client' >> system_ext.labels
        cat >> system_ext.fs/etc/init/checkpoint.rc <<'RC'
    start vendor.graphics.allocator
    exec u:r:shell:s0 shell shell graphics -- /system/bin/sh -c "exec /system_ext/bin/uke-allocator-client"
RC
        if (( composer_test )); then
            minigbm_input composer-client
            install -m755 "$minigbm/composer-client" system_ext.fs/bin/uke-composer-client
            echo 'system_file /bin/uke-composer-client' >> system_ext.labels
            cat >> system_ext.fs/etc/init/checkpoint.rc <<'RC'
    exec u:r:shell:s0 shell shell graphics -- /system/bin/sh -c "exec /system_ext/bin/uke-composer-client"
    start surfaceflinger
RC
        fi
        return
    fi
    [[ $part == vendor ]] || return 0
    grep -Fxq 'CONFIG_DRM_VKMS=y' "$development/config"
    printf '\n/dev/dri/card0 u:object_r:vendor_uke_vkms_device:s0\n' >> vendor.fs/etc/selinux/vendor_file_contexts
    [[ $(matchpathcon -n -f vendor.fs/etc/selinux/vendor_file_contexts /dev/dri/card0) == u:object_r:vendor_uke_vkms_device:s0 ]]
    [[ $(matchpathcon -n -f vendor.fs/etc/selinux/vendor_file_contexts /dev/dri/card1) == u:object_r:graphics_device:s0 ]]
    printf '\n' >> vendor.fs/etc/selinux/vendor_service_contexts
    cat "$repo/boot/android17/msm/sepolicy/service_contexts" >> vendor.fs/etc/selinux/vendor_service_contexts
    echo 'vendor_hal_file /lib64/hw' >> vendor.labels
    for lib in android.hardware.common-V2-ndk android.hardware.graphics.common-V7-ndk \
               android.hardware.graphics.common@1.{0,1,2} android.hardware.graphics.mapper@4.0 \
               libdrm libgralloctypes libhardware; do
        path=vendor/lib64/$lib.so
        sum=$(awk -F '\t' -v p="$path" '$4==p && $3=="same_process_hal_file" {print $1}' \
            "$repo/tests/boot-dispatch/android17-vm-graphics.tsv")
        check "$inputs/graphics/$path" "$sum"
        install -m644 "$inputs/graphics/$path" "vendor.fs/lib64/"
        echo "same_process_hal_file /lib64/$lib.so" >> vendor.labels
    done
    for path in bin/hw/android.hardware.graphics.allocator-service.minigbm \
                lib64/android.hardware.graphics.allocator-V3-ndk.so \
                lib64/{libdmabufheap,libminigbm_gralloc,libminigbm_gralloc4_utils}.so \
                lib64/hw/{gralloc,mapper}.minigbm.so \
                etc/init/allocator.rc etc/vintf/manifest/{allocator,mapper.minigbm}.xml; do
        mode=0644
        case $path in
            bin/hw/*) mode=0755; type=hal_graphics_allocator_default_exec ;;
            etc/*) type=vendor_configs_file ;;
            lib64/android.hardware.graphics.allocator-V3-ndk.so) type=vendor_file ;;
            *) type=same_process_hal_file ;;
        esac
        minigbm_input "$path"
        install -Dm"$mode" "$minigbm/$path" "vendor.fs/$path"
        echo "$type /$path" >> vendor.labels
    done
    printf '\nro.hardware.gralloc=minigbm\n' >> vendor.fs/build.prop
    if (( composer_test )); then composer_files; fi
}

composer_files() {
    local lib path sum mode type
    for lib in android.hardware.drm.common-V1-ndk android.hardware.graphics.allocator-V2-ndk \
               android.hardware.graphics.allocator@{2,3,4}.0 android.hardware.graphics.mapper@{2.0,2.1,3.0} libui; do
        path=vendor/lib64/$lib.so
        read -r sum type < <(awk -F '\t' -v p="$path" '$4==p {print $1,$3}' "$repo/tests/boot-dispatch/android17-vm-graphics.tsv")
        check "$inputs/graphics/$path" "$sum"
        install -m644 "$inputs/graphics/$path" "vendor.fs/lib64/"
        echo "$type /lib64/$lib.so" >> vendor.labels
    done
    while IFS=$'\t' read -r sum mode type path; do
        [[ $path =~ ^(lib64|bin/hw|etc/init|etc/vintf/manifest)/[a-zA-Z0-9_][a-zA-Z0-9_.-]+$ ]]
        check "$minigbm/$path" "$sum"
        install -Dm"$mode" "$minigbm/$path" "vendor.fs/$path"
        echo "$type /$path" >> vendor.labels
    done < "$repo/tests/boot-dispatch/android17-vm-composer.tsv"
}

check_composer() {
    local server client sf name=android.hardware.graphics.composer3.IComposer/default
    server=$(grep -F "started service 'vendor.hwcomposer-3' has pid " normalized | awk '{print $NF}') || return 1
    sf=$(grep -F "started service 'surfaceflinger' has pid " normalized | awk '{print $NF}') || return 1
    client=$(sed -nE 's/^.*SVC_EXEC service .*uke-composer-client.* pid ([0-9]+) [(]uid 2000 gid 2000[+]1 context u:r:shell:s0[)] started.*$/\1/p' normalized) || return 1
    [[ $server =~ ^[1-9][0-9]*$ && $client =~ ^[1-9][0-9]*$ && $sf =~ ^[1-9][0-9]*$ ]] || return 1
    [[ $server != "$client" && $sf != "$server" && $sf != "$client" ]] || return 1
    grep -Fq "Caller(pid=$server,uid=1000,sid=u:r:hal_graphics_composer_default:s0) Found $name in device VINTF manifest." normalized || return 1
    grep -Fq "Caller(pid=$client,uid=2000,sid=u:r:shell:s0) Found $name in device VINTF manifest." normalized || return 1
    grep -Eq "Service 'exec [0-9]+ .*uke-composer-client[)]' [(]pid $client[)] exited with status 0 waiting" normalized || return 1
    if grep -Eq "Service '(vendor[.]hwcomposer-3|surfaceflinger)' [(]pid |CANNOT LINK EXECUTABLE|avc: +denied.*(hal_graphics_composer|surfaceflinger|uke-composer|pid=$client )|Fatal signal.*(composer|surfaceflinger)|starting service 'vendor[.]qti[.]hardware[.]display[.]composer'" normalized; then return 1; fi
    echo 'composer: remote DRM IComposer V5 answered a capability query. SurfaceFlinger started. No composition proof.'
}

check_minigbm() {
    local allocator client name
    allocator=$(grep -F "started service 'vendor.graphics.allocator' has pid " normalized | awk '{print $NF}') || return 1
    [[ $allocator =~ ^[1-9][0-9]*$ ]] || return 1
    grep -Fq "Caller(pid=$allocator,uid=1000,sid=u:r:hal_graphics_allocator_default:s0) Found android.hardware.graphics.allocator.IAllocator/default in device VINTF manifest." normalized || return 1
    client=$(sed -nE 's/^.*SVC_EXEC service .*uke-allocator-client.* pid ([0-9]+) [(]uid 2000 gid 2000[+]1 context u:r:shell:s0[)] started.*$/\1/p' normalized) || return 1
    [[ $client =~ ^[1-9][0-9]*$ && $allocator != "$client" ]] || return 1
    for name in android.hardware.graphics.allocator.IAllocator/default mapper/minigbm; do
        grep -Fq "Caller(pid=$client,uid=2000,sid=u:r:shell:s0) Found $name in device VINTF manifest." normalized || return 1
    done
    grep -Eq "Service 'exec [0-9]+ .*uke-allocator-client[)]' [(]pid $client[)] exited with status 0 waiting" normalized || return 1
    if grep -Eq "Service 'vendor[.]graphics[.]allocator' [(]pid |CANNOT LINK EXECUTABLE|avc: +denied.*(hal_graphics_allocator|vendor_uke_vkms_device|uke-allocator|mapper/minigbm|pid=$client )|Fatal signal.*allocator|starting service 'vendor[.]qti[.]hardware[.]display[.]allocator'" normalized; then return 1; fi
    echo 'minigbm: remote allocator V3 and Mapper5 served two independent buffers with pixel readback.'
}
