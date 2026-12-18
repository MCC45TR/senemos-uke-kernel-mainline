#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC only. Check evidence collection on the running Fedora tablet. Read only.
set -Eeuo pipefail
umask 077
export LC_ALL=C
[[ ( $# == 5 || $# == 7 ) && ( $1 == --before || $1 == --after ) ]] || {
    echo "Usage: $0 --before|--after SSH_HELPER GEOMETRY TAG_FILE RECEIPT [SPLIT_PLAN PLAN_SHA256]" >&2;exit 2
}
here=$(dirname "$(realpath -e "$0")")
helper=$(realpath -e "$2")
tag=$(<"$4")
[[ $tag =~ ^[a-f0-9]{16}$ ]]
if [[ $1 == --before ]];then
    [[ ! -e $5 && ! -L $5 ]]
else
    [[ -f $5 && ! -L $5 ]]
fi
device=$(bash "$here/android17-penguin-usb.sh" --fedora "$helper" "$3" "${@:6}")
state=$(timeout 30 bash "$helper" "bash -s -- $tag" <<'FEDORA'
set -Eeuo pipefail
export LC_ALL=C
tr '\0' '\n' </proc/device-tree/compatible |grep -Fxq xiaomi,uke
tr '\0' '\n' </proc/device-tree/compatible |grep -Fxq qcom,sm7675
slot=$(tr ' ' '\n' </proc/cmdline |sed -n 's/^androidboot.slot_suffix=_\([ab]\)$/\1/p')
[[ $slot == a || $slot == b ]]
release=$(uname -r)
[[ $release =~ ^7\.3\.[0-9]+-[1-9][0-9]*-unstable$ && $(findmnt -n -o FSTYPE /) == ext4 ]]
id=$(sed -n 's/^androidboot.serialno = "\([A-Za-z0-9_.-]\{4,64\}\)"$/\1/p' /proc/bootconfig)
[[ $id =~ ^[[:alnum:]_.-]{4,64}$ ]]
# Scope the device fingerprint and boot observation to this single test.
fingerprint(){ printf '%s\0%s' "$1" "$2"|sha256sum|cut -d' ' -f1; }
boot=$(fingerprint "$1" "$(< /proc/sys/kernel/random/boot_id)")
unit=$(fingerprint "$1" "$id")
cd "/usr/lib/senemos/kernel-updates/$release"
owner=$(rpm -qf --qf '%{NAME} %{VERSION}-%{RELEASE} %|RSAHEADER?{yes}:{no}|' linux.img)
[[ $owner == "senemos-uke-linux-kernel-mainline-dev-core ${release%-unstable}.fc"*' yes' ]]
digest=$(sha256sum <linux.img|cut -d' ' -f1)
[[ $(rpm -qf --dump linux.img |awk -v path="$PWD/linux.img" '$1==path{print $4}') == "$digest" ]]
jq -e --arg release "$release" --arg hash "$digest" '
    .release_id==$release and .boot.boot_sha256==$hash and .boot.external_ramdisk_bytes==0
    and .boot.boot_bytes==100663296' shared-signing-input/unified-boot-manifest.json >/dev/null
# Only accept the reviewed Android 17 Uke v4 wrapper. No external command line.
read -ra words <<<"$(od -An -v -N44 -tu4 linux.img |tr '\n' ' ')"
[[ ${#words[@]} == 11 && $(head -c8 linux.img) == ANDROID! && ${words[3]} == 0 &&
   ${words[4]} == 570425768 && ${words[5]} == 1584 && ${words[10]} == 4 &&
   -z $(od -An -v -j44 -N1540 -tu4 linux.img|tr -d '0[:space:]') ]]
for key in PSTORE PSTORE_RAM PSTORE_CONSOLE;do
    grep -Fxq "CONFIG_$key=y" "/usr/lib/modules/$release/config"
done
region=/proc/device-tree/reserved-memory/ramoops_region
hex(){ od -An -tx1 "$region/$1" |tr -d ' \n'; }
[[ -d /sys/bus/platform/drivers/ramoops/a7000000.ramoops_region &&
   $(hex reg) == 00000000a70000000000000000400000 && $(hex console-size) == 00200000 &&
   $(hex record-size) == 00100000 && $(hex pmsg-size) == 00100000 &&
   $(hex mem-type) == 00000000 && -f $region/no-map && ! -s $region/no-map ]]
[[ $(findmnt -n -o FSTYPE /sys/fs/pstore) == pstore ]]
systemctl is-enabled --quiet systemd-pstore.service
systemctl is-active --quiet systemd-journald.service
# Ensure this SSH user has current system log access, without exporting logs.
journalctl --boot=0 -q -a --no-pager -o cat --output-fields=MESSAGE _TRANSPORT=kernel \
    --grep='^Linux version ' |grep -F "Linux version $release " >/dev/null
jq -cn --arg release "$release" --arg slot "$slot" --arg image "$digest" --arg boot "$boot" --arg unit "$unit" \
    '{kernel:$release,slot:$slot,installed_image:$image,boot:$boot,unit:$unit,
      header:4,os_version:"17.0.0",patch_month:"2026-08",console_bytes:2097152}'
FEDORA
) || { echo 'Cannot establish Fedora image, pstore or journal prerequisites' >&2;exit 1; }
snapshot=$(jq -ce --argjson d "$device" --arg tag "$tag" --arg plan "${7:-}" '
    select(.kernel==$d.kernel and .slot==$d.slot and $d.geometry=="matched" and
        all(.installed_image,.unit,.boot; test("^[a-f0-9]{64}$")) and
        .header==4 and .console_bytes==2097152) |
    .+{root:$d.root,tag:$tag} | if $plan=="" then . else .+{split_plan_sha256:$plan} end' <<<"$state")
if [[ $1 == --before ]];then
    (set -C; printf '%s\n' "$snapshot" >"$5")
    echo 'PASS installed v4 image, ramoops layout and current system journal access'
else
    jq -se --argjson now "$snapshot" '
        if length!=1 or (.[0].boot|test("^[a-f0-9]{64}$")|not) then error("Invalid original observation")
        elif .[0].boot==$now.boot then error("Still on the original Fedora boot")
        elif (.[0]|del(.boot))!=($now|del(.boot)) then error("Return identity, slot or image changed")
        else true end' "$5" >/dev/null
    if bash "$here/android17-penguin-ram-log.sh" --fedora "$4" "$helper";then exit 0;fi
    # A panic or a hard reset may leave a console without all three events.
    # Classify it at the source. Never treat this as a successful observation.
    hint=$(timeout 20 bash "$helper" "bash -s -- $tag" <<'PARTIAL'
set -Eeuo pipefail
export LC_ALL=C
journalctl --boot=0 --quiet --no-pager --all --output=cat --output-fields=FILE \
    _COMM=systemd-pstore _SYSTEMD_UNIT=systemd-pstore.service --grep='^PStore console-ramoops-0 ' |
awk -v expected="UKE_RAM_$1" '
    {
        bytes+=length($0)+1
        if (bytes>2097154) {bad=1; exit}
        sub(/\r$/, "")
        if (!sub(/^\[ *[0-9]+\.[0-9]+\] /, "")) {
            if (/UKE_RAM_/) bad=1
            next
        }
    }
    /^Linux version / {
        if (++kernels!=1 || $3!="7.3.9-uke-local") bad=1
    }
    /^Kernel command line: / {
        if (!kernels || ++commands!=1 ||
            $0!="Kernel command line: console=tty0 console=ttyAMA0,115200n8 panic=10 rdinit=/init") bad=1
    }
    /^Run \/init as init process$/ {init=1}
    /UKE_RAM_/ {
        if (NF!=2 || $1!=expected || !init || ++n>2 ||
            (n==1 && $2!="START") ||
            (n==2 && $2!~/^(QTEE_VERSION_OK|NO_TEE|WRONG_BOARD|WRONG_PROVIDER|TIMEOUT|FAILED)$/)) bad=1
    }
    /^(Kernel panic - not syncing:|Oops:|BUG:)/ {fault=1}
    END {
        if (bad || !kernels || !commands) exit 1
        print (n ? "tagged" : "uncorrelated"), (n==2 ? "result" : n ? "start" : init ? "init-request" : "kernel"), (fault ? "fault" : "incomplete")
    }'
PARTIAL
    ) || hint=
    if [[ $hint =~ ^(tagged|uncorrelated)\ (result|start|init-request|kernel)\ (fault|incomplete)$ ]];then
        echo "Partial console only ($hint). Startup outcome unknown." >&2
    else
        echo 'No usable diagnostic console. Startup outcome unknown.' >&2
    fi
    exit 1
fi
