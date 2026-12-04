#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C
umask 077
fitted=no
if [[ ${1:-} == --fitted ]]; then
    fitted=yes
    shift
fi
[[ $# == 2 ]]
root=$(cd -- "$(dirname -- "$0")" && pwd -P)
trace=$(realpath -e -- "$1")
meta=$(realpath -e -- "$2")
pid= first= limit=
if [[ $fitted == yes ]]; then
    scope=$(awk '
        $1 == "trace_pid" {if (NF!=2 || $2 !~ /^0x[[:xdigit:]]{1,8}$/) exit 1; pid=$2; p++}
        $1 == "trace_addr_start" {if (NF!=2 || $2 !~ /^0x[[:xdigit:]]{1,16}$/) exit 1; first=$2; a++}
        $1 == "trace_addr_end" {if (NF!=2 || $2 !~ /^0x[[:xdigit:]]{1,16}$/) exit 1; limit=$2; b++}
        END {if (p!=1 || a!=1 || b!=1) exit 1; print pid,first,limit}
    ' "$meta")
    read -r pid first limit <<< "$scope"
fi
bytes=$(stat -c '%s' "$trace")
[[ $bytes -ge 16 && $bytes -le 262144 && $((bytes%16)) == 0 ]]
if [[ -x $root/decoder-root/usr/bin/trc_pkt_lister ]]; then
    export LD_LIBRARY_PATH="$root/decoder-root/usr/lib64"
    decoder=$root/decoder-root/usr/bin/trc_pkt_lister
else
    decoder=$(command -v trc_pkt_lister)
fi
snapshot=$(mktemp -d "${TMPDIR:-/tmp}/uke-ete-decode.XXXXXXXX")
trap 'rm -rf -- "$snapshot"' EXIT
cp -- "$trace" "$snapshot/etf.bin"
cat > "$snapshot/snapshot.ini" <<'INI'
[snapshot]
version=1.0
description=POCO Pad X1 CPU trace

[device_list]
device0=cpu.ini
device1=ete.ini

[trace]
metadata=trace.ini
INI
cat > "$snapshot/cpu.ini" <<'INI'
[device]
name=cpu
type=ARMv9-A
class=core
INI
cat > "$snapshot/trace.ini" <<'INI'
[trace_buffers]
buffers=buffer0

[buffer0]
name=ETF
file=etf.bin
format=coresight

[source_buffers]
ETE=ETF

[core_trace_sources]
cpu=ETE
INI
{
    printf '%s\n' '[device]' 'name=ETE' 'class=trace_source' 'type=ETE' '' '[regs]'
    awk '
        BEGIN {
            keys["trcconfig"]="TRCCONFIGR"; keys["trctraceid"]="TRCTRACEIDR";
            keys["trcdevarch"]="TRCDEVARCH"; keys["trcidr0"]="TRCIDR0";
            keys["trcidr1"]="TRCIDR1"; keys["trcidr2"]="TRCIDR2";
            keys["trcidr8"]="TRCIDR8";
        }
        $1 in keys {
            if (NF!=2 || $2 !~ /^0x[[:xdigit:]]+$/ || count[$1]++) exit 1
            print keys[$1] "=" $2
        }
        END {for (key in keys) if (count[key]!=1) exit 1}
    ' "$meta"
} > "$snapshot/ete.ini"
trace_id=$(sed -n 's/^TRCTRACEIDR=//p' "$snapshot/ete.ini")
[[ $trace_id =~ ^0x[[:xdigit:]]{1,8}$ && $((trace_id)) -ge 1 && $((trace_id)) -le 111 ]]
printf -v trace_id '%x' "$((trace_id))"
"$decoder" -ss_dir "$snapshot" -stats \
    -logfilename "$snapshot/packets.log" > "$snapshot/tool.log"
grep -Fq "Protocol printer ETE on Trace ID 0x$trace_id" "$snapshot/packets.log"
awk -v id="$trace_id" -v fitted="$fitted" -v pid="$pid" -v first="$first" -v limit="$limit" \
    -f "$root/validate-ete-packets.awk" "$snapshot/packets.log"
printf 'formatted_bytes=%s\n' "$bytes"
sha256sum "$snapshot/etf.bin" "$snapshot/packets.log"
