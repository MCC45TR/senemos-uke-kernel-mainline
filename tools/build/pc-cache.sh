#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Count the complete shared cache, including files owned by subordinate UIDs.
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 1 || $# == 2 ]]
case $1 in before|after) ;; *) exit 2 ;; esac
cache=${XDG_CACHE_HOME:-$HOME/.cache}/uke-build
budget=$((8*1024*1024))
growth=${2:-0}
[[ $cache == /* && $growth =~ ^[0-9]{1,8}$ ]]
used=0
if [[ -e $cache || -L $cache ]];then
    [[ -d $cache && -O $cache && ! -L $cache ]]
    if ! report=$(du -skx -- "$cache" 2>/dev/null);then
        report=$(unshare --map-auto --map-root-user du -skx -- "$cache")
    fi
    used=${report%%[[:space:]]*}
    [[ $used =~ ^[0-9]+$ ]]
fi
printf 'Shared build cache %s: %d KiB of %d KiB\n' "$1" "$used" "$budget" >&2
if (( 10#$growth && used + 10#$growth > budget ));then
    echo 'Insufficient cache budget to prepare new inputs. Existing inputs preserved.' >&2
    exit 1
fi
if (( used > budget ));then
    echo 'Cache exceeds 8 GiB. No new cached inputs allowed.' >&2
fi
