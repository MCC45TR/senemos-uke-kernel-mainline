#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Qualcomm's KGSL profile uses graphics_device for both KMS and rendering.
# On Senemos, Mesa and minigbm use the DRM render node for GPU access.
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 2 && -f $2 && ! -L $2 ]] || { echo "Usage: $0 {prepare|verify|installed} FILE_CONTEXTS" >&2;exit 2; }
case $1 in
    prepare)
        [[ $(sha256sum <"$2") == '3329d8a4b1ac3f8ceeefa1dddd119d06fe848e36b09d4eab3faa95ba18e97052  -' ]]
        # Keep the exact primary and control labels. Do not give GPU
        # clients KMS privileges or change any other render devices.
        sed '/^\/dev\/dri\/renderD128 /c\
/dev/dri                                        u:object_r:gpu_device:s0\
/dev/dri/renderD128                             u:object_r:gpu_device:s0' "$2"
        ;;
    verify|installed)
        # The platform contributes the numbered primary rule at merge time.
        if [[ $1 == installed ]];then
            grep -Eq '^/dev/dri/card\[0-9\] +u:object_r:graphics_device:s0$' "$2"
        fi
        awk '
            $1=="/dev/dri" {dir++; if ($2!="u:object_r:gpu_device:s0")exit 1}
            $1=="/dev/dri/renderD128" {gpu++; if ($2!="u:object_r:gpu_device:s0")exit 1}
            $1=="/dev/dri/card0" {kms++; if ($2!="u:object_r:graphics_device:s0")exit 1}
            $1 ~ /^\/dev\/dri\/card/ && $2!="u:object_r:graphics_device:s0" {exit 1}
            $1=="/dev/dri/controlD64" {ctl++; if ($2!="u:object_r:graphics_device:s0")exit 1}
            $1 ~ /^\/dev\/dri\// && $1!="/dev/dri/renderD128" && $2=="u:object_r:gpu_device:s0" {exit 1}
            END {if (dir!=1 || gpu!=1 || kms!=1 || ctl!=1)exit 1}
        ' "$2"
        ;;
    *) exit 2;;
esac
