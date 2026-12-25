#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C
unset TAR_OPTIONS XZ_OPT XZ_DEFAULTS
[[ $# == 3 && -f $1 && -d $2 && ! -e $3 && ! -L $3 ]]
repo=$(realpath "$(dirname "$0")/../../..")
name=uke-hwkm-luks-738
sources=$(realpath -e "$2")
[[ ! -e $sources/$name.tar.xz && ! -L $sources/$name.tar.xz ]]
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
mkdir -p "$tmp/$name"/{driver,boot}
cp "$repo/kernel/patches/$name"/{uke-hwkm-luks.c,uke-luks.h,with-hwkm-luks.sh} "$tmp/$name/driver/"
cp "$repo/boot/initramfs/hwkm-luks"/{hwkm-luks.cpp,provider.cpp,offline.h,install.sh,uke-hwkm-root,uke-hwkm-generator,root-policy,root-setup,root-shutdown,root-convert} "$tmp/$name/boot/"
(cd "$tmp/$name"; sha256sum boot/* driver/* > SHA256SUMS)
tar --sort=name --owner=0 --group=0 --numeric-owner --mtime=@0 --mode='u+rwX,go+rX,go-w' \
    -C "$tmp" -cJf "$tmp/$name.tar.xz" "$name"
sha=$(sha256sum <"$tmp/$name.tar.xz" |cut -d' ' -f1)
awk -v name="$name" -v sha="$sha" '
    /^Source671:/ || /uke-hwkm-luks|hwkm_luks_assets/ {exit 1}
    /^Source656: uke-face-vault-738.tar.xz$/ {
        print; print "Source671: " name ".tar.xz"
        print "BuildRequires: cryptsetup-libs device-mapper"
        src++; next
    }
    /^tar -xJf "%\{SOURCE656\}" -C "\$PWD\/native-generated"$/ {
        print
        print "hwkm_luks_assets=$PWD/native-generated/" name
        print "echo " sha " \"%{SOURCE671}\" | sha256sum -c --strict"
        print "tar -xJf \"%{SOURCE671}\" -C \"$PWD/native-generated\""
        print "(cd \"$hwkm_luks_assets\"; sha256sum -c --strict SHA256SUMS)"
        print "bash \"$hwkm_luks_assets/boot/install.sh\" %{uke_boot_userspace}/base"
        stage++; next
    }
    /bash "\$face_vault_assets\/with-vault.sh"/ {
        print
        print "        bash \"$hwkm_luks_assets/driver/with-hwkm-luks.sh\" \"$PWD\" \\"
        wrap++; next
    }
    /^grep -w face_ioctl / {
        print
        print "grep -w uke_luks_ioctl \"%{_uke_out}/System.map\""
        print "llvm-nm -u \"%{_uke_out}/drivers/soc/qcom/uke-hwkm-luks.o\" | grep -w blk_crypto_derive_sw_secret"
        linked++; next
    }
    /prepare-normal-root-probe.sh" embedded / {
        print
        print "gzip -dc %{_uke_out}/boot-initramfs.cpio.gz | cpio --quiet -it > native-generated/hwkm-luks-initrd.list"
        print "for entry in usr/libexec/uke-hwkm-luks usr/libexec/uke-hwkm-root usr/lib/systemd/system-generators/uke-hwkm-generator usr/lib/modules/%{krel}/kernel/drivers/md/dm-crypt.ko.zst; do"
        print "  sed \"s|^[.]/||\" native-generated/hwkm-luks-initrd.list | grep -Fx \"$entry\""
        print "done"
        embedded++; next
    }
    /^install -m644 %\{_uke_out\}\/System.map "\$module_dir\/System.map"$/ {
        print
        print "install -Dm755 native-generated/" name "/uke-hwkm-offline \"%{buildroot}/usr/libexec/senemos-uke/%{krel}/uke-hwkm-luks\""
        print "for file in root-policy root-setup root-shutdown root-convert; do"
        print "  install -Dm755 native-generated/" name "/boot/$file \"%{buildroot}/usr/libexec/senemos-uke/%{krel}/$file\""
        print "done"
        installed++; next
    }
    /^%files core$/ {
        print
        print "/usr/libexec/senemos-uke/%{krel}/uke-hwkm-luks"
        print "/usr/libexec/senemos-uke/%{krel}/root-policy"
        print "/usr/libexec/senemos-uke/%{krel}/root-setup"
        print "/usr/libexec/senemos-uke/%{krel}/root-shutdown"
        print "/usr/libexec/senemos-uke/%{krel}/root-convert"
        file++; next
    }
    /[.]publication [+=]+ \{face_vault_archive_sha256:/ {
        print; print "    | .publication += {hwkm_luks_archive_sha256:\"" sha "\"}"
        receipt++; next
    }
    /^%changelog$/ {logline=NR+1}
    NR==logline {print; print "- Handle HWKM auto-unlock and offline encryption of the selected Linux root."; entry++; next}
    {print}
    END {if(src!=1 || stage!=1 || wrap!=1 || linked!=1 || embedded!=1 || installed!=1 || file!=1 || receipt!=1 || entry!=1) exit 1}
' "$1" >"$tmp/spec"
install -m644 "$tmp/$name.tar.xz" "$sources/"
install -m644 "$tmp/spec" "$3"
