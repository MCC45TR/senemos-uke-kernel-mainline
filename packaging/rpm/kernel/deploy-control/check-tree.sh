#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C
trap 'echo "Signed payload validation failed at line $LINENO" >&2' ERR
krel=$1
mod=root/usr/lib/modules/$krel
devel=root/usr/src/kernels/$krel
bundle=root/usr/lib/senemos/kernel-updates/$krel
identity=root/usr/share/senemos/uke/$krel
dummy=/usr/src/kernels/$krel/scripts/dummy-tools/python3
grep -Fxv "$dummy" paths >runtime-paths
if grep -Ei '/([^/]*[.]py[coz]?|libpython[^/]*|python[0-9.]*|pypy[^/]*)$' runtime-paths; then exit 1; fi
if grep -Fxq "$dummy" paths; then
    echo "6a5b070ed40c9e495438073e0e04625fbb927dddf008f45f01d53ec7ff5997d2  root$dummy" | sha256sum -c --strict -
fi
cmp "$devel/.config" "$mod/config"
for marker in firmware-managed crm-rom crm-topology crm-startup crm-transport crm-attach uke-front-calibration \
    'Alternate GPT is invalid, using primary GPT.' \
    'Primary GPT is invalid, using alternate GPT.' \
    'Primary GPT entry CRC is stale, using identical alternate entries.' \
    'Uke ABL DT: using firmware ramoops layout'; do
    grep -aFq "$marker" "$mod/vmlinuz"
done
for flag in MODULE_SIG_FORCE LIVEPATCH; do grep -Fxq "CONFIG_$flag=y" "$mod/config"; done
[[ -s $mod/dtb/qcom/sm7675-xiaomi-uke.dtb && -s $mod/kernel/drivers/media/common/uke-camera-flicker-core.ko.zst ]]
[[ -s $mod/kernel/drivers/hwtracing/coresight/coresight-etm4x.ko.zst ]]
[[ -n $(find "$mod/kernel" -type f -name 'hid-nanosic-uke.ko*' -print -quit) ]]
[[ -z $(find root -type f \( -name '*camss-sm7675*' -o -name '*camcc-native*' -o -name '*camcc-sm7675*' \) -print -quit) ]]
eva=$mod/kernel/drivers/media/platform/qcom/sm7675-eva.ko.zst
[[ -s $eva && ! -e root/usr/lib/firmware/evass-lt.mbn ]]
[[ $(modinfo -F vermagic "$eva") == "$krel "* && -n $(modinfo -F signer "$eva") ]]
modinfo -F alias "$eva" | grep -F qcom,sm7675-eva
family=senemos-uke-linux-kernel-mainline-unstable
if [[ -d root/usr/share/doc/senemos-uke-linux-kernel-mainline-dev ]]; then family=senemos-uke-linux-kernel-mainline-dev; fi
[[ -s root/usr/share/doc/$family/$krel/README.md ]]
[[ ! -e root/usr/share/doc/$family/README.md ]]

# Every promotion must occur exactly once in the old list and in modules.builtin.
cp o82-ambient/retained-modules.txt retained
sort -cu retained
promoted=(drivers/media/i2c/ov08d10.ko drivers/media/i2c/ov13b10.ko drivers/media/common/videobuf2/videobuf2-vmalloc.ko)
if [[ $krel == 7.4.0-9-unstable ]]; then
    for flag in PNFS_BLOCK PNFS_BLOCK_LAYOUT PNFS_SCSI_LAYOUT; do
        grep -Fxq "CONFIG_$flag=y" "$mod/config"
    done
    grep -E ' [tT] pnfs_register_blocklayout$' "$mod/System.map"
    promoted+=(fs/nfs/blocklayout/blocklayoutdriver.ko)
    for flag in COREBOOT_TABLE COREBOOT_CBMEM VIDEO_MAX96724 VIDEO_MAXIM_SERDES I2C_ATR; do
        grep -Fxq "CONFIG_$flag=m" "$mod/config"
    done
    for pair in drivers/firmware/{google/cbmem:drivers/firmware/coreboot/cbmem,google/coreboot_table:drivers/firmware/coreboot/coreboot_table} \
        drivers/staging/media/max96712/max96712:drivers/media/i2c/maxim-serdes/max96724; do
        old=${pair%:*}.ko
        new=${pair#*:}.ko
        grep -Fxq "$old" retained
        [[ -s $mod/kernel/$new.zst && $(modinfo -F vermagic "$mod/kernel/$new.zst") == "$krel "* ]]
        [[ -n $(modinfo -F signer "$mod/kernel/$new.zst") ]]
        for suffix in '' .gz .xz .zst; do [[ ! -e $mod/kernel/$old$suffix ]]; done
        awk -v old="$old" -v new="$new" '$0==old{$0=new}1' retained |sort >next
        sort -cu next
        mv next retained
    done
    modinfo -F alias "$mod/kernel/drivers/media/i2c/maxim-serdes/max96724.ko.zst" | grep -F 'maxim,max96712'
fi
[[ $krel =~ ^7[.]3[.]([89])-([1-9][0-9]*)-unstable$ || $krel == 7.4.0-9-unstable ]]
if [[ $krel == 7.4.0-9-unstable ]] || [[ ${BASH_REMATCH[1]} == 9 ]] || (( BASH_REMATCH[2] >= 35 )); then
    for flag in WIREGUARD NET_IP_TUNNEL CRYPTO_LIB_CHACHA; do grep -Fxq "CONFIG_$flag=y" "$mod/config"; done
    promoted+=(lib/crypto/libchacha.ko net/ipv4/ip_tunnel.ko)
fi
# The netd profile links ESP algorithms and the NFLOG transport into Image.
# Require the complete set, including PF_KEY as a loadable module.
if [[ $krel == 7.4.0-9-unstable ]] || { [[ $krel =~ ^7[.]3[.]9-([1-9][0-9]*)-unstable$ ]] && (( BASH_REMATCH[1] >= 61 )); }; then
    for flag in XFRM_USER XFRM_INTERFACE XFRM_MIGRATE XFRM_STATISTICS INET_ESP INET6_ESP \
                NETFILTER_XT_TARGET_NFLOG NETFILTER_XT_MATCH_U32 NETFILTER_NETLINK_LOG \
                CRYPTO_CTR CRYPTO_GCM CRYPTO_SEQIV; do
        [[ $(grep -Fxc "CONFIG_$flag=y" "$mod/config") == 1 ]]
    done
    grep -Fxq 'CONFIG_NET_KEY=m' "$mod/config"
    [[ -s $mod/kernel/net/key/af_key.ko.zst || -s $mod/kernel/net/key/af_key.ko ]]
    for file in net/netfilter/xt_NFLOG.ko net/netfilter/xt_u32.ko crypto/seqiv.ko; do
        [[ $(grep -Fxc "kernel/$file" "$mod/modules.builtin") == 1 ]]
    done
    promoted+=(crypto/ctr.ko crypto/gcm.ko net/netfilter/nfnetlink_log.ko)
fi
for file in "${promoted[@]}"; do
    [[ $(grep -Fxc "kernel/$file" "$mod/modules.builtin") == 1 ]]
    grep -Fxq "$file" retained
    for suffix in '' .gz .xz .zst; do [[ ! -e $mod/kernel/$file$suffix ]]; done
    grep -Fxv "$file" retained >next
    mv next retained
done
bash o82-ambient/retain-modules.sh "$mod/kernel" retained

digest() { sha256sum <"$1" | cut -d' ' -f1; }
manifest() { [[ $(grep -Fxc "$1=$2" "$bundle/manifest") == 1 ]]; }
manifest kernel_release "$krel"
manifest modules_sha256 "$(digest "$bundle/modules.sha256")"
raw=$(digest "$mod/vmlinuz")
for profile in linux userdata; do
    manifest "${profile}_kernel_sha256" "$raw"
    manifest "${profile}_image_sha256" "$(digest "$bundle/$profile.img")"
done
jq -e --arg r "$krel" --arg h "$raw" '.kernel_release==$r and .raw_image_sha256==$h' "$bundle/super-profiles.json" >/dev/null
for dir in "$bundle/shared-signing-input" "$identity/unified"; do
    (cd "$dir"; sha256sum -c --quiet --strict SHA256SUMS)
    cmp "$dir/modules.sha256" "$bundle/modules.sha256"
    jq -e --arg r "$krel" --arg sha "$(digest "$dir/senemos-uke-unified.boot.img")" \
        --arg cert "$(digest "$identity/module-signing.x509")" --arg config "$(digest "$dir/.config")" \
        --arg modules "$(digest "$bundle/modules.sha256")" '
        .release_id==$r and .architecture=="aarch64" and .boot.boot_sha256==$sha and
        .module_certificate_sha256==$cert and .module_inventory_sha256==$modules and .config_sha256==$config
    ' "$dir/unified-boot-manifest.json" >/dev/null
done
cmp "$bundle/shared-signing-input/senemos-uke-unified.boot.img" "$bundle/linux.img"
cmp "$bundle/shared-signing-input/.config" "$mod/config"
(cd "$bundle/provisioning-images"; sha256sum -c --quiet --strict SHA256SUMS)
(cd "$mod"; find kernel -type f -print0 | sort -z | xargs -0 -r sha256sum) | cmp - "$bundle/modules.sha256"
