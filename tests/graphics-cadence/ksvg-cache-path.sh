#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only

set -euo pipefail
export LC_ALL=C

if [[ $# != 1 ]]; then
    printf 'Usage: %s LIBKF6SVG_ELF\n' "${0##*/}" >&2
    exit 64
fi

dynamic=$(readelf --wide --dynamic -- "$1")
if ! [[ $dynamic =~ \(SONAME\)[^$'\n']*\[libKF6Svg\.so\.6\] ]]; then
    printf 'Expected a KSvg 6 shared library\n' >&2
    exit 65
fi

# Identify the cache implementation from imports, independently of the RPM version.
readelf --wide --dyn-syms -- "$1" | c++filt | awk '
    $7 == "UND" {
        if ($8 ~ /^KLocalImageCacheImplementation::serializeImage\(/) png = 1
        if ($8 ~ /^KSharedDataCache::insert\(/) shared_insert = 1
        if ($8 ~ /^KSharedDataCache::/ || $8 ~ /^KLocalImageCacheImplementation::/) shared = 1
        if ($8 ~ /^QPixmapCache::find\(/) pixmap_find = 1
        if ($8 ~ /^QPixmapCache::insert\(/) pixmap_insert = 1
    }
    END {
        if (png && shared_insert && !pixmap_find && !pixmap_insert) {
            print "shared-png"
        } else if (!shared && pixmap_find && pixmap_insert) {
            print "process-pixmap"
        } else {
            print "Unclassified KSvg cache imports" > "/dev/stderr"
            exit 65
        }
    }
'
