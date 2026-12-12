#!/opt/pc/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Keep the recipe's timeout, arguments and actual ARM64 ELF file. Only
# instrumented no-argument tests need the system guest for thread inspection.
set -euo pipefail
args=("$@")
if [[ $# == 2 || ( $# == 3 && $1 == --kill-after=2s ) ]];then
    exe=${!#}
    case $exe in
        */check|*/legacy-check|*/rescue-check|*/reporter)
            if [[ -x $exe && -f $exe ]] &&
               readelf -h "$exe" |grep -F AArch64 >/dev/null &&
               readelf -Ws "$exe" |grep -F __asan_init >/dev/null;then
                exec /usr/bin/timeout "${args[@]:0:$#-1}" /opt/pc/bin/pc-sanitizer-guest "$exe"
            fi ;;
    esac
fi
exec /usr/bin/timeout "$@"
