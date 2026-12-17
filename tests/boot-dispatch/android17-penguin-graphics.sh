# SPDX-License-Identifier: MIT
# Sourced in the disposable UFS guest only. The original signed framework
# images stay unchanged. Probe DRM before KeyMint can mount userdata.
[[ ${BASH_SOURCE[0]} != "$0" && $PWD == /dev/shm/uke-init-vm.* && $PWD == "$work" ]] || exit 2

graphics_install() {
    local src=$1 path=$2 type=$3 mode=${4:-0644}
    [[ -s $src && ! -L $src && ! -e vendor.fs/$path ]]
    install -Dm"$mode" "$src" "vendor.fs/$path"
    cmp "$src" "vendor.fs/$path"
    echo "$type /$path" >>vendor.labels
}

penguin_graphics_files() {
    local path type hash mode lib
    grep -Fxq 'CONFIG_DRM_VKMS=y' "$dev/config"
    check "$graphics_out/graphics.sha256" 1758f459fb404bef1c2c9b1272fd19aacc8e3c25c88ca01169dd64fb8756440b
    (cd "$graphics_out";sha256sum --strict --quiet -c graphics.sha256)
    grep -Fxq 'mapper/minigbm u:object_r:hal_graphics_mapper_service:s0' vendor.fs/etc/selinux/vendor_service_contexts
    echo 'same_process_hal_file /lib64/egl' >>vendor.labels
    while read -r hash path;do
        path=${path#vendor/}
        mode=0644
        case $path in
            apex/*) continue;;
            bin/hw/*) type=hal_graphics_allocator_default_exec;mode=0755;;
            lib64/*) type=same_process_hal_file;;
            *) return 1;;
        esac
        graphics_install "$graphics_out/vendor/$path" "$path" "$type" "$mode"
        check "vendor.fs/$path" "$hash"
    done <"$graphics_out/graphics.sha256"

    # Run the verified composer payload from vendor for this pre-APEX
    # test. Only the service path changes. Keep the VINTF fragment intact.
    unzip -p "$graphics_out/vendor/apex/com.android.hardware.graphics.composer.drm_hwcomposer.apex" apex_payload.img > composer.img
    check composer.img a5a2663ff1b4e0620a33ad054623405b8accde7067a000ae8cc18d97b13a5291
    avbtool verify_image --image composer.img
    path=bin/hw/android.hardware.composer.hwc3-service.drm
    debugfs -R "dump /$path composer.bin" composer.img 2>>debugfs.log
    graphics_install composer.bin "$path" hal_graphics_composer_default_exec 0755
    debugfs -R 'cat /etc/hwc3-drm.apex.rc' composer.img 2>>debugfs.log |
        sed 's@ /apex/com\.android\.hardware\.graphics\.composer/@ /vendor/@' >composer.rc
    grep -Fxq "service vendor.hwcomposer-3 /vendor/$path" composer.rc
    graphics_install composer.rc etc/init/hwc3-drm.rc vendor_configs_file
    debugfs -R 'dump /etc/vintf/drm_hwcomposer_hwc3_apex_vintf composer.xml' composer.img 2>>debugfs.log
    graphics_install composer.xml etc/vintf/manifest/hwc3-drm.xml vendor_configs_file
    for lib in android.hardware.drm.common-V1-ndk android.hardware.graphics.{allocator-V2-ndk,allocator@{2,3,4}.0,common-V7-ndk,common@1.{0,1,2},mapper@2.{0,1},mapper@{3,4}.0,composer3-V5-ndk} \
               drm_hwcomposer_atom_reporter libaconfig_storage_read_api_cc libgralloctypes libui;do
        path=lib64/$lib.so
        type=same_process_hal_file
        case $lib in
            drm_hwcomposer*|*composer3*) type=vendor_file;;
        esac
        debugfs -R "dump /$path $lib.so" composer.img 2>>debugfs.log
        graphics_install "$lib.so" "$path" "$type"
    done
    # The QTEE reference uses an earlier DMA heap ABI without the
    # BufferAllocator destructor imported by this minigbm build.
    path=lib64/libdmabufheap.so
    check "vendor.fs/$path" 51e48e5c7e70f5307864627e90d13f75ba0e0f3b81dc9bc83c0663107fa6a01f
    check "$allocator_support/$path" 68d2ab4b3ea26af6887986c91ee560ebf5a8f86219d1d6d188d7d702719736bb
    install -m644 "$allocator_support/$path" "vendor.fs/$path"
    cmp "$allocator_support/$path" "vendor.fs/$path"
    # Supply the remaining pinned Android 17 allocator test inputs.
    while read -r hash type path;do
        check "$allocator_support/$path" "$hash"
        graphics_install "$allocator_support/$path" "$path" "$type"
        check "vendor.fs/$path" "$hash"
    done <<'SUPPORT'
ec00ab2dd35b17a700b27a02e8c20908a0ac34cee9d7b0ae57dc88d5409a9d33 vendor_file lib64/android.hardware.graphics.allocator-V3-ndk.so
c85cb2bdb58a47237cf542c8915fc0a8fd2c850dc481a4be2ad9715027aa9d28 same_process_hal_file lib64/libminigbm_gralloc.so
ed3a5a7956ae984a2429394e10c2fd919e548f32642b2cd43ba8c50ce7ef480c same_process_hal_file lib64/libminigbm_gralloc4_utils.so
6399fd2e6ab2b4297a64eac9d3593d9c4dd9c0cfd12094ac75f3858f1ff7ad4e vendor_configs_file etc/init/allocator.rc
84c750101c40305411b6ef10fc608352e7751972b51f2273a37f172f2e5ee160 vendor_configs_file etc/vintf/manifest/allocator.xml
f0ac3ccce6dc2c0e9e129cad271c92192f7e19d8b3efa7c8f88e2eb80574819f vendor_configs_file etc/vintf/manifest/mapper.minigbm.xml
SUPPORT
    if [[ -n ${softpipe:-} ]];then penguin_softpipe_files;fi
    check_penguin_libraries
    mkdir installed
    ln -s ../vendor.fs installed/vendor
    bash "$repo/boot/android17/penguin/graphics-runtime.sh" installed >runtime.sha256
    (cd installed;sha256sum -c --strict --quiet ../runtime.sha256)
    printf '\n%s\n' ro.hardware.gralloc=minigbm ro.hardware.egl=mesa ro.hardware.vulkan=freedreno >>vendor.fs/build.prop
    sed -i '/^    mount_all .* --late$/i\    start vendor.graphics.allocator\n    start vendor.hwcomposer-3\n    start surfaceflinger' vendor.fs/etc/init/vm-storage.rc
    if [[ -n ${softpipe:-} ]];then
        # VKMS planes require 1:1 scanout. Keep the actual preferred mode
        # and compile shaders on demand under CPU emulation.
        echo service.sf.prime_shader_cache=false >>vendor.fs/build.prop
        sed -i "\|^    start surfaceflinger|r $repo/tests/boot-dispatch/android17-penguin-vkms.rc" vendor.fs/etc/init/vm-storage.rc
        cat >>vendor.fs/etc/init/vm-storage.rc <<'RC'

# Read only fixed diagnostic phrases from the disposable guest after
# Keystore's initial service wait. Never export full system or crash logs.
service vm-keystore-log /system/bin/sh -c "sleep 80; echo VM-KEYSTORE; logcat -d -v brief -b system -b main -s keystore2:V UkeQteeListener:E | grep -Eo 'Keystore2 is starting|Starting thread pool now|open QTEE for listener|register with QTEE for listener|Failed to construct mandatory security level TEE|Does the device have a /default Keymaster or KeyMint instance|Failed to create service android.system.keystore2.IKeystoreService/default|Terminating due to (unavailability of apex info|inaccessibility of apexd.status property|KeyMint not accepting module info|failure to set keystore.module_hash.sent property)|Failed to open database for Keystore|Failed to register service android.security.maintenance|panicked at [a-zA-Z0-9_/.-]+[.]rs:[0-9]+' | sort -u | head -n 16; echo VM-KEYSTORE-END"
    disabled
    oneshot
    console
    user shell
    group shell log
    seclabel u:r:shell:s0

service vm-graphics-log /system/bin/sh -c "echo VM-GRAPHICS && logcat -d -v brief -b main -s drmhwc:I SurfaceFlinger:V BootAnimation:V GraphicBufferAllocator:E | grep -E 'renderer  :|Found Backend|Attaching pipeline|Connecting display|Enter boot animation|bootanimation.zip is loaded|Failed to allocate' | head -n 24; echo VM-GRAPHICS-END"
    disabled
    oneshot
    console
    user shell
    group shell log
    seclabel u:r:shell:s0
RC
    fi
}

penguin_vkms_policy() {
    local compiler rules=$repo/tests/boot-dispatch/android17-penguin-vkms.cil
    compiler=$(realpath -e "${SECILC:?Set SECILC to Android host secilc}")
    (
        cd "$penguin_images"
        local files=(system/etc/selinux/{plat_sepolicy.cil,mapping/202604.cil}
                     system_ext/etc/selinux/{system_ext_sepolicy.cil,mapping/202604.cil}
                     product/etc/selinux/{product_sepolicy.cil,mapping/202604.cil}
                     vendor/etc/selinux/{plat_pub_versioned.cil,vendor_sepolicy.cil}
                     odm/etc/selinux/odm_sepolicy.cil system/etc/selinux/plat_sepolicy_genfs_202604.cil)
        "$compiler" -m -M true -G -c 30 -o "$work/base.policy" -f /dev/null "${files[@]}"
        cmp "$work/base.policy" odm/etc/selinux/precompiled_sepolicy
        "$compiler" -m -M true -G -c 30 -o "$work/vkms.policy" -f /dev/null "${files[@]}" "$rules"
    )
    sha256sum "$rules" "$compiler" >> "$logs/inputs"
}

penguin_vkms_contexts() {
    local ctx=vendor.fs/etc/selinux/vendor_file_contexts
    grep -Eq '^/dev/dri/card0 +u:object_r:graphics_device:s0$' "$ctx"
    sed -i '/^\/dev\/dri\/card0 /d' "$ctx"
    printf '\n%s\n' '/dev/dri u:object_r:vendor_uke_vkms_dir:s0' \
        '/dev/dri/card0 u:object_r:vendor_uke_vkms_device:s0' >>"$ctx"
    [[ $(matchpathcon -n -f "$ctx" /dev/dri) == u:object_r:vendor_uke_vkms_dir:s0 ]]
    [[ $(matchpathcon -n -f "$ctx" /dev/dri/card0) == u:object_r:vendor_uke_vkms_device:s0 ]]
    [[ $(matchpathcon -n -f "$ctx" /dev/dri/card1) == u:object_r:graphics_device:s0 ]]
}

# Before signing the temporary filesystem, resolve all transitive
# vendor ELF dependencies except the explicit platform LL-NDK imports.
check_penguin_libraries() {
    local lib
    readelf -dW vendor.fs/bin/hw/* vendor.fs/lib64/{*.so,egl/*.so,hw/*.so} |
        sed -nE 's/^.*Shared library: \[([^]]+)\]$/\1/p' | sort -u >needed
    grep -Fxq android.hardware.drm.common-V1-ndk.so needed || return 1
    while read -r lib;do
        case $lib in
            libbinder_ndk.so|libc.so|libdl.so|liblog.so|libm.so|libnativewindow.so|libsync.so|libvndksupport.so) continue;;
            libqtigatekeeper.so) [[ -s vendor.fs/lib64/hw/$lib ]] || return 1;;
            *) [[ $lib != */* && -s vendor.fs/lib64/$lib ]] || { echo "Missing vendor library $lib" >&2;return 1; };;
        esac
    done <needed
}

# PID 1 waits inside mount_all and may never log a dead graphics
# service's exit. Require the server-side VINTF lookups and inspect
# debuggerd output before treating a client request as progress.
check_penguin_graphics() {
    local allocator composer sf
    allocator=$(awk "/started service 'vendor[.]graphics[.]allocator' has pid /{print \$NF}" normalized)
    composer=$(awk "/started service 'vendor[.]hwcomposer-3' has pid /{print \$NF}" normalized)
    sf=$(awk "/started service 'surfaceflinger' has pid /{print \$NF}" normalized)
    [[ $allocator =~ ^[1-9][0-9]*$ && $composer =~ ^[1-9][0-9]*$ && $sf =~ ^[1-9][0-9]*$ ]] || return 1
    [[ $allocator != "$composer" && $allocator != "$sf" && $composer != "$sf" ]] || return 1
    grep -Fq "Caller(pid=$allocator,uid=1000,sid=u:r:hal_graphics_allocator_default:s0) Found android.hardware.graphics.allocator.IAllocator/default in device VINTF manifest." normalized || return 1
    grep -Fq "Caller(pid=$composer,uid=1000,sid=u:r:hal_graphics_composer_default:s0) Found android.hardware.graphics.composer3.IComposer/default in device VINTF manifest." normalized || return 1
    if grep -Eq "Service '(vendor[.]graphics[.]allocator|vendor[.]hwcomposer-3|surfaceflinger)' [(]pid |CANNOT LINK EXECUTABLE|avc: +denied.*(hal_graphics|surfaceflinger|vendor_uke_vkms)|Fatal signal|DEBUG: Cmdline: /vendor/bin/hw/" normalized;then
        return 1
    fi
    echo 'graphics: allocator and DRM composer reached the device VINTF checks.'
    if grep -Fq 'DEBUG: Cmdline: /system/bin/surfaceflinger' normalized;then
        if grep -Fq "pid: $sf, ppid: 1," normalized &&
           grep -Fq "DEBUG: Abort message: 'no suitable EGLConfig found" normalized &&
           grep -Fq 'SkiaGLRenderEngine::chooseEglConfig' normalized;then
            echo 'BLOCKED SurfaceFlinger aborted during EGL configuration. No frame or UI.' >&2
            return 3
        fi
        return 1
    fi
    if grep -Eq 'DEBUG: signal |DEBUG: Abort message:|Since .android.hardware.graphics.*could not be found' normalized;then return 1;fi
    grep -Fq "Caller(pid=$sf,uid=1000,sid=u:r:surfaceflinger:s0) Found android.hardware.graphics.composer3.IComposer/default in device VINTF manifest." normalized || return 1
    if [[ -n ${softpipe:-} ]];then check_penguin_animation "$sf" "$composer";return;fi
    echo 'graphics: SurfaceFlinger requested DRM composer. No frame or UI proof.'
}

# Apply the PC-built CPU renderer only to the disposable guest vendor
# tree. Leave the original Mesa files and the physical product intact.
penguin_softpipe_files() {
    local name file target
    check "$softpipe/softpipe.sha256" 4b71d6162498b59842af0de702b9e1832c7eea24cfa0eff4d756e9b67eed0bd2
    (cd "$softpipe";sha256sum --strict --quiet -c softpipe.sha256)
    file=libminigbm_gralloc.so
    check "$softpipe/$file" 46bf0d0a1ed88a2949de729ddd7eefdc1eb3aebab799027a4f95307b75f50d22
    install -m644 "$softpipe/$file" "vendor.fs/lib64/$file"
    cmp "$softpipe/$file" "vendor.fs/lib64/$file"
    sha256sum "$softpipe/$file" >> "$logs/inputs"
    for name in gallium_dri EGL GLESv1_CM GLESv2;do
        file=lib$name.so
        target=lib64/egl/lib${name}_mesa.so
        if [[ $name == gallium_dri ]];then target=lib64/$file;fi
        [[ -f $softpipe/$file && ! -L $softpipe/$file ]]
        cmp "$graphics_out/vendor/$target" "vendor.fs/$target"
        install -m644 "$softpipe/$file" "vendor.fs/$target"
        cmp "$softpipe/$file" "vendor.fs/$target"
        sha256sum "$softpipe/$file" >> "$logs/inputs"
    done
}

# Require a separate shell process and its successful exit for each
# observation. A log of the command being started is not its result.
check_penguin_probe() {
    local cmd=$1 job pid
    job=$(awk -v cmd="$cmd" 'index($0, "SVC_EXEC service ") && index($0, cmd) {
        sub(/^.*SVC_EXEC service /,"")
        if (sub(/ [(]uid 2000 gid 2000[+]1 context u:r:shell:s0[)] started;.*/,"")) print
    }' normalized)
    [[ -n $job && $job != *$'\n'* ]] || return 1
    [[ $job =~ ^\'exec\ [0-9]+\ \(.+\)\'\ pid\ ([1-9][0-9]*)$ ]] || return 1
    pid=${BASH_REMATCH[1]}
    grep -Fq "init: Service ${job% pid *} (pid $pid) exited with status 0 waiting" normalized || { echo "Failed guest query: $cmd" >&2;return 1; }
}

check_penguin_animation() {
    local sf=$1 composer=$2 animation probe
    animation=$(awk "/started service 'bootanim' has pid /{print \$NF}" normalized)
    [[ $animation =~ ^[1-9][0-9]*$ && $animation != "$sf" && $animation != "$composer" ]] || return 1
    grep -Fq "Control message: Processed ctl.start for 'bootanim' from pid: $sf (/system/bin/surfaceflinger)" normalized || return 1
    for probe in "$sf,uid=1000,sid=u:r:surfaceflinger" "$composer,uid=1000,sid=u:r:hal_graphics_composer_default" "$animation,uid=1003,sid=u:r:bootanim";do
        grep -Fq "Caller(pid=$probe:s0) Found mapper/minigbm in device VINTF manifest." normalized || return 1
    done
    if grep -Eq "Service 'bootanim' [(]pid |avc: +denied.*(bootanim|BootAnimation)|DEBUG: Cmdline: /system/bin/bootanimation" normalized;then return 1;fi
    check_penguin_pipeline "$sf" "$composer" "$animation" || return 1
    check_penguin_probe 'SurfaceFlinger --display-id' || return 1
    check_penguin_probe 'SurfaceFlinger --list | grep -q BootAnimation' || return 1
    echo 'graphics: SurfaceFlinger reported an HWC display and a BootAnimation layer.'
    check_penguin_probe "SurfaceFlinger --frametimeline -all" || return 1
    echo "graphics: SurfaceFlinger marked at least two BootAnimation layer updates as presented."
    check_penguin_probe "SurfaceFlinger --frametimeline -presenttime" || return 1
    echo 'graphics: boot animation reported distinct frame presentation times. No SystemUI proof.'
}

# The client can report a display even in headless fallback. Require
# output from the compositor, the actual DRM server and the animation.
check_penguin_pipeline() {
    local sf=$1 composer=$2 animation=$3
    awk -v sf="$sf" -v hwc="$composer" -v anim="$animation" '
        /^VM-GRAPHICS$/ {if (started++) exit 1; next}
        /^VM-GRAPHICS-END$/ {if (!started || done++) exit 1; next}
        !started || done {next}
        $0 ~ "^I/drmhwc +[(] *" hwc "[)]: " {
            if (index($0,"Found Backend \047generic\047 for \047Virtual-1\047 and driver \047vkms\047")) backend=1
            if (backend && index($0,"Attaching pipeline \047Virtual-1\047 to the display #0 (Primary)")) connected=1
        }
        $0 ~ "^I/SurfaceFlinger[(] *" sf "[)]: " {
            if (/renderer +: softpipe$/) cpu=1
            if (/Connecting display 0[(]HAL ID 0[)]$/ && connected) attached=1
            if (/Enter boot animation$/ && attached) entered=1
        }
        $0 ~ "^D/BootAnimation[(] *" anim "[)]: " && index($0,"/product/media/bootanimation.zip is loaded successfully") {zip=1}
        END {if (!done || !cpu || !entered || !zip) exit 1}
    ' normalized || return 1
    grep -Eq "init: Service 'vm-graphics-log' [(]pid [0-9]+[)] exited with status 0 " normalized || return 1
    echo 'graphics: matching services reported the VKMS pipeline, softpipe and product boot animation.'
}
