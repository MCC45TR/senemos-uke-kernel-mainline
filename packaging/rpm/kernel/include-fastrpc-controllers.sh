#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Stage the two inputs after the ath11k WoWLAN changes. Never submit a job.
set -Eeuo pipefail
export LC_ALL=C
unset TAR_OPTIONS XZ_OPT XZ_DEFAULTS
[[ $# == 3 && -f $1 && -d $2 && ! -e $3 && ! -L $3 ]]
repo=$(cd -- "$(dirname -- "$0")/../../.." && pwd -P)
sources=$(realpath -e -- "$2")
name=uke-fastrpc-controllers-738
[[ ! -e $sources/$name.tar.xz && ! -L $sources/$name.tar.xz ]]
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
for item in patches/misc/uke-fastrpc-ready-738 configs/oss-738; do
    (
        cd "$repo/kernel/$item"
        sha256sum -c --strict SHA256SUMS
        { echo SHA256SUMS; cut -c67- SHA256SUMS; } | sort >"$tmp/expected"
        find . -mindepth 1 -printf '%P\n' | sort | cmp - "$tmp/expected"
        [[ -z $(find . -mindepth 1 ! -type f -print -quit) ]]
    )
done
tar --sort=name --owner=0 --group=0 --numeric-owner --mtime=@0 --mode='u+rwX,go+rX,go-w' \
    -cJf "$tmp/$name.tar.xz" -C "$repo/kernel/patches/misc" uke-fastrpc-ready-738 \
    -C "$repo/kernel/configs" oss-738
sha=$(sha256sum <"$tmp/$name.tar.xz" | cut -d ' ' -f1)
awk -v sha="$sha" -v name="$name" '
    /^Source653:/ || /uke-fastrpc-controllers-738|fastrpc_ready_assets|oss_controller_assets/ {exit 1}
    /^Source652: uke-wlan-pno-738.tar.xz$/ {
        print; print "Source653: " name ".tar.xz"; source++; next
    }
    /^tar -xJf "%\{SOURCE652\}" -C "\$PWD\/native-generated"$/ {
        print
        print "fastrpc_ready_assets=$PWD/native-generated/uke-fastrpc-ready-738"
        print "oss_controller_assets=$PWD/native-generated/oss-738"
        print "echo " sha " \"%{SOURCE653}\" | sha256sum -c --strict"
        print "tar -xJf \"%{SOURCE653}\" -C \"$PWD/native-generated\""
        stage++; next
    }
    /^bash "\$axion_layer\/stage.sh" "\$unified_proof_assets" "\$shared_senemos_producer"$/ {
        if(stage!=1)exit 1
        print; print "bash \"$oss_controller_assets/stage.sh\" \"$unified_proof_assets\""; config++; next
    }
    /bash "\$wlan_pno_assets\/with-pno.sh"/ {
        print; print "        bash \"$fastrpc_ready_assets/with-ready.sh\" \"$PWD\" \\"; wrapper++; next
    }
    /^# RPM executes this phase in a fresh shell after the build and install[.]$/ {
        print
        print "oss_controller_assets=$PWD/native-generated/oss-738"
        print "(cd \"$oss_controller_assets\"; sha256sum -c --strict SHA256SUMS)"
        print "bash \"$oss_controller_assets/controllers.sh\" --project-controllers \"%{buildroot}/usr/lib/modules/%{krel}/config\" >/dev/null"
        print "while IFS= read -r module; do"
        print "    llvm-readelf -h \"%{_uke_out}/$module\" | grep -F AArch64"
        print "    installed=\"%{buildroot}/usr/lib/modules/%{krel}/kernel/$module.zst\""
        print "    test -s \"$installed\""
        print "    [[ $(modinfo -F vermagic \"$installed\") == \"%{krel} \"* ]]"
        print "    test -n \"$(modinfo -F signer \"$installed\")\""
        print "done < \"$oss_controller_assets/modules.list\""
        modules++; next
    }
    /[.]publication [+=]+ \{wlan_pno_archive_sha256:/ {
        print
        print "    | .publication += {fastrpc_controllers_archive_sha256:\"" sha "\"}"
        receipt++; next
    }
    {print}
    END {if(source!=1 || stage!=1 || config!=1 || wrapper!=1 || modules!=1 || receipt!=1) exit 1}
' "$1" >"$tmp/spec"
install -m644 "$tmp/$name.tar.xz" "$sources/"
install -m644 "$tmp/spec" "$3"
