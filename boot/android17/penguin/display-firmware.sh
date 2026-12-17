#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC only. Keep these five Uke firmware inputs in the private checkout.
set -Eeuo pipefail
umask 077
export LC_ALL=C
here=$(cd "$(dirname "$0")" && pwd)
list=$here/../../initramfs/android/uke-android17-display.sha256
[[ $(sha256sum <"$list"|cut -d' ' -f1) == f63344bd9bb3187101e595adb180161ac56cbb47e119bbe3c375eb41dd51b836 ]]
rc=vendor/etc/init/hw/init.qti.kernel.rc
before=18b7493e66c71a6a79cb548f0eb458a98f68096fe8e21ab50a83beeb36b1649e
after=6ff05cc4638c5c7440b1137d29283dd1710b6e91879120b9ae4aac122ade7258
verify() {
    [[ -f $1 && ! -L $1 && $(realpath -e "$1") == "$1" ]]
    [[ $(sha256sum <"$1"|cut -d' ' -f1) == "$2" ]]
}
case ${1:-} in
    stage)
        [[ $# == 4 ]]
        source_fw=$(realpath -e "$2")
        storage=$(realpath -e "$3")
        out=$(realpath -e "$4")
        [[ ! -e $out/vendor/firmware && ! -L $out/vendor/firmware && ! -e $out/$rc && ! -L $out/$rc ]]
        verify "$storage/$rc" "$before"
        install -d -m755 "$out/${rc%/*}"
        # One ordered Senemos loader owns both lists. The Xiaomi GKI
        # service scans versioned directories from the stock kernel.
        sed -e '/^    exec_start gki\.modprobe$/d' \
            -e '/^service gki\.modprobe /,/^    oneshot$/d' \
            -e '/^    start vendor\.modprobe$/i\    write /sys/module/firmware_class/parameters/path /vendor/firmware' \
            "$storage/$rc" >"$out/$rc"
        chmod 644 "$out/$rc"
        while read -r sum file;do
            verify "$source_fw/$file" "$sum"
            install -Dm644 "$source_fw/$file" "$out/vendor/firmware/$file"
        done <"$list"
        bash "$0" verify "$out"
        ;;
    verify)
        [[ $# == 2 ]]
        out=$(realpath -e "$2")
        verify "$out/$rc" "$after"
        while read -r sum file;do verify "$out/vendor/firmware/$file" "$sum";done <"$list"
        ;;
    make)
        [[ $# == 1 ]]
        while read -r sum file;do
            printf 'PRODUCT_COPY_FILES += vendor/uke/qtee/vendor/firmware/%s:$(TARGET_COPY_OUT_VENDOR)/firmware/%s\n' "$file" "$file"
        done <"$list"
        ;;
    image)
        [[ $# == 2 && -f $2 && ! -L $2 ]]
        tmp=$(mktemp -d)
        trap 'find "$tmp" -depth -delete' EXIT
        printf 'u:object_r:vendor_uke_display_fw:s0\0' >"$tmp/expected"
        while read -r sum file;do
            path=/firmware/$file
            debugfs -R "stat $path" "$2" >"$tmp/stat" 2>>"$tmp/log"
            grep -Eq '^Inode: +[0-9]+ +Type: regular +Mode: +0644 ' "$tmp/stat"
            grep -Eq '^User: +0 +Group: +0 ' "$tmp/stat"
            debugfs -R "ea_get -f $tmp/label $path security.selinux" "$2" 2>>"$tmp/log"
            cmp "$tmp/expected" "$tmp/label"
            unlink "$tmp/label"
            (ulimit -f 2048;debugfs -R "cat $path" "$2" >"$tmp/fw" 2>>"$tmp/log")
            verify "$tmp/fw" "$sum"
        done <"$list"
        ;;
    init-hash) [[ $# == 1 ]];echo "$after";;
    *) echo "Usage: $0 stage FIRMWARE STORAGE OUT | verify PRODUCT | image RAW_VENDOR | make | init-hash" >&2;exit 2;;
esac
