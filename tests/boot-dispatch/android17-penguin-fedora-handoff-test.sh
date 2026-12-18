#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Exercise the streamed parser and PC report with synthetic untrusted records.
set -Eeuo pipefail
umask 077
export LC_ALL=C
[[ $# == 1 ]]
dispatch=$(realpath -e -- "$1")
probe=$(dirname "$(realpath -e "$0")")/android17-penguin-fedora-handoff.sh
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
cd "$work"
export HANDOFF_FIXTURE=$work
cat >helper <<'MOCK'
set -Eeuo pipefail
[[ $1 == admin && $2 == /dev/stdin ]]
cd "$HANDOFF_FIXTURE"
# The device and slot checks need the tablet. Replace only the read
# paths and device checks, keeping the deployed field parser verbatim.
sed -e 's|/proc/device-tree/chosen/bootargs|chosen|g' \
    -e 's|/proc/cmdline|cmdline|g' -e 's|/proc/bootconfig|config|g' \
    -e 's/^check_device$/:/' >local.sh
bash local.sh
MOCK
write(){ printf '%b' "$3" |dd of="$1" bs=1 seek="$2" conv=notrunc status=none; }
for f in vbmeta_a.img vbmeta_system_a.img;do
    printf AVB0 >"$f"
    truncate -s 131072 "$f"
    write "$f" 19 '\100'
    write "$f" 27 '\100'
    write "$f" 31 '\2'
done
write vbmeta_system_a.img 350 'C'
hash=$(for f in vbmeta_a.img vbmeta_system_a.img;do head -c384 "$f";done |sha256sum|cut -d' ' -f1)
digest(){ sha256sum <"$1"|cut -d' ' -f1; }
root=$(digest vbmeta_a.img)
child=$(digest vbmeta_system_a.img)
probe(){
    bash "$probe" "$work/helper" 7.3.9-8-unstable a "$work" "$root" "$child" "$dispatch" >report
}
check(){
    probe
    jq -e "(.installation_authorized==false) and ($1)" report >/dev/null
    if grep -Eq "PRIVATE|$hash" report;then exit 1;fi
}
prefix=androidboot.vbmeta
cmd="quiet androidboot.slot_suffix=_a androidboot.serialno=PRIVATE $prefix.hash_alg=sha256"
printf '%s\n' "$cmd" >cmdline
printf '%s.size = "768"\n%s.digest = "%s"\n' "$prefix" "$prefix" "$hash" >config
verify=("$dispatch" --check-android-avb-handoff vbmeta_a.img vbmeta_system_a.img cmdline config)
"${verify[@]}"
check '.fields_match and .header_policy=="accepted" and .sources.chosen==null'
printf '%s %s.size=768 %s.digest=%s\0' "$cmd" "$prefix" "$prefix" "$hash" >chosen
check '.fields_match and .sources.chosen.digest=="match"'
: >config
if "${verify[@]}" 2>/dev/null;then exit 1;fi
check '(.fields_match|not) and .sources.chosen.size=="match"'
tr '\0' '\n' <chosen >cmdline
check '.fields_match'
printf '%s.hash_alg = "sha256"\n' "$prefix" >config
check '.fields_match'
cp config line
cat line >>config
if "${verify[@]}" 2>/dev/null;then exit 1;fi
check '(.fields_match|not) and .sources.bootconfig.hash_alg=="duplicate"'
for field in hash_alg=sha512 digest=PRIVATE size=0768;do
    echo "$prefix.$field" >config
    if "${verify[@]}" 2>/dev/null;then exit 1;fi
    check '(.fields_match|not) and (.sources.bootconfig|any(.=="different"))'
done
echo 'androidboot.slot_suffix = "_b"' >config
check '(.fields_match|not) and .sources.bootconfig.slot=="different"'
: >config
echo "$prefix.digest=$hash" >>cmdline
check '(.fields_match|not) and .sources.cmdline.digest=="duplicate"'
write vbmeta_a.img 123 '\3'
if probe 2>/dev/null;then exit 1;fi
root=$(digest vbmeta_a.img)
hash=$(for f in vbmeta_a.img vbmeta_system_a.img;do head -c384 "$f";done |sha256sum|cut -d' ' -f1)
printf '%s %s.size=768 %s.digest=%s\n' "$cmd" "$prefix" "$prefix" "$hash" >cmdline
if "${verify[@]}" 2>/dev/null;then exit 1;fi
check '.fields_match and .header_policy=="nonzero_flags"'
write vbmeta_system_a.img 350 D
if probe 2>/dev/null;then exit 1;fi
echo 'PASS Fedora AVB observations, source separation, privacy, conflicts, flags and capture pins'
