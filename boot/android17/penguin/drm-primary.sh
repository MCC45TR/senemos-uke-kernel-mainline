#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Apply only inside the temporary PenguinOS vendor overlay. An older
# composer APEX from the framework build cannot serve the split DRM layout.
set -Eeuo pipefail
export LC_ALL=C
umask 077
here=$(cd "$(dirname "$0")" && pwd)
[[ $# == 2 && -f $2 && ! -L $2 ]] || { echo "Usage: $0 {prepare SOURCE|verify APEX}" >&2;exit 2; }
case $1 in
    prepare)
        [[ $(sha256sum <"$2") == '4defdc758e1670cafd3f687383a8b1add44b40679728c79b867a260dcabadd74  -' ]]
        patch --silent --batch --fuzz=0 --output=- "$2" < "$here/drm-primary.patch"
        ;;
    verify)
        work=$(mktemp -d)
        trap 'find "$work" -depth -delete' EXIT
        (ulimit -f 131072;unzip -p "$2" apex_payload.img > "$work/payload")
        cd "$work"
        debugfs -R 'dump /bin/hw/android.hardware.composer.hwc3-service.drm hwc' payload 2>debugfs.log
        readelf -hW hwc | grep -E 'Machine: +AArch64$' >/dev/null
        strings -a hwc >strings
        grep -Fxq '/dev/dri/card%' strings
        grep -Fxq 'DRM KMS primary %s in port group %u' strings || {
            echo 'Composer missing sparse DRM primary support' >&2
            exit 1
        }
        ;;
    *) exit 2;;
esac
