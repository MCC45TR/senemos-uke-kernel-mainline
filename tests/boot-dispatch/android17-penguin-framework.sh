#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC only. Check refusal before loading any real image or policy compiler.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $EUID != 0 ]]
pg=$(realpath -e "$(dirname "$0")/../../boot/android17/penguin")
tmp=$(mktemp -d "${TMPDIR:-/tmp}/uke-framework.XXXXXXXX")
trap 'find "$tmp" -depth -delete' EXIT
cd "$tmp"
(( $(df -B1 --output=avail .|tail -1)>34359738368 ))
refuse(){
    local reason=$1
    shift
    if "$@" >log 2>&1;then echo "Unexpected acceptance: $*" >&2;exit 1;fi
    if [[ -n $reason ]];then grep -Fq "$reason" log || { cat log >&2;exit 1; };fi
    [[ ! -e output && ! -L output && -z $(find . -name 'output.work.*' -print -quit) ]]
}
digest(){ sha256sum |cut -d' ' -f1; }
printf '%064d' 0 >mismatch
bad=$(<mismatch)
zip -q fixture.zip mismatch
pin=$(digest <fixture.zip)
cp --reflink=always fixture.zip copy
import=$pg/import-framework.sh
refuse 'Target files pin mismatch' "$import" fixture.zip "$bad" output
refuse 'Expected one entry for INIT_BOOT/RAMDISK/init' "$import" fixture.zip "$pin" output
ln -s fixture.zip alias
refuse '' "$import" alias "$pin" output
refuse '' "$import" fixture.zip "$pin" copy
cmp fixture.zip copy
mkdir original framework
for name in framework init policy vendor graphics graphics-runtime;do : >"original/$name.sha256";done
printf 'fixture\n' >framework/SHA256SUMS
export SECILC=/usr/bin/false
pair=$pg/pair-framework.sh
base=$(digest </dev/null)
new=$(digest <framework/SHA256SUMS)
refuse 'Original product pin mismatch' "$pair" original "$bad" framework "$new" output
refuse 'Framework pin mismatch' "$pair" original "$base" framework "$bad" output
ln -s ../mismatch framework/unsafe
refuse '' "$pair" original "$base" framework "$new" output
[[ ! -s log ]]
echo 'PASS framework input pins, archive members, links and existing outputs'
