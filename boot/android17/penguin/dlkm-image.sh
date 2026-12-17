#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Sourced by the development and signed-core builders in private workspaces.
dlkm_list() {
    case "$1" in
        system_dlkm) cat "$repo/boot/android17/penguin/system.modules" ;;
        vendor_dlkm)
            # Senemos with modular RC needs rc-core before CEC.
            sed -e '/^kernel\/drivers\/media\/cec\/core\/cec\.ko\.zst$/i kernel/drivers/media/rc/rc-core.ko' \
                -e 's/\.zst$//' "$repo/boot/initramfs/android/uke-android17-display.modules"
            ;;
        *) return 2 ;;
    esac
}
check_module_order() {
    awk -v count="$1" 'NR==FNR {if ($1 in order) exit 1;order[$1]=NR;next}
         {p=$1; if(!sub(/:$/,"",p) || !order[p] || seen[p]++) exit 1
          for(i=2;i<=NF;i++) if(!order[$i] || order[$i]>=order[p]) exit 1}
         END {if(FNR!=count) exit 1}' "$2" "$3"
}
# fs, inventory and verified are prepared by the caller. The caller
# validates its own provenance before publishing result.
dlkm_image() (
    local partition=$1 product=$2 evidence=$3 source_record=$4
    local work=$PWD prefix count kind
    export E2FSPROGS_FAKE_TIME=1672531200
    case "$partition" in
        system_dlkm) prefix=lib/modules; count=3; kind=system_dlkm_file ;;
        vendor_dlkm) prefix=lib/modules/uke-display; count=22; kind=vendor_file ;;
        *) return 2 ;;
    esac
    [[ $(wc -l <inventory) == "$count" ]]
    dlkm_list "$partition" | cmp - inventory
    [[ -d fs && ! -L fs && -z $(find fs ! -type f ! -type d -print -quit) ]]
    cmp inventory "fs/$prefix/modules.load"
    for control in alias blocklist options preloaded softdep;do
        [[ ! -s fs/$prefix/modules.$control ]]
    done
    check_module_order "$count" inventory "fs/$prefix/modules.dep"
    { cat inventory;printf '%s\n' modules.{alias,blocklist,dep,load,options,preloaded,softdep}; } |
        sed "s|^|$prefix/|" | sort >expected
    awk -F/ '{p=$1;print p;for(i=2;i<NF;i++){p=p "/" $i;print p}}' expected | sort -u >dirs
    (cd fs;find . -type f -printf '%P\n'|sort|cmp - ../expected
     find . -mindepth 1 -type d -printf '%P\n'|sort|cmp - ../dirs
     xargs -d '\n' sha256sum <../expected >../actual)
    (cd "fs/$prefix";xargs -d '\n' sha256sum <"$work/inventory") | cmp - verified
    find fs -type d -exec chmod 755 {} +
    find fs -type f -exec chmod 644 {} +
    system=$(digest "$product/system.img")
    grep -Fxq "$system  system.img" "$product/framework.sha256"
    if [[ $partition == system_dlkm ]];then
        debugfs -R 'stat /system/lib/modules' "$product/system.img" >symlink 2>debugfs.log
        grep -Fxq 'Fast link dest: "/system_dlkm/lib/modules"' symlink
    fi
    debugfs -R 'cat /system/etc/selinux/plat_file_contexts' "$product/system.img" >plat 2>debugfs.log
    [[ -s plat ]]
    make_uuid() {
        local h
        h=$(cat "$1" actual plat | sha256sum | cut -d' ' -f1)
        printf '%s-%s-5%s-9%s-%s' "${h:0:8}" "${h:8:4}" "${h:13:3}" "${h:17:3}" "${h:20:12}"
    }
    mkdir result
    img=result/$partition.img
    receipt=${partition/_/-}.txt
    truncate -s 16M "$img"
    mkfs.ext4 -qF -L "$partition" -b 4096 -U "$(make_uuid inventory)" -O ^has_journal \
        -E lazy_itable_init=0,hash_seed="$(make_uuid verified)" "$img"
    e2fsdroid -e -a "/$partition" -T "$E2FSPROGS_FAKE_TIME" -S plat -f fs "$img"
    e2fsck -fn "$img" >check.log
    printf 'u:object_r:%s:s0\0' "$kind" >context
    while read -r path;do
        debugfs -R "cat /$path" "$img" 2>>debugfs.log | cmp - "fs/$path"
        debugfs -R "ea_get -f observed /$path security.selinux" "$img" 2>>debugfs.log
        cmp context observed
        unlink observed
    done <expected
    cp inventory result/modules.load
    {
        echo "evidence_class=$evidence"
        cat "$source_record"
        echo "$system  system.img"
        sha256sum plat actual
    } >"result/$receipt"
    (cd result;chmod 0400 "$partition.img" modules.load "$receipt"
     sha256sum "$partition.img" modules.load "$receipt" >SHA256SUMS)
)
