#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Install pinned Fedora recovery inputs into the private initramfs staging tree.
set -Eeuo pipefail
export LC_ALL=C

[[ $# == 5 ]] || {
    echo "Usage: ${0##*/} STAGED_FEDORA_ROOT INPUT_DIR INVENTORY_SHA256 RELEASE KERNEL_SOURCE_COMMIT" >&2
    exit 2
}
root=$(realpath -e -- "$1")
inputs=$(realpath -e -- "$2")
digest=$3
release=$4
kernel_source=$5
[[ $root != / && -d $root && -d $inputs && $inputs != "$root" && $inputs != "$root/"* &&
   $digest =~ ^[0-9a-f]{64}$ && $release =~ ^[1-9][0-9]*\.[0-9]+\.[0-9]+-[1-9][0-9]*-unstable$ &&
   $kernel_source =~ ^[0-9a-f]{40}$ ]]

files=(axion-rescue-init switch_root policy key.pub manifest.bytes manifest.sig)
limits=(16777216 1048576 512 8192 65536 512)
for i in "${!files[@]}"; do
    file=$inputs/${files[i]}
    [[ -f $file && ! -L $file ]]
    size=$(stat -c '%s' -- "$file")
    ((size > 0 && size <= limits[i]))
done
inventory=$inputs/SHA256SUMS
[[ -f $inventory && ! -L $inventory && $(stat -c '%s' -- "$inventory") -le 1024 ]]
printf '%s  %s\n' "$digest" "$inventory" | sha256sum -c --strict --quiet
(
    cd -- "$inputs"
    sha256sum -- "${files[@]}"
) | cmp - "$inventory"

mapfile -t policy < "$inputs/policy"
[[ ${#policy[@]} == 5 && ${policy[0]} == schema_version=1 &&
   ${policy[1]} =~ ^cohort_id=[0-9a-f]{32}$ && ${policy[2]} == "kernel_release=$release" &&
   ${policy[3]} == "kernel_source_commit=$kernel_source" &&
   ${policy[4]} =~ ^signer_spki_sha256=[0-9a-f]{64}$ ]]
printf '%s\n' "${policy[@]}" | cmp - "$inputs/policy"
pubkey_digest=$(openssl pkey -pubin -in "$inputs/key.pub" -outform DER | sha256sum)
[[ "signer_spki_sha256=${pubkey_digest%% *}" == "${policy[4]}" &&
   $(stat -c '%s' -- "$inputs/manifest.sig") == 512 ]]
openssl dgst -sha256 -verify "$inputs/key.pub" -sigopt rsa_padding_mode:pss -sigopt rsa_pss_saltlen:32 \
    -sigopt rsa_mgf1_md:sha256 -signature "$inputs/manifest.sig" "$inputs/manifest.bytes" >/dev/null
IFS= read -r domain < "$inputs/manifest.bytes"
[[ $domain == UKE-AXION-RESCUE-v1 ]]
tail -n +2 -- "$inputs/manifest.bytes" | jq -e --arg cohort "${policy[1]#cohort_id=}" \
    --arg release "$release" --arg source "$kernel_source" '
    .schema_version == 1 and .platform == "xiaomi,uke" and .cohort_id == $cohort and
    .kernel_release == $release and .kernel_source_commit == $source
' >/dev/null

for dir in usr/bin usr/lib usr/libexec; do
    [[ -d $root/$dir && $(realpath -e -- "$root/$dir") == "$root/$dir" ]]
done
loader=$(realpath -e -- "$root/lib/ld-linux-aarch64.so.1")
[[ -f $loader && $loader == "$root/usr/lib/"* ]]
[[ -f $root/usr/bin/lpdump && ! -L $root/usr/bin/lpdump && -x $root/usr/bin/lpdump ]]
for file in "$inputs/axion-rescue-init" "$inputs/switch_root" "$root/usr/bin/lpdump" "$loader"; do
    readelf -hW "$file" | awk '
        $1 == "Class:" && $2 == "ELF64" { class_ok = 1 }
        $1 == "Data:" && /little endian$/ { data_ok = 1 }
        $1 == "Machine:" && $2 == "AArch64" { machine_ok = 1 }
        END { exit !(class_ok && data_ok && machine_ok) }
    '
done
for file in axion-rescue-init switch_root; do
    readelf -lW "$inputs/$file" | awk '
        /\[Requesting program interpreter: \/lib\/ld-linux-aarch64.so.1\]$/ { matched++ }
        END { exit !(matched == 1) }
    '
done
declare -A checked=()
runtime=("$inputs/axion-rescue-init" "$inputs/switch_root" "$root/usr/bin/lpdump" "$loader")
for ((i = 0; i < ${#runtime[@]}; i++)); do
    needed=$(readelf -dW -- "${runtime[i]}" | sed -n 's/^.*(NEEDED).*\[\([^]]*\)\]$/\1/p')
    while IFS= read -r soname; do
        [[ -n $soname ]] || continue
        [[ $soname =~ ^[a-zA-Z0-9_.+-]+$ ]]
        [[ ! -v checked[$soname] ]] || continue
        dependency=$(realpath -e -- "$root/usr/lib64/$soname" 2>/dev/null ||
                     realpath -e -- "$root/usr/lib/$soname" 2>/dev/null) || {
            printf 'Missing recovery library %s\n' "$soname" >&2
            exit 1
        }
        [[ -f $dependency && ( $dependency == "$root/usr/lib64/"* || $dependency == "$root/usr/lib/"* ) ]]
        checked[$soname]=1
        runtime+=("$dependency")
    done <<< "$needed"
done

enrollment=$root/usr/lib/uke-axion-rescue
for path in "$enrollment" "$root/usr/libexec/uke-axion-rescue-init" "$root/usr/bin/switch_root"; do
    [[ ! -e $path && ! -L $path ]]
done
mkdir -m0755 -- "$enrollment"
install -m0755 -- "$inputs/axion-rescue-init" "$root/usr/libexec/uke-axion-rescue-init"
install -m0755 -- "$inputs/switch_root" "$root/usr/bin/switch_root"
for file in policy key.pub manifest.bytes manifest.sig; do
    install -m0444 -- "$inputs/$file" "$enrollment/$file"
done

staged=("$root/usr/libexec/uke-axion-rescue-init" "$root/usr/bin/switch_root"
        "$enrollment/"{policy,key.pub,manifest.bytes,manifest.sig})
staged_digest=$(
    for i in "${!files[@]}"; do
        hash=$(sha256sum < "${staged[i]}")
        printf '%s  %s\n' "${hash%% *}" "${files[i]}"
    done | sha256sum
)
[[ ${staged_digest%% *} == "$digest" ]]
