#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC regression checks. Never boot this development archive on a device.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 2 ]] || { echo "Usage: $0 LINUX_SOURCE SENEMOS_OUTPUT" >&2;exit 2; }
here=$(cd "$(dirname "$0")/../../boot/android17/penguin" && pwd)
linux=$(realpath -e "$1")
src=$(realpath -e "$2")
work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
cd "$work"
for dir in a b; do
    bash "$here/check-senemos.sh" "$linux" "$src" "$dir" > "$dir.txt"
    cmp "$dir.txt" "$dir/senemos.txt"
    (cd "$dir";sha256sum -c --strict --quiet SHA256SUMS)
done
diff -qr a b
release=$(<"$src/kernel.release")
early=a/first_stage_ramdisk/lib/modules/$release
late=a/vendor_dlkm/lib/modules/uke-display
system=a/system_dlkm/lib/modules
cmp "$here/system.modules" "$system/modules.load"
[[ $(wc -l <a/modules.verified) == 60 ]]
printf '%s\n' 'options qcom_ice use_wrapped_keys=1' | cmp - "$early/modules.options"
[[ ! -s $late/modules.options ]]
grep '  modules.options$' a/senemos.txt | (cd "$early";sha256sum --strict -c -)
cp "$early/modules.options" saved.options
printf '%s\n' 'options qcom_ice use_wrapped_keys=0' >"$early/modules.options"
if (cd a;sha256sum --strict --status -c SHA256SUMS);then exit 1;fi
cp saved.options "$early/modules.options"
grep -Fxq 'kernel/drivers/media/cec/core/cec.ko: kernel/drivers/media/rc/rc-core.ko' "$late/modules.dep"
for group in "$early" "$system" "$late";do
    awk 'NR==FNR {at[$1]=NR;next}
        {sub(/:$/,"",$1); if(!at[$1]) exit 1;for(i=2;i<=NF;i++) if (!at[$i]||at[$i]>=at[$1])exit 1}' \
        "$group/modules.load" "$group/modules.dep"
done
if bash "$here/check-senemos.sh" "$linux" "$src" a >/dev/null 2>&1;then exit 1;fi
(cd a;sha256sum -c --quiet --strict SHA256SUMS)
mkdir invalid
cp --reflink=auto "$src"/{Image,config,modules.tar.zst,kernel.release,sm7675-xiaomi-uke.dtb,signing_key.x509,System.map,Module.symvers,SHA256SUMS} invalid/
# Refuse a target without the fitted panel table even with a fresh receipt.
sed -i '/ uke_native_panels$/d' invalid/System.map
(cd invalid;sha256sum Image config modules.tar.zst kernel.release sm7675-xiaomi-uke.dtb signing_key.x509 System.map Module.symvers >SHA256SUMS)
if bash "$here/check-senemos.sh" "$linux" invalid refused >refusal 2>&1;then exit 1;fi
[[ ! -e refused ]]
for sym in pm_wake_lock pm_wake_unlock;do
    sed "/ $sym\$/d" "$src/System.map" >invalid/System.map
    (cd invalid;sha256sum Image config modules.tar.zst kernel.release sm7675-xiaomi-uke.dtb signing_key.x509 System.map Module.symvers >SHA256SUMS)
    if bash "$here/check-senemos.sh" "$linux" invalid refused >refusal 2>&1;then exit 1;fi
    grep -Fxq "Missing $sym" refusal
    [[ ! -e refused ]]
done
cp "$src/System.map" invalid/
# An internally consistent archive digest cannot replace a signed dependency.
mkdir unpack
tar -C unpack --zstd -xf invalid/modules.tar.zst
mv "unpack/lib/modules/$release/kernel/drivers/media/rc/rc-core.ko" withheld
tar -C unpack -cf - lib | zstd -q -3 >invalid/modules.tar.zst
(cd invalid;sha256sum Image config modules.tar.zst kernel.release sm7675-xiaomi-uke.dtb signing_key.x509 System.map Module.symvers >SHA256SUMS)
if bash "$here/check-senemos.sh" "$linux" invalid refused >refusal 2>&1;then exit 1;fi
[[ ! -e refused ]]
echo 'PASS PenguinOS Senemos signature, load order, repeatability, collision and missing RC module checks'
