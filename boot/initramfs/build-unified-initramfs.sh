#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -Eeuo pipefail
export LC_ALL=C
umask 077

if [[ $# != 8 && $# != 9 ]]; then
    echo "Usage: ${0##*/} GEN_INIT_CPIO DISPATCHER LINUX_GZIP ANDROID_GZIP RELEASE_ID ANDROID_BOOTSTRAP_ID EPOCH NEW_OUTPUT_DIRECTORY [HOST_INSPECTOR]" >&2
    exit 2
fi

generator=$(realpath -e -- "$1")
dispatcher=$(realpath -e -- "$2")
linux=$(realpath -e -- "$3")
android=$(realpath -e -- "$4")
release=$5
bootstrap=$6
epoch=$7
output=$(realpath -m -- "$8")
[[ -x $generator && -x $dispatcher && -f $linux && -f $android ]]
[[ $release =~ ^[a-z0-9_-][a-z0-9._-]{0,62}$ ]]
[[ $bootstrap =~ ^[a-z0-9_-][a-z0-9._-]{0,62}$ ]]
[[ $epoch =~ ^[0-9]{1,10}$ && 10#$epoch -le 4294967295 ]]

program_headers=$(readelf -lW -- "$dispatcher")
dynamic=$(readelf -dW -- "$dispatcher")
if [[ $program_headers == *INTERP* || $dynamic == *NEEDED* ]]; then
    echo "The dispatcher must be statically linked" >&2
    exit 1
fi
machine=$(readelf -hW -- "$dispatcher" | awk -F': *' '/Machine:/ {print $2}')
case $machine in
    'AArch64') architecture=aarch64 ;;
    'Advanced Micro Devices X86-64') architecture=x86_64 ;;
    *) echo "Unsupported dispatcher machine $machine" >&2; exit 1 ;;
esac
verifier=("$dispatcher" --verify)
if [[ $# == 9 ]]; then
    host_inspector=$(realpath -e -- "$9")
    [[ $architecture == aarch64 && -x $host_inspector ]]
    verifier=("$host_inspector" --verify-aarch64)
else
    [[ $architecture == "$(uname -m)" ]]
fi

payload_line() {
    local target=$1 id=$2 path=$3 input_bytes archive_bytes hash
    input_bytes=$(stat -c %s -- "$path")
    ((input_bytes > 0 && input_bytes <= 64 * 1024 * 1024)) || return 1
    archive_bytes=$(gzip -dc -- "$path" | head -c 134217729 | wc -c) || return 1
    ((archive_bytes > 0 && archive_bytes <= 128 * 1024 * 1024)) || return 1
    hash=$(sha256sum < "$path") || return 1
    printf '%s %s %d %d %s\n' "$target" "$id" "$input_bytes" "$archive_bytes" "${hash%% *}"
}

mkdir -m 700 -- "$output"
trap 'find "$output" -maxdepth 1 -type f -delete; rmdir -- "$output"' EXIT
{
    printf 'uke-unified-payloads 1\n%s\n' "$release"
    payload_line linux linux "$linux"
    payload_line android "$bootstrap" "$android"
} > "$output/manifest"

"${verifier[@]}" "$output/manifest" "$linux" "$android"

work=$(mktemp -d -- "$output/.compose.XXXXXXXX")
trap 'find "$work" -depth -delete; find "$output" -maxdepth 1 -type f -delete; rmdir -- "$output"' EXIT
(
    cd -- "$work"
    ln -s -- "$dispatcher" selector
    ln -s -- "$linux" linux
    ln -s -- "$android" android
    ln -s -- ../manifest manifest
    cat > inputs <<'EOF'
dir /dev 0755 0 0
nod /dev/console 0600 0 0 c 5 1
dir /.uke-dispatch 0700 0 0
file /init selector 0755 0 0
file /.uke-dispatch/manifest manifest 0400 0 0
file /.uke-dispatch/linux.cpio.gz linux 0400 0 0
file /.uke-dispatch/android.cpio.gz android 0400 0 0
EOF
    "$generator" -t "$epoch" inputs | gzip -n -9 > ../unified-initramfs.cpio.gz
)
find "$work" -depth -delete
trap 'find "$output" -maxdepth 1 -type f -delete; rmdir -- "$output"' EXIT
outer_hash=$(sha256sum < "$output/unified-initramfs.cpio.gz")
jq -n --arg release "$release" --arg architecture "$architecture" \
    --arg initramfs_sha256 "${outer_hash%% *}" --rawfile manifest "$output/manifest" '
        {schema_version: 1, release_id: $release, architecture: $architecture,
         initramfs_sha256: $initramfs_sha256,
         payloads: [$manifest | split("\n")[2:4][] | split(" ") |
           {target_os: .[0], profile_id: .[1], compressed_bytes: (.[2] | tonumber),
            archive_bytes: (.[3] | tonumber), sha256: .[4]}]}
    ' > "$output/unified-boot-manifest.json"
trap - EXIT
