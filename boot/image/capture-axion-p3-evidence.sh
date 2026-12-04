#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Capture the fitted AxionOS P3 witness over an isolated USB ADB transport.
set +x
set -Eeuo pipefail
export LC_ALL=C
umask 077

if (( $# != 6 )); then
    printf 'Usage: %s VERIFIED_BOOT_DIR VERIFIED_AVB_DIR COHORT_REPORT FITTED_READBACK APPROVED_ADB_KEY NEW_WITNESS\n' "${0##*/}" >&2
    exit 64
fi
reject() { printf 'AxionOS P3 capture refused. %s\n' "$1" >&2; exit 1; }
digest() { sha256sum < "$1" | cut -d ' ' -f 1; }
(( EUID != 0 )) || reject 'Use the desktop account with USB ADB access.'
here=$(cd -- "$(dirname -- "$0")" && pwd -P)
boot_dir=$(realpath -e -- "$1")
avb_dir=$(realpath -e -- "$2")
cohort=$3
readback=$4
approved_key=$5
output=$(realpath -m -- "$6")
boot=$boot_dir/senemos-uke-unified.boot.img
receipt=$avb_dir/avb-receipt.json
for file in "$cohort" "$readback"; do
    [[ -f $file && ! -L $file && $(stat -c %s -- "$file") -le 16384 ]] ||
        reject 'Bounded regular cohort and fitted readback records are required.'
done
[[ -f $boot && ! -L $boot && -f $receipt && ! -L $receipt ]] ||
    reject 'The verified boot and AVB inputs are missing.'
[[ ! -e $6 && ! -L $6 && -d ${output%/*} ]] || reject 'The witness output must be new.'
[[ -f $approved_key && ! -L $approved_key &&
   $(stat -c '%u:%a:%h' -- "$approved_key") =~ ^$(id -u):[46]00:1$ &&
   $(stat -c %s -- "$approved_key") -le 8192 ]] || reject 'A private approved ADB key is required.'

boot_sha=$(digest "$boot")
receipt_sha=$(digest "$receipt")
jq -es --arg boot "$boot_sha" --arg receipt "$receipt_sha" '
    length == 1 and (.[0] | .schema_version == 1 and .evidence_class == "source-built" and
        .receipt_sha256 == $receipt and .images["boot.img"] == $boot and
        (.vbmeta_digest | test("^[a-f0-9]{64}$")))
' "$cohort" >/dev/null || reject 'The verified source-built cohort does not match the images.'
vbmeta_digest=$(jq -er .vbmeta_digest "$cohort")
fitted=$(jq -ser --arg sha "$boot_sha" '
    select(length == 1) | .[0] |
    select(keys == ["adb_serial","board_compatible","boot_sha256","schema_version","slot_suffix","soc_compatible","usb_port"] and
        .schema_version == 1 and .board_compatible == "xiaomi,uke" and .soc_compatible == "qcom,sm7675" and
        .boot_sha256 == $sha and (.slot_suffix == "_a" or .slot_suffix == "_b") and
        (.adb_serial | test("^[A-Za-z0-9._-]{1,64}$")) and
        (.usb_port | test("^usb:[0-9]+-[0-9]+([.][0-9]+)*$"))) |
    [.adb_serial,.usb_port,.slot_suffix] | @tsv
' "$readback") || reject 'An independently measured Uke boot, slot and USB port are required.'
IFS=$'\t' read -r serial port slot <<< "$fitted"

adb=$(command -v adb) || reject 'ADB is required.'
work=$(mktemp -d /tmp/uke-p3.XXXXXXXX)
publication=
server=
socket_dir=
transport_id=
stop_server() {
    transport_id=
    if [[ -n $server ]]; then
        kill -TERM "$server" 2>/dev/null || :
        wait "$server" 2>/dev/null || :
        server=
    fi
    if [[ -n $socket_dir ]]; then
        chmod 0700 "$socket_dir" 2>/dev/null || :
        socket_dir=
    fi
}
cleanup() {
    stop_server
    if [[ -n $publication && -e $publication ]]; then unlink "$publication"; fi
    find "$work" -depth -delete
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

for mode in approved unknown; do mkdir -m0700 -p "$work/$mode/.android"; done
install -m0600 -- "$approved_key" "$work/approved/.android/adbkey"
adb_environment() (
    local private_home=$1
    shift
    ulimit -f 64
    exec env -i PATH="$PATH" LC_ALL=C HOME="$private_home" ANDROID_USER_HOME="$private_home/.android" \
        ADB_LIBUSB=0 ADB_LOCAL_TRANSPORT_MAX_PORT=0 ADB_MDNS_AUTO_CONNECT=0 "$@"
)
adb_environment "$work/unknown" "$adb" keygen "$work/unknown/.android/adbkey" >/dev/null 2>&1 ||
    reject 'Could not generate an isolated unknown test key.'
for mode in approved unknown; do
    adb_environment "$work/$mode" "$adb" pubkey "$work/$mode/.android/adbkey" > "$work/$mode/key.pub" 2>/dev/null ||
        reject 'Could not derive the ADB public key.'
    awk 'NR == 1 && $1 ~ /^[A-Za-z0-9+\/=]+$/ { print $1; found++ } END { exit found != 1 || NR != 1 }' \
        "$work/$mode/key.pub" | sha256sum | cut -d ' ' -f 1 > "$work/$mode/key.sha256"
done
approved_sha=$(<"$work/approved/key.sha256")
unknown_sha=$(<"$work/unknown/key.sha256")
[[ $approved_sha != "$unknown_sha" ]] || reject 'The two host keys must differ.'
jq -e --arg key "$approved_sha" '
    .lab_adb_product == null or .lab_adb_product.owner_public_key_sha256 == $key
' "$receipt" >/dev/null || reject 'The approved host key differs from the enrolled product key.'
port_salt=$(openssl rand -hex 32)
port_sha=$(printf '%s\n%s\n' "$port_salt" "$port" | sha256sum | cut -d ' ' -f 1)

start_server() {
    home=$work/$1
    socket_dir=$(mktemp -d "$work/socket.XXXXXXXX")
    local socket_file=$socket_dir/adb.sock
    socket=localfilesystem:$socket_file
    adb_environment "$home" timeout --foreground --kill-after=1s 120s "$adb" \
        -L "$socket" --one-device "$serial" server nodaemon >/dev/null 2>&1 &
    server=$!
    for (( attempt = 0; attempt < 24; attempt++ )); do
        kill -0 "$server" 2>/dev/null || return 1
        if [[ -S $socket_file ]]; then
            # Prevent an ADB client from binding a replacement unrestricted
            # server if the one-device server stops during a request.
            chmod 0500 "$socket_dir"
            return
        fi
        sleep .25
    done
    return 1
}
adb_call() {
    kill -0 "$server" 2>/dev/null && [[ -S ${socket#localfilesystem:} ]] || return 1
    adb_environment "$home" timeout --kill-after=1s 8s "$adb" -L "$socket" "$@"
}
wait_usb_state() {
    local state=$1 observed_id
    for (( attempt = 0; attempt < 20; attempt++ )); do
        kill -0 "$server" 2>/dev/null && [[ -S ${socket#localfilesystem:} ]] || return 1
        if adb_call devices -l > "$work/devices" 2>/dev/null &&
           observed_id=$(awk -v serial="$serial" -v port="$port" -v state="$state" '
                NR == 1 && $0 != "List of devices attached" { bad = 1 }
                NR > 1 && NF {
                    if ($1 != serial || $2 != state) bad = 1
                    for (i = 3; i <= NF; i++) {
                        if ($i ~ /^usb:/) {
                            ports++
                            if ($i != port) bad = 1
                        }
                        if ($i ~ /^transport_id:/) {
                            transports++
                            if ($i !~ /^transport_id:[1-9][0-9]{0,19}$/) bad = 1
                            id = substr($i, length("transport_id:") + 1)
                        }
                    }
                    rows++
                }
                END {
                    if (bad || rows != 1 || ports != 1 || transports != 1) exit 1
                    print id
                }
           ' "$work/devices"); then
            transport_id=$observed_id
            return 0
        fi
        sleep .5
    done
    return 1
}
adb_usb_shell() {
    [[ -n $transport_id ]] && adb_call -t "$transport_id" shell -n -T -e none "$1"
}

approved_observation() {
    local phase=$1 challenge remote response uid boot_id
    challenge=$(openssl rand -hex 16)
    remote="challenge='$challenge';"
    remote+=$(cat <<'REMOTE'
set -eu
printf '%s\n' "$challenge"
id -u
boot_id=$(cat /proc/sys/kernel/random/boot_id)
case "$boot_id" in *[!0-9a-f-]*) exit 1;; esac
case "$boot_id" in ????????-????-????-????-????????????) ;; *) exit 1;; esac
printf '%s' "$boot_id" | sha256sum | cut -d ' ' -f 1
REMOTE
)
    adb_usb_shell "$remote" > "$work/reply" 2>/dev/null ||
        reject 'The approved USB shell challenge failed.'
    mapfile -t replies < "$work/reply"
    [[ ${#replies[@]} == 3 ]] || reject 'The approved USB challenge reply is malformed.'
    response=${replies[0]}
    uid=${replies[1]}
    boot_id=${replies[2]}
    [[ $response == "$challenge" && $uid == 2000 && $boot_id =~ ^[0-9a-f]{64}$ ]] ||
        reject 'The approved USB shell identity differs.'
    jq -n --arg challenge "$challenge" --arg response "$response" --arg boot_id "$boot_id" \
        --arg key "$approved_sha" --arg port "$port_sha" '
        {transport:"usb",state:"device",usb_port_sha256:$port,key_sha256:$key,
         boot_id_sha256:$boot_id,$challenge,$response,shell_uid:2000}
    ' > "$work/$phase.json"
}

start_server approved && wait_usb_state device || reject 'The approved key did not reach the expected USB device.'
approved_observation approved-before
runtime=$(cat <<'REMOTE'
set -eu
printf 'architecture\t%s\nrelease_id\t%s\nselinux\t%s\nsoc_id\t%s\n' \
  "$(uname -m)" "$(uname -r)" "$(getenforce)" "$(cat /sys/devices/soc0/soc_id)"
ps -A -o PID,NAME | grep -E '^[[:space:]]*1[[:space:]]+' |
    while read -r pid name; do printf 'pid1\t%s\n' "$name"; done
for name in ro.product.cpu.abi ro.product.device ro.product.product.device ro.axion.version \
    ro.boot.slot_suffix ro.boot.bootdevice ro.boot.boot_devices \
    ro.boot.vbmeta.digest ro.boot.vbmeta.device_state ro.boot.verifiedbootstate \
    ro.boot.veritymode ro.boot.flash.locked ro.crypto.metadata.enabled ro.crypto.state ro.crypto.type \
    ro.crypto.metadata_init_delete_all_keys.enabled \
    ro.adb.secure ro.debuggable ro.secure sys.usb.state sys.usb.configfs \
    sys.boot_completed vold.checkpoint_committed init.svc.update_engine init.svc.update_verifier; do
    printf '%s\t%s\n' "$name" "$(getprop "$name")"
done
mapper=/dev/block/mapper/userdata
test -b "$mapper"
mapper_target=$(readlink "$mapper")
mapper_device=$(stat -L -c '%t:%T' "$mapper")
grep -E '^[0-9]+ [0-9]+ [0-9]+:[0-9]+ [^ ]+ (/data|/metadata) ' /proc/self/mountinfo |
    while IFS= read -r mount; do printf 'mount\t%s\n' "$mount"; done
test "$(readlink "$mapper")" = "$mapper_target"
test "$(stat -L -c '%t:%T' "$mapper")" = "$mapper_device"
printf 'data_mapper_target\t%s\ndata_mapper_device_hex\t%s\n' "$mapper_target" "$mapper_device"
service list | grep -E '^[[:space:]]*[0-9]+[[:space:]]+(vold|android[.]hardware[.]security[.]keymint[.]IKeyMintDevice/default|android[.]hardware[.]boot[.]IBootControl/default|android[.]hardware[.]usb[.]gadget[.]IUsbGadget/default):' |
    while read -r number name description; do
        case "${name%:}" in
            android.hardware.boot.IBootControl/default) printf 'boot_control\t%s\n' "${name%:}" ;;
            android.hardware.usb.gadget.IUsbGadget/default) printf 'usb_gadget_service\t%s\n' "${name%:}" ;;
            *) printf 'binder\t%s\n' "${name%:}" ;;
        esac
    done
REMOTE
)
adb_usb_shell "$runtime" > "$work/runtime" 2>/dev/null ||
    reject 'The bounded Android runtime observation failed.'
mapper_hex=$(awk -F '\t' '$1 == "data_mapper_device_hex" {print $2}' "$work/runtime")
[[ $mapper_hex =~ ^([0-9a-fA-F]{1,6}):([0-9a-fA-F]{1,6})$ ]] ||
    reject 'The userdata mapper device number is missing or invalid.'
printf -v mapper_device '%u:%u' "$((16#${BASH_REMATCH[1]}))" "$((16#${BASH_REMATCH[2]}))"
awk -F '\t' -v slot="$slot" -v vbmeta="$vbmeta_digest" '
    $1 == "ro.boot.slot_suffix" { slots++; if ($2 != slot) bad = 1 }
    $1 == "ro.boot.vbmeta.digest" { digests++; if ($2 != vbmeta) bad = 1 }
    END { exit (bad || slots != 1 || digests != 1) }
' "$work/runtime" || reject 'The fitted slot or chained vbmeta digest differs.'
stop_server

start_server unknown && wait_usb_state unauthorized || reject 'The unknown key was not refused on the same USB port.'
if adb_usb_shell 'id -u' > "$work/unknown-shell.out" 2> "$work/unknown-shell.err"; then
    reject 'The unknown key unexpectedly opened an ADB shell.'
fi
[[ ! -s $work/unknown-shell.out ]] && grep -Fxq 'adb: device unauthorized.' "$work/unknown-shell.err" ||
    reject 'The unknown shell did not report an authorization refusal.'
stop_server
jq -n --arg port "$port_sha" --arg key "$unknown_sha" '
    {transport:"usb",state:"unauthorized",usb_port_sha256:$port,key_sha256:$key,shell_result:"device unauthorized"}
' > "$work/unknown.json"

start_server approved && wait_usb_state device || reject 'The approved USB transport did not return.'
approved_observation approved-after
stop_server

publication=$(mktemp -- "${output}.capture.XXXXXXXX")
jq -en --rawfile lines "$work/runtime" --arg boot "$boot_sha" --arg receipt "$receipt_sha" \
    --arg slot "$slot" --arg vbmeta "$vbmeta_digest" --arg mapper_device "$mapper_device" \
    --slurpfile manifest "$boot_dir/unified-boot-manifest.json" --slurpfile before "$work/approved-before.json" \
    --slurpfile after "$work/approved-after.json" --slurpfile unknown "$work/unknown.json" '
    def single: if length == 1 then .[0] else error("duplicate or missing observation") end;
    ($lines | split("\n") | map(select(length > 0) | split("\t") |
        if length == 2 then . else error("malformed observation") end)) as $rows |
    def value($key): [$rows[] | select(.[0] == $key) | .[1]] | single;
    def observed($key): value($key) | if . == "" then null else . end;
    def optional_service($key):
        [$rows[] | select(.[0] == $key) | .[1]] | if length == 0 then null else single end;
    def mount($target):
        [$rows[] | select(.[0] == "mount") | .[1] | split(" ") | select(.[4] == $target) |
            . as $fields | index("-") as $separator |
            if $separator >= 6 and length == $separator + 4 then
                {device:$fields[2], root:$fields[3], filesystem:$fields[$separator+1], source:$fields[$separator+2]} +
                (if $target == "/data" then
                   {super_options:($fields[$separator+3] | split(",") | map(select(. == "rw" or . == "inlinecrypt")))}
                 else {} end)
            else error("malformed mount observation") end] | single;
    select(value("ro.boot.slot_suffix") == $slot and value("ro.boot.vbmeta.digest") == $vbmeta) |
    {schema_version:5,evidence_class:"physical",
        boot:{abi:value("ro.product.cpu.abi"),architecture:value("architecture"),release_id:value("release_id"),
              slot_suffix:$slot,pid1:value("pid1"),selinux:value("selinux"),axion_version:value("ro.axion.version"),
              boot_device:value("ro.boot.bootdevice"),boot_devices:value("ro.boot.boot_devices"),
              boot_control:value("boot_control"),
              device:value("ro.product.device"),product_device:value("ro.product.product.device"),
              board_compatible:"xiaomi,uke",soc_compatible:"qcom,sm7675",soc_id:(value("soc_id")|tonumber),
              profile_id:$manifest[0].android_bootstrap.profile_id,boot_sha256:$boot,avb_receipt_sha256:$receipt,
              vbmeta_digest:$vbmeta,verifiedbootstate:value("ro.boot.verifiedbootstate"),
              vbmeta_device_state:value("ro.boot.vbmeta.device_state"),veritymode:value("ro.boot.veritymode"),
              flash_locked:value("ro.boot.flash.locked")},
        storage:{data:(mount("/data") + {mapper_target:value("data_mapper_target"),mapper_device:$mapper_device}),
                 metadata:mount("/metadata"),
                 ro_crypto_metadata_enabled:value("ro.crypto.metadata.enabled"),
                 ro_crypto_metadata_init_delete_all_keys:value("ro.crypto.metadata_init_delete_all_keys.enabled"),
                 ro_crypto_state:value("ro.crypto.state"),ro_crypto_type:value("ro.crypto.type"),
                 binder_services:[$rows[] | select(.[0] == "binder") | .[1]]},
        runtime:{boot_completed:observed("sys.boot_completed"),
                 checkpoint_committed:observed("vold.checkpoint_committed"),
                 update_engine:observed("init.svc.update_engine"),
                 update_verifier:observed("init.svc.update_verifier")},
        adb:{ro_adb_secure:value("ro.adb.secure"),ro_debuggable:value("ro.debuggable"),ro_secure:value("ro.secure"),
             usb_state:observed("sys.usb.state"),approved_before:$before[0],approved_after:$after[0],unknown:$unknown[0],
             usb_gadget:{configfs:value("sys.usb.configfs"),service:optional_service("usb_gadget_service")}}}
' > "$publication" 2>/dev/null || reject 'The fitted runtime slots, digest or observations do not match.'
bash "$here/verify-axion-p3-evidence.sh" "$boot_dir" "$avb_dir" "$publication"
mv -T --no-clobber -- "$publication" "$output"
[[ ! -e $publication ]] || reject 'The witness output appeared during capture.'
