#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Add the face record service to the cumulative Uke source build.
set -Eeuo pipefail
export LC_ALL=C
unset TAR_OPTIONS XZ_OPT XZ_DEFAULTS
[[ $# == 3 ]] || { echo "Usage: $0 PARENT_SPEC SOURCES NEW_SPEC" >&2;exit 2; }
repo=$(cd -- "$(dirname -- "$0")/../../.." && pwd -P)
name=uke-face-vault-738
sources=$(realpath -e -- "$2")
[[ -f $1 && -d $sources && ! -e $3 && ! -L $3 ]]
[[ ! -e $sources/$name.tar.xz && ! -L $sources/$name.tar.xz ]]
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
(
    cd "$repo/kernel/patches/soc/qcom/$name"
    sha256sum -c --strict SHA256SUMS
    { echo SHA256SUMS; cut -c67- SHA256SUMS; } | sort >"$tmp/expected"
    find . -mindepth 1 -printf '%P\n' | sort | cmp - "$tmp/expected"
    [[ -z $(find . -mindepth 1 ! -type f -print -quit) ]]
)
tar --sort=name --owner=0 --group=0 --numeric-owner --mtime=@0 --mode='u+rwX,go+rX,go-w' \
    -C "$repo/kernel/patches/soc/qcom" -cJf "$tmp/$name.tar.xz" "$name"
sha=$(sha256sum <"$tmp/$name.tar.xz" | cut -d ' ' -f1)
awk -v sha="$sha" -v name="$name" '
    /^Source656:/ || /uke-face-vault-738|face_vault_assets/ {exit 1}
    /^Source655: uke-oss-runtime-738.tar.xz$/ {
        print; print "Source656: " name ".tar.xz"; source++; next
    }
    /^tar -xJf "%\{SOURCE655\}" -C "\$PWD\/native-generated"$/ {
        print
        print "face_vault_assets=$PWD/native-generated/" name
        print "echo " sha " \"%{SOURCE656}\" | sha256sum -c --strict"
        print "tar -xJf \"%{SOURCE656}\" -C \"$PWD/native-generated\""
        stage++; next
    }
    /bash "\$oss_runtime_assets\/with-runtime.sh"/ {
        print
        print "        bash \"$face_vault_assets/with-vault.sh\" \"$PWD\" \\"; wrapper++; next
    }
    /^bash "\$mipps_assets\/check-linked.sh"/ {
        print
        print "grep -Fxq CONFIG_CRYPTO_LIB_AES_GCM=y \"%{_uke_out}/.config\""
        print "grep -Fxq CONFIG_SCSI_UFS_CRYPTO=y \"%{_uke_out}/.config\""
        print "llvm-nm --defined-only \"%{_uke_out}/drivers/soc/qcom/uke-face-vault.o\" | grep -w face_ioctl"
        print "grep -w face_ioctl \"%{_uke_out}/System.map\""
        linked++; next
    }
    /[.]publication [+=]+ \{oss_runtime_archive_sha256:/ {
        print
        print "    | .publication += {face_vault_archive_sha256:\"" sha "\"}"
        receipt++; next
    }
    /^%changelog$/ {logline=NR+1}
    NR==logline {print; print "- Protect local face records using UFS hardware-wrapped keys and AES-GCM."; entry++; next}
    {print}
    END {if(source!=1 || stage!=1 || wrapper!=1 || receipt!=1 || linked!=1 || entry!=1) exit 1}
' "$1" >"$tmp/spec"
install -m644 "$tmp/$name.tar.xz" "$sources/"
install -m644 "$tmp/spec" "$3"
