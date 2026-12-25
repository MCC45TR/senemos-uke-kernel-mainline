#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# One private, replaceable snapshot. The worker only sees an isolated copy.
set -Eeuo pipefail
umask 077
export LC_ALL=C
here=$(dirname "$(realpath -e "$0")")
cache=${XDG_CACHE_HOME:-$HOME/.cache}/uke-build
slot=$cache/production-prep-v1
[[ $cache == /* && -d $cache && -O $cache && ! -L $cache ]]
if [[ ! -e $slot ]]; then mkdir -m700 "$slot"; fi
[[ -d $slot && -O $slot && ! -L $slot && $(stat -c %a "$slot") == 700 ]]
exec 8<"$slot"
flock -xn 8 || exit 0
# A changed prep recipe requires a fresh dependency review. Only this recipe
# reads the 30 sources below, including both indirect checksum manifests.
stage() {
    local spec=$1 db=$2 emulator=$3 key old
    [[ $(sed -n '/^%prep$/,/^%build$/p' "$spec" |sha256sum |cut -d' ' -f1) == \
       52dad5573f297ecf06cd583df62e39dba0196750ab29a4baa3e45d8e2c31734b ]] || return 0
    grep -Fxq '%global uke_seed_version 7.3.5' "$spec" || return 0
    awk '
      NR==FNR {h[$2]=$1; next}
      /^Source([0-6]|19[0-3]|200|24[6-9]|25[0-9]|26[0-3]):/ {
        gsub(/%\{uke_seed_version\}/,"7.3.5",$2)
        if (NF!=2 || !($2 in h) || seen[$1]++ || h[$2]!~/^[a-f0-9]{64}$/) exit 1
        print $1,$2,h[$2]; n++
      }
      END {if(n!=30) exit 1}
    ' members.sha256 "$spec" >prep.inputs
    key=$({
        cat prep.inputs
        printf '%s\n' "$db" "$emulator"
        for script in pc-source-cache pc-rpm-prep pc-native-tools pc-worker pc-worker-build; do
            sha256sum <"$here/$script.sh"
        done
    } |sha256sum |cut -d' ' -f1)
    printf '%s\n' "$key" >prep.key
    if [[ -f $slot/snapshot && ! -L $slot/snapshot && -O $slot/snapshot &&
          -f $slot/receipt && ! -L $slot/receipt && -O $slot/receipt ]]; then
        read -r old digest <"$slot/receipt" || old=
        if [[ $old == "$key" && $digest =~ ^[a-f0-9]{64}$ ]]; then
            if cp --reflink=always "$slot/snapshot" builddir/prep.previous; then
                echo "$digest" >builddir/prep.digest
            fi
        fi
    fi
    # Never evict a shared toolchain, development tree or unrelated input.
    if bash "$here/pc-cache.sh" before 786432 && df -Pk . |awk 'NR==2{exit $4<26*1024*1024}'; then
        touch builddir/prep.allow
    fi
    if [[ -f builddir/prep.allow || -f builddir/prep.digest ]]; then
        install -m600 "$here/pc-rpm-prep.sh" builddir/pc-rpm-prep.sh
    fi
}
save() {
    [[ -f prep.key && ! -L prep.key && -f builddir/prep.ready &&
       ! -L builddir/prep.ready && -O builddir/prep.ready ]] || return 0
    local size key digest
    size=$(stat -c %s builddir/prep.ready)
    (( size>0 && size<=768*1024*1024 )) || return 0
    key=$(<prep.key)
    [[ $key =~ ^[a-f0-9]{64}$ ]]
    bash "$here/pc-cache.sh" before "$(( (size+1023)/1024 + 8 ))" || return 0
    digest=$(sha256sum <builddir/prep.ready |cut -d' ' -f1)
    [[ ! -L $slot/snapshot && ! -L $slot/receipt ]]
    tmp=$(mktemp -d "$slot/.new.XXXXXXXX")
    trap 'rm -rf -- "$tmp"' EXIT
    cp --reflink=always builddir/prep.ready "$tmp/snapshot"
    chmod 600 "$tmp/snapshot"
    printf '%s %s\n' "$key" "$digest" >"$tmp/receipt"
    mv -fT "$tmp/snapshot" "$slot/snapshot"
    mv -fT "$tmp/receipt" "$slot/receipt"
    touch prep.published
    echo "Saved verified RPM prep snapshot ($size bytes)"
}
case $1 in
    stage) shift; stage "$@" ;;
    save) save ;;
    *) exit 2 ;;
esac
