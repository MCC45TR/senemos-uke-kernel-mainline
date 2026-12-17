#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Disposable regular files only. No elevated privileges or hardware.
set -Eeuo pipefail
export LC_ALL=C
umask 077
here=$(cd -- "$(dirname "$0")" && pwd)
tool=$here/../../tools/boot/prepare-fedora-dualboot.sh
[[ $# == 1 || ( $# == 4 && $2 == --geometry ) ]] ||
    { echo "Usage: $0 PC_DISPATCHER [--geometry UKE_GEOMETRY GEOMETRY_SHA256]" >&2; exit 2; }
dispatcher=$(realpath -e "$1")
source_bytes=$((320*1024*1024))
compact=192
linux_bytes=$((40*1024*1024*1024))
data_bytes=$((64*1024*1024*1024))
options=()
profile_user=system_u
if (( $# == 4 ));then
    [[ -f $3 && ! -L $3 && $(stat -c%s "$3") -le 65536 && $4 =~ ^[a-f0-9]{64}$ ]]
    geometry=$(realpath -e "$3")
fi
tmp=$(mktemp -d)
trap 'if ! findmnt -rn -o TARGET | grep -F "$tmp/" >/dev/null; then find "$tmp" -depth -delete; fi' EXIT
cd "$tmp"
(( $(df -B1 --output=avail . | tail -1) > 12884901888 ))
digest() { sha256sum < "$1" | cut -d' ' -f1; }
if (( $# == 4 ));then
    cp "$geometry" geometry.json
    [[ $(digest geometry.json) == "$4" && $(stat -f -c %T .) != tmpfs ]]
    (( $(df -B1 --output=avail . |tail -1)>96*1024*1024*1024 ))
    source_bytes=$(jq -ser 'select(length==1) | .[0] | select(.product=="uke" and
        .partitions.metadata==67108864 and .partitions.super==11274289152) |
        .partitions.userdata |select(type=="number" and .==floor and .%4096==0 and
        .>=140000000000 and .<=549755813888)' geometry.json)
    # Synthetic sizing only. Match the URE planner's MiB alignment and
    # reserve the 4 MiB registration before assigning the remainder.
    linux_bytes=$((64*1024*1024*1024))
    compact=49152
    data_bytes=$(((source_bytes/1048576-4)*1048576-linux_bytes))
    options=(-i 16384 -I 256 -g 32768 -G 16 -J size=64 -O "64bit,metadata_csum_seed,orphan_file")
    profile_user=unconfined_u
fi
profile=/var/lib/senemos/installation/profile
units=/etc/systemd/system
mkdir -p "root$units" "root/var/lib/senemos/installation" root/home/test
for unit in uke-install-profile.service uke-root-grow.service; do
    ln -s /dev/null "root$units/$unit"
done
printf 'format=1\nroot=userdata\n' > "root$profile"
printf '%s\n' 'PARTLABEL=userdata / ext4 defaults,noatime,x-systemd.growfs 0 0' \
    '# Retain calibration settings.' \
    'PARTLABEL=persist /mnt/vendor/persist ext4 ro,noload,nodev,nosuid,noexec,context=system_u:object_r:var_lib_t:s0,nofail,x-systemd.device-timeout=10s 0 0' > root/etc/fstab
chmod 644 root/etc/fstab
dd if=/dev/urandom of=root/home/test/data bs=1M count=4 status=none
ln root/home/test/data root/home/test/other
truncate -s "$source_bytes" source
mkfs.ext4 -q -b 4096 -F -L UKE_LINUX "${options[@]}" -d root source
{
    for file in /etc /etc/fstab "$profile" "$units/uke-install-profile.service"; do
        printf 'sif %s uid 0\nsif %s gid 0\n' "$file" "$file"
    done
    printf 'ea_set /etc/fstab security.selinux system_u:object_r:etc_t:s0\n'
    printf 'ea_set %s security.selinux %s:object_r:var_lib_t:s0\n' "$profile" "$profile_user"
    printf 'ea_set %s security.selinux system_u:object_r:systemd_unit_file_t:s0\n' "$units/uke-install-profile.service"
    printf 'ea_set /home/test/data user.test retained\n'
} > setup
debugfs -w -f setup source > setup-log 2>&1
cat > plan <<JSON
{"format":"ure-multiboot-plan","request":{"action":"setup","userdata_filesystem":"f2fs"},
 "new_rows":[
  {"role":"userdata","label":"userdata","bytes":$data_bytes},
  {"role":"uke_boot_state","label":"uke_boot_state","bytes":4194304},
  {"role":"linux","label":"linux","bytes":$linux_bytes}]}
JSON
if (( $# == 4 ));then
    dumpe2fs -h source 2>/dev/null |grep -E '^(Block count|Block size|Inode count|Inodes per group|Total journal size):'
    echo "Testing sparse ext4, $source_bytes bytes to $compact MiB and $linux_bytes bytes"
fi
copy_options=()
if [[ ${UKE_FEDORA_REFLINK:-0} == 1 ]];then
    e2image -ra source allocated
    mv allocated source
    chmod 0400 source
    copy_options=(--reflink)
fi
pin=$(digest source)
layout=$(digest plan)
"$tool" source "$pin" plan "$layout" "$compact" output "${copy_options[@]}"
image=output/linux.ext4
uuid=$(blkid -p -s UUID -o value source)
jq -e --arg h "$(digest "$image")" --arg p "$pin" --arg s "$layout" \
    --argjson target "$linux_bytes" --argjson bytes "$((compact*1048576))" '
    .scope=="offline-fedora-copy" and .backup_sha256==$p and .image_sha256==$h and
    .plan_sha256==$s and .linux_partition_bytes==$target and .image_bytes==$bytes
' output/copy.json >/dev/null
sed "s/^PARTLABEL=userdata/UUID=$uuid/" root/etc/fstab > expected
verify() {
    local path=$1
    debugfs -R 'cat /etc/fstab' "$path" 2>/dev/null | cmp - expected
    debugfs -R "cat $profile" "$path" 2>/dev/null | cmp - <(printf 'format=1\nroot=linux\n')
    for name in data other; do
        debugfs -R "cat /home/test/$name" "$path" 2>/dev/null | cmp - root/home/test/data
        debugfs -R "stat /home/test/$name" "$path" 2>/dev/null > inode
        grep -q '^Links: 2 ' inode
        grep -Fq 'user.test (8) = "retained"' inode
    done
}
verify "$image"
# Optional PC export. Interoperate with the Android platform decoder in
# the small fixture without allocating another tablet-sized raw image.
if [[ -n ${UKE_ANDROID_SPARSE:-} ]];then
    export_tool=$here/../../tools/boot/export-fedora-dualboot.sh
    cp_pin=$(digest output/copy.json)
    if [[ ${UKE_FEDORA_REFLINK:-0} == 1 ]];then
        "$export_tool" "$UKE_ANDROID_SPARSE" output "$cp_pin" "$layout" sparse --measure | tee measured
        awk -F'[= ]' -v bytes="$(stat -c%s sparse/linux.img)" -v full="$(stat -c%s "$image")" '
            /^Zero blocks=/ && $3>0 && $7>=bytes && $7<full {ok=1}
            END {exit !ok}' measured
        if (( $# == 1 ));then
            # The small image ends in a large hole after its final group
            # metadata. Counting only internal holes overstates the bound.
            awk -F'[= ]' '/^Zero blocks=/ && $7<48*1048576 {ok=1} END {exit !ok}' measured
        fi
    else
        "$export_tool" "$UKE_ANDROID_SPARSE" output "$cp_pin" "$layout" sparse
    fi
    (cd sparse;sha256sum -c --strict --quiet SHA256SUMS)
    jq -e --arg p "$layout" --arg c "$cp_pin" --arg s "$(digest sparse/linux.img)" \
        --slurpfile r output/copy.json '
        .scope=="offline-fedora-sparse" and .partition=="linux" and .flash_targets==[] and
        .plan_sha256==$p and .copy_receipt_sha256==$c and .sha256==$s and
        .raw_sha256==$r[0].image_sha256 and .expanded_bytes==$r[0].image_bytes and
        .linux_partition_bytes==$r[0].linux_partition_bytes' sparse/linux.json >/dev/null
    if (( $# == 1 ));then
        simg2img sparse/linux.img android.raw
        cmp android.raw "$image"
        if [[ ${UKE_FEDORA_REFLINK:-0} == 1 ]];then
            # A codec that tries to write the entire raw image must hit
            # the measured file size limit before a result is published.
            cat > oversize <<'SH'
#!/usr/bin/env bash
ulimit -c 0
trap '' XFSZ
if [[ $1 == encode ]];then
    truncate -s "$(stat -c%s "$2")" "$3" || { echo 'size limit hit';exit 1; }
fi
SH
            chmod 0700 oversize
            if "$export_tool" ./oversize output "$cp_pin" "$layout" bad --measure >reason 2>&1;then exit 1;fi
            grep -Fxq 'size limit hit' reason
            [[ ! -e bad && ! -L bad ]]
        fi
        for args in "$cp_pin $pin" "$layout $layout";do
            read -r a b <<<"$args"
            if "$export_tool" "$UKE_ANDROID_SPARSE" output "$a" "$b" bad >reason 2>&1;then exit 1;fi
            [[ ! -e bad ]]
        done
        cp -a --reflink=always output modified
        printf X >>modified/linux.ext4
        if "$export_tool" "$UKE_ANDROID_SPARSE" modified "$cp_pin" "$layout" bad >reason 2>&1;then exit 1;fi
        grep -Fxq 'Fedora copy digest or length mismatch' reason
        [[ ! -e bad && ! -L bad ]]
        # Even a new receipt for a structurally valid image cannot
        # authorize an old mount policy or an unmasked updater.
        for fault in mounts mask;do
            cp -a --reflink=always output "$fault"
            if [[ $fault == mounts ]];then
                printf 'rm /etc/fstab\nwrite root/etc/fstab /etc/fstab\n' >break-policy
                expected_error='Unexpected restored mount policy'
            else
                printf 'rm %s/uke-userdata-update.service\n' "$units" >break-policy
                expected_error='Missing mask for uke-userdata-update'
            fi
            debugfs -w -f break-policy "$fault/linux.ext4" >debug-log 2>&1
            jq --arg d "$(digest "$fault/linux.ext4")" '.image_sha256=$d' output/copy.json >"$fault/copy.json"
            if "$export_tool" "$UKE_ANDROID_SPARSE" "$fault" "$(digest "$fault/copy.json")" "$layout" bad >reason 2>&1;then exit 1;fi
            grep -Fxq "$expected_error" reason
            [[ ! -e bad && ! -L bad ]]
        done
    fi
fi
cp --sparse=always "$image" restored
# Match the planned Linux partition on a sparse file. Keep the
# original and restored copies separate throughout the replay.
truncate -s "$(jq -r .linux_partition_bytes output/copy.json)" restored
e2fsck -pf restored >/dev/null
resize2fs restored >/dev/null
e2fsck -fn restored >/dev/null
[[ $(dumpe2fs -h restored 2>/dev/null | awk '/^Block count:/ {print $3}') == "$((linux_bytes/4096))" ]]
verify restored
bash "$here/android-storage-contract.sh" "$dispatcher" storage
"$dispatcher" --check-android-storage storage/sys restored storage/userdata storage/metadata
if "$dispatcher" --check-android-storage storage/sys restored source storage/metadata > failure 2>&1; then exit 1; fi
grep -Fq 'userdata has an existing Linux filesystem signature' failure
if (( $# == 4 ));then
    [[ $(digest source) == "$pin" && $(digest "$image") == "$(jq -r .image_sha256 output/copy.json)" ]]
    echo 'PASS sparse Fedora capacity rehearsal, restored files, root policy and protected userdata'
    exit 0
fi
reject() {
    if "$tool" "$@" > rejected 2>&1; then echo 'Accepted invalid input' >&2; exit 1; fi
    [[ ! -e denied && -z $(find . -name 'denied.work.*' -print -quit) ]]
}
reject source "$layout" plan "$layout" 192 denied
reject source "$pin" plan "$pin" 192 denied
reject source "$pin" plan "$layout" 192 output
reject source "$pin" plan "$layout" 49152 denied
reject source "$pin" plan "$layout" 192 denied --unknown
if [[ ${UKE_FEDORA_REFLINK:-0} == 1 ]];then
    cp --reflink=always source stale
    chmod 0600 stale
    free_block=$(debugfs -R ffb stale 2>/dev/null | awk '/^Free blocks found:/ {print $4}')
    [[ $free_block =~ ^[1-9][0-9]*$ ]]
    printf 'STALE' | dd of=stale bs=4096 seek="$free_block" conv=notrunc status=none
    e2fsck -fn stale >/dev/null
    reject stale "$(digest stale)" plan "$layout" 192 denied --reflink
    grep -Fxq 'Reflink requires an exact e2image -ra backup' rejected
    chmod 0600 source
    echo 'PASS verified reflink and stale free-block refusal'
fi
ln -s source alias
reject alias "$pin" plan "$layout" 192 denied
jq '.new_rows+= [.new_rows[-1]]' plan > duplicate
reject source "$pin" duplicate "$(digest duplicate)" 192 denied
jq '.request.action="restore-default"' plan > restore
reject source "$pin" restore "$(digest restore)" 192 denied
cp --sparse=always source changed
debugfs -w -R 'symlink /etc/systemd/system/uke-userdata-accept.service /dev/null' changed >/dev/null 2>&1
reject changed "$(digest changed)" plan "$layout" 192 denied
grep -q 'Existing unit override' rejected
cp --sparse=always source changed
debugfs -w -R "sif $profile mode 0100666" changed >/dev/null 2>&1
reject changed "$(digest changed)" plan "$layout" 192 denied
grep -q 'Unexpected inode' rejected
cp --sparse=always source changed
debugfs -w -R 'ea_rm /etc/fstab security.selinux' changed >/dev/null 2>&1
reject changed "$(digest changed)" plan "$layout" 192 denied
grep -q 'Missing SELinux label' rejected
cp --sparse=always source changed
debugfs -w -R 'ea_set /etc/fstab security.selinux system_u:object_r:unlabeled_t:s0' changed >/dev/null 2>&1
reject changed "$(digest changed)" plan "$layout" 192 denied
grep -q 'Unexpected SELinux label' rejected
cp --sparse=always source changed
debugfs -w -R 'sif /etc/fstab size 64' changed >/dev/null 2>&1
reject changed "$(digest changed)" plan "$layout" 192 denied
grep -q 'Unexpected Fedora mount policy' rejected
[[ $(digest source) == "$pin" && $(digest "$image") == "$(jq -r .image_sha256 output/copy.json)" ]]
echo 'PASS Fedora ext4 copy, profile, 40 GiB growth, hardlinks, xattrs, storage dispatch and refusals'
