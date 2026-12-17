#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC only. Verify the local kernel and both Android module groups offline.
set -Eeuo pipefail
umask 077
export LC_ALL=C
[[ $# == 2 || $# == 3 ]] || { echo "Usage: $0 LINUX_SOURCE SENEMOS_OUTPUT [NEW_MODULE_TREE]" >&2;exit 2; }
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
for key in CONFIG_BOOT_CONFIG=y CONFIG_BOOT_CONFIG_FORCE=y CONFIG_INITRAMFS_FORCE=y \
           CONFIG_MODULE_SIG_FORCE=y CONFIG_SECURITY_SELINUX=y CONFIG_IKCONFIG_PROC=y; do
    grep -Fxq "$key" config || { echo "Missing $key" >&2;exit 1; }
done
grep -Fxq 'CONFIG_INITRAMFS_SOURCE=""' config
sed 's/\.zst$//' "$android/uke-android17.modules" >early
# The 7.3.9 Uke configuration uses modular RC with CEC remote support.
# Preserve the older, signed 7.3.8 display inventory independently.
grep -Fxq CONFIG_RC_CORE=m config
grep -Fxq CONFIG_MEDIA_CEC_RC=y config
sed -e '/^kernel\/drivers\/media\/cec\/core\/cec\.ko\.zst$/i kernel/drivers/media/rc/rc-core.ko' \
    -e 's/\.zst$//' "$android/uke-android17-display.modules" >late
[[ $(wc -l <early) == 35 && $(wc -l <late) == 22 ]]
cat early late >selected
[[ $(sort -u selected|wc -l) == 57 ]]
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
    sha256sum Image config sm7675-xiaomi-uke.dtb modules.tar.zst modules.verified early late modules.options
} >senemos.txt
if [[ -n $out ]]; then
    for group in early late;do
        target=staged/first_stage_ramdisk/lib/modules/$release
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
echo 'Verified 35 first-stage and 22 display modules. Development only. No embedded initramfs.' >&2
