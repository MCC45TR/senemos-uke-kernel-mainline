#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Accept a cumulative spec or its expanded build section. Both source overlays
# must wrap the test and the actual link in one uninterrupted command chain.
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 1 && -s $1 ]]
if ! awk '
    {sub(/^[ \t]+/, "")}
    /bash "\$stable_737_assets\/with-stable-source-rebase[.]sh".*linux-7[.]3[.]7-rebase[.]tsv"/ {
        if (++seven != 1 || step != 0) exit 1
        step=1
    }
    /bash "\$stable_738_assets\/with-stable-source-rebase[.]sh".*linux-7[.]3[.]8-rebase[.]tsv"/ {
        if (++eight != 1 || step != 1) exit 1
        step=2
    }
    /axion_layer\/tests[.]sh|uke-axion-checks/ {
        if (step != 2 || $0 != "bash -ec \047axion_layer=$1; cd -- \"$2\"; shift 2; bash \"$axion_layer/tests.sh\" \"$PWD\"; exec \"$@\"\047 uke-axion-checks \"$axion_layer\" \"$PWD\" \\") exit 1
        step=3
        test_line=NR
    }
    /axion_layer\/with-axion[.]sh/ {
        if (step != 3 || NR != test_line+1 || $0 != "bash \"$axion_layer/with-axion.sh\" \"$PWD\" \\") exit 1
        step=4
    }
    step && step < 4 && !/\\$/ {exit 1}
    END {if (step != 4) exit 1}
' "$1"; then
    echo 'Axion checks must run inside the 7.3.7 and 7.3.8 source overlays immediately before with-axion.sh' >&2
    exit 1
fi
