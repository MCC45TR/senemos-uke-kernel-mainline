#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Match a Cliffs7P base and its Uke board overlay as a pair.
set -euo pipefail
export LC_ALL=C
[[ $# == 2 && -f $1 && -f $2 ]] || exit 2
here=$(dirname "$(realpath -e "$0")")
base=$(sha256sum <"$1" |cut -d' ' -f1)
overlay=$(sha256sum <"$2" |cut -d' ' -f1)
awk -F '\t' -v base="$base" -v overlay="$overlay" '
    NF!=3 || $1!~/^OS[0-9]+([.][0-9]+){3}[.][A-Z]{7}$/ ||
    $2!~/^[0-9a-f]{64}$/ || $3!~/^[0-9a-f]{64}$/ || seen[$1]++ {bad=1}
    $2==base && $3==overlay {versions=versions (versions?",":"") $1}
    END {
        if (bad) {print "Invalid ABL input manifest" >"/dev/stderr";exit 2}
        if (!length(versions)) {print "Unrecognized Uke base and overlay pair" >"/dev/stderr";exit 1}
        print versions
    }' "$here/pc-abl-pairs.tsv"
