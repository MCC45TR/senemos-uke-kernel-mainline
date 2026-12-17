#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC only. Verify the local kernel and the three Android module groups offline.
set -Eeuo pipefail
umask 077
export LC_ALL=C
standalone=false
if [[ ${1:-} == --standalone ]];then standalone=true;shift;fi
[[ $# == 2 || $# == 3 ]] || { echo "Usage: $0 [--standalone] LINUX_SOURCE SENEMOS_OUTPUT [NEW_MODULE_TREE]" >&2;exit 2; }
linux=$(realpath -e "$1")
dev=$(realpath -e "$2")
repo=$(cd "$(dirname "$0")/../../.." && pwd)
android=$repo/boot/initramfs/android
out=
if [[ $# == 3 ]];then
    out=$(realpath -e "$(dirname -- "$3")")/$(basename -- "$3")
    [[ ! -e $out && ! -L $out ]]
    work=$(mktemp -d "$(dirname "$out")/.penguin-modules.XXXXXXXX")
else
    work=$(mktemp -d)
fi
trap 'find "$work" -depth -delete' EXIT
cd "$work"
cp --reflink=auto "$dev"/{Image,config,modules.tar.zst,kernel.release,sm7675-xiaomi-uke.dtb,signing_key.x509,System.map,Module.symvers,SHA256SUMS} .
sha256sum -c --strict --quiet SHA256SUMS
bash "$repo/tools/boot/audit-android-kernel.sh" "$linux" "$work" both >&2
release=$(<kernel.release)
[[ $release =~ ^7\.3\.[0-9]+-uke-local$ ]]
boot=(CONFIG_INITRAMFS_FORCE=y)
if [[ $standalone == true ]];then
    boot=('CONFIG_CMDLINE=""' CONFIG_BLK_DEV_INITRD=y CONFIG_RD_GZIP=y)
    bash "$linux/scripts/extract-ikconfig" Image | cmp - config
    # With an empty CMDLINE, arm64 Kconfig omits the choice and both
    # dependent force options. Check the entire resolved config delta.
    (cd "$linux/..";sha256sum --strict --quiet -c SHA256SUMS)
    sed -e '/^CONFIG_INITRAMFS_FORCE=y$/d' -e 's/^CONFIG_CMDLINE=.*/CONFIG_CMDLINE=""/' \
        -e '/^# CONFIG_CMDLINE_FROM_BOOTLOADER is not set$/d' -e '/^CONFIG_CMDLINE_FORCE=y$/d' \
        "$linux/../base.config" | cmp - config
    if grep -Eq '^CONFIG_(CMDLINE_FORCE|INITRAMFS_FORCE|QCOM_UKE_FEDORA_ROOT_SELECTOR)=y$' config;then exit 1;fi
    patch --dry-run --batch --force --reverse --fuzz=0 -p1 -d "$linux" \
        <"$repo/kernel/patches/boot/googlebookos/0001-arm64-uke-scope-fedora-root-selector.patch" >&2
    while read -r opt;do grep -Fxq "$opt" config;done <"$repo/kernel/configs/features/uke-android17.config"
fi
for key in CONFIG_QCOM_UKE_ABL_DT=y CONFIG_FW_LOADER=y CONFIG_BOOT_CONFIG=y CONFIG_BOOT_CONFIG_FORCE=y "${boot[@]}" \
           CONFIG_HW_RANDOM=y CONFIG_HW_RANDOM_ARM_SMCCC_TRNG=y \
           CONFIG_TEE=y CONFIG_QCOM_SCM=y CONFIG_QCOMTEE=m CONFIG_BLK_DEV_BSG=y CONFIG_SCSI_UFS_BSG=y \
           CONFIG_MODULE_SIG_FORCE=y CONFIG_SECURITY_SELINUX=y CONFIG_IKCONFIG_PROC=y; do
    grep -Fxq "$key" config || { echo "Missing $key" >&2;exit 1; }
done
grep -Fxq 'CONFIG_INITRAMFS_SOURCE=""' config
# The UFS listener uses the legacy Android suspend blockers. Check the
# resolved image, including the bound and cleanup of idle names.
for key in CONFIG_PM_WAKELOCKS=y CONFIG_PM_WAKELOCKS_LIMIT=100 CONFIG_PM_WAKELOCKS_GC=y;do
    grep -Fxq "$key" config || { echo "Missing $key" >&2;exit 1; }
done
for sym in pm_wake_lock pm_wake_unlock;do
    grep -Eq "^[[:xdigit:]]+ [tT] $sym$" System.map || { echo "Missing $sym" >&2;exit 1; }
done
# The small standalone DTB identifies the board. The real boot path
# transforms the bootloader FDT and selects a fitted panel in the kernel.
for sym in uke_abl_prepare_fdt uke_abl_prepare_cmdline tee_device_alloc \
           qcom_scm_qtee_invoke_smc qcom_scm_qtee_callback_response;do
    grep -Eq "^[[:xdigit:]]+ T $sym$" System.map
done
grep -Eq '^[[:xdigit:]]+ [tT] smccc_trng_read$' System.map
for sym in uke_ufs_overlay uke_usb_overlay uke_native_panels;do
    grep -Eq "^[[:xdigit:]]+ [dr] $sym$" System.map
done
echo 'Verified Senemos ABL handoff, UFS, USB and panel selection symbols.' >&2
mode=shared
if [[ $standalone == true ]];then
    mode=standalone
    for flag in SPMI SPMI_MSM_PMIC_ARB MFD_SPMI_PMIC NVMEM REBOOT_MODE INPUT_PM8941_PWRKEY;do
        grep -Fxq "CONFIG_$flag=y" config
    done
    for flag in NVMEM_SPMI_SDAM NVMEM_REBOOT_MODE POWER_RESET_QCOM_PON;do
        grep -Fxq "CONFIG_$flag=m" config
    done
fi
bash "$repo/boot/android17/penguin/early-modules.sh" "$mode" >early
count=$(wc -l <early)
# The 7.3.9 Uke configuration uses modular RC with CEC remote support.
# Preserve the older, signed 7.3.8 display inventory independently.
grep -Fxq CONFIG_RC_CORE=m config
grep -Fxq CONFIG_MEDIA_CEC_RC=y config
sed -e '/^kernel\/drivers\/media\/cec\/core\/cec\.ko\.zst$/i kernel/drivers/media/rc/rc-core.ko' \
    -e 's/\.zst$//' "$android/uke-android17-display.modules" >late
cp "$repo/boot/android17/penguin/system.modules" system
[[ $(wc -l <system) == 3 && $(wc -l <late) == 22 ]]
cat early system late >selected
[[ $(sort -u selected|wc -l) == $((count+25)) ]]
tar --zstd -xf modules.tar.zst --no-same-owner --no-same-permissions -- "lib/modules/$release/kernel"
openssl x509 -inform DER -in signing_key.x509 -out cert.pem
prefix=lib/modules/$release
touch "$prefix/modules.order" "$prefix/modules.builtin" "$prefix/modules.builtin.modinfo"
depmod -b "$work" "$release"
declare -A loaded=()
while IFS= read -r path; do
    [[ $path =~ ^kernel/([a-zA-Z0-9_-]+/)*[a-zA-Z0-9_-]+\.ko$ ]]
    file=$prefix/$path
    [[ -f $file && ! -L $file && $(modinfo -F vermagic "$file") == "$release "* ]]
    perl "$linux/scripts/extract-module-sig.pl" -0 "$file" >body 2>extract.log
    perl "$linux/scripts/extract-module-sig.pl" -s "$file" >signature.der 2>>extract.log
    openssl cms -verify -binary -inform DER -in signature.der -content body \
        -certfile cert.pem -nointern -noverify -out /dev/null 2>verify.log
    deps=$(awk -v p="$path:" '$1==p { $1="";print;ok=1 } END{exit !ok}' "$prefix/modules.dep")
    for dep in $deps;do
        [[ ${loaded[$dep]:-} == yes ]] || { echo "Missing dependency $dep before $path" >&2;exit 1; }
    done
    loaded[$path]=yes
    sha256sum "$file" >>modules.verified
done <selected
if [[ $standalone == true ]];then
    for pair in nvmem/nvmem_qcom-spmi-sdam:qcom,spmi-sdam \
                power/reset/nvmem-reboot-mode:nvmem-reboot-mode power/reset/qcom-pon:qcom,pm8998-pon;do
        modinfo -F alias "$prefix/kernel/drivers/${pair%:*}.ko" |grep -Fx "of:N*T*C${pair#*:}" >/dev/null
    done
fi
# The stock Uke RPMB listener uses UFS BSG. QTEE binds to the
# platform device created by SCM on a supported board.
qtee=kernel/drivers/tee/qcomtee/qcomtee.ko
grep -Fxq "$qtee" early
modinfo -F alias "$prefix/$qtee" | grep -Fxq platform:qcomtee
echo 'Verified QTEE platform binding, SCM functions and UFS BSG support.' >&2
# MSM requests basenames under qcom/. The touch driver declares full
# firmware paths for both panel vendors in its module metadata.
strings "$prefix/kernel/drivers/gpu/drm/msm/msm.ko" >gpu.names
modinfo -F firmware "$prefix/kernel/drivers/input/touchscreen/nt36532-uke/nt36532-uke-touch.ko" >touch.names
while read -r sum firmware;do
    case $firmware in
        qcom/gen71100_*) grep -Fxq "${firmware#qcom/}" gpu.names;;
        qcom/uke/touch/*) grep -Fxq "$firmware" touch.names;;
        *) exit 1;;
    esac
done <"$android/uke-android17-display.sha256"
echo 'Verified GPU firmware names and touch module declarations.' >&2
# Android init uses libmodprobe instead of dracut. ICE must select wrapped
# keys before the UFS host probes. Never switch modes on a live controller.
ice=kernel/drivers/soc/qcom/qcom_ice.ko
ufs=kernel/drivers/ufs/host/ufs-qcom.ko
grep -Fxq "$ice" early
grep -Fxq "$ufs" early
modinfo -F parm "$prefix/$ice" | grep -E '^use_wrapped_keys:.*\(bool\)$' >/dev/null
awk -v host="$ufs:" -v ice="$ice" '$1==host {for(i=2;i<=NF;i++) if($i==ice) ok=1} END{exit !ok}' "$prefix/modules.dep"
sed '/^[[:space:]]*#/d; /^[[:space:]]*$/d' "$android/../dracut/uke-hwkm.conf" >modules.options
printf '%s\n' 'options qcom_ice use_wrapped_keys=1' | cmp - modules.options
{
    printf 'release=%s\n' "$release"
    if [[ $standalone == true ]];then echo 'boot_profile=penguin-standalone-v4';fi
    sha256sum Image config sm7675-xiaomi-uke.dtb modules.tar.zst modules.verified early system late modules.options
} >senemos.txt
if [[ -n $out ]]; then
    for group in early system late;do
        target=staged/first_stage_ramdisk/lib/modules/$release
        if [[ $group == system ]];then target=staged/system_dlkm/lib/modules;fi
        if [[ $group == late ]];then target=staged/vendor_dlkm/lib/modules/uke-display;fi
        install -Dm644 "$group" "$target/modules.load"
        while read -r path; do
            install -Dm644 "$prefix/$path" "$target/$path"
            cmp "$prefix/$path" "$target/$path"
        done < "$group"
        awk 'NR==FNR {keep[$1]=1;next}
             {p=$1; sub(/:$/,"",p); if(keep[p]) {
                 printf "%s", $1; for(i=2;i<=NF;i++) if(keep[$i]) printf " %s",$i; print ""
             }}' "$group" "$prefix/modules.dep" > "$target/modules.dep"
        [[ $(wc -l < "$target/modules.dep") == $(wc -l < "$group") ]]
        touch "$target"/modules.{alias,blocklist,options,softdep,preloaded}
        if [[ $group == early ]];then install -m644 modules.options "$target/modules.options";fi
    done
    cp senemos.txt modules.verified staged/
    (cd staged; find . -type f ! -name SHA256SUMS -print0 |sort -z|xargs -0 sha256sum >SHA256SUMS)
    mv -Tn staged "$out"
    [[ ! -d staged ]]
fi
cat senemos.txt
echo "Verified $count first-stage, 3 system and 22 display modules. Development only. No embedded initramfs." >&2
