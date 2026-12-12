#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Bind the isolated Axion checks to the same rebased Linux tree as their wrapper.
set -Eeuo pipefail
export LC_ALL=C
[[ $# -eq 2 && -s $1 && ! -e $2 && ! -L $2 ]]
tmp=$(mktemp)
trap 'rm -f "$tmp"' EXIT
awk '
    /^bash "\$axion_layer\/tests[.]sh" "\$PWD"$/ {
        if (seven || eight || wrapper) exit 1
        test++;next
    }
    /bash "\$stable_737_assets\/with-stable-source-rebase[.]sh".*linux-7[.]3[.]7-rebase[.]tsv/ {
        if(test!=1 || eight || wrapper) exit 1
        seven++
    }
    /bash "\$stable_738_assets\/with-stable-source-rebase[.]sh".*linux-7[.]3[.]8-rebase[.]tsv/ {
        if(seven!=1 || wrapper) exit 1
        eight++
    }
    /uke-axion-checks/ {exit 1}
    /^        bash "\$axion_layer\/with-axion[.]sh" "\$PWD" \\$/ {
        if(test!=1 || seven!=1 || eight!=1) exit 1
        print "        bash -ec \047axion_layer=$1; cd -- \"$2\"; shift 2; bash \"$axion_layer/tests.sh\" \"$PWD\"; exec \"$@\"\047 uke-axion-checks \"$axion_layer\" \"$PWD\" \\"
        wrapper++
    }
    {print}
    END {if(test!=1 || seven!=1 || eight!=1 || wrapper!=1)exit 1}
' "$1" >"$tmp"
install -m644 "$tmp" "$2"
