#!/usr/bin/bash
# SPDX-License-Identifier: MIT
# Build the separately enrolled USB recovery image in its native RPM worker.
set -Eeuo pipefail
export LC_ALL=C
umask 077

[[ $# == 8 && $(uname -m) == aarch64 ]] || {
    echo "Usage on the AArch64 RPM worker: ${0##*/} PINS PRODUCER_TAR ENTRY_TAR RUNTIME_TAR COPR_KEY DIST JOBS OUTPUT" >&2
    exit 2
}
if [[ -r /proc/device-tree/compatible ]] && grep -Fqa xiaomi,uke /proc/device-tree/compatible; then
    echo "The recovery image must be built in the RPM worker." >&2
    exit 2
fi
pins=$(realpath -e -- "$1")
producer_archive=$(realpath -e -- "$2")
entry_archive=$(realpath -e -- "$3")
runtime_archive=$(realpath -e -- "$4")
copr_key=$(realpath -e -- "$5")
dist=$6
jobs=$7
output=$(realpath -m -- "$8")
[[ $dist =~ ^[.]fc[0-9]+$ && $jobs =~ ^[1-9][0-9]*$ && ! -e $8 && ! -L $8 ]]

verify() {
    local digest
    digest=$(jq -er --arg field "$1" '.[$field] | select(test("^[a-f0-9]{64}$"))' "$pins")
    printf '%s  %s\n' "$digest" "$2" | sha256sum -c --strict --quiet
}
verify producer_sha256 "$producer_archive"
verify entry_archive_sha256 "$entry_archive"
verify runtime_archive_sha256 "$runtime_archive"
verify copr_key_sha256 "$copr_key"

build_id=$(jq -er 'select(.schema_version==1) | .kernel_build | select(type=="number" and . >= 1 and . == floor)' "$pins")
[[ $build_id =~ ^[1-9][0-9]*$ ]]
kernel_evr=$(jq -er '.kernel_evr | select(test("^[1-9][0-9]*[.][0-9]+[.][0-9]+-[1-9][0-9]*[.]fc[0-9]+$"))' "$pins")
[[ $kernel_evr == *"$dist" ]]
kernel_source=$(jq -er '.kernel_source_commit | select(test("^[a-f0-9]{40}$"))' "$pins")
epoch=$(jq -er '.source_date_epoch | select(type=="number" and . >= 1 and . == floor)' "$pins")
runtime_hash=$(jq -er '.runtime_sha256 | select(test("^[a-f0-9]{64}$"))' "$pins")
family=senemos-uke-linux-kernel-mainline-unstable
repository=https://download.copr.fedorainfracloud.org/results/mcc45tr/uke-linux-unstable/fedora-rawhide-aarch64
location=$repository/$build_id-$family

available=$(df -PB1 -- "$(dirname -- "$output")" | awk 'NR==2{print $4}')
((available >= 16 * 1024 * 1024 * 1024))
work=$(mktemp -d -- "${output}.work.XXXXXXXX")
trap 'find "$work" -depth -delete' EXIT
mkdir -- "$work/producer" "$work/entry-source" "$work/entry" "$work/runtime" "$work/trust" "$work/kbuild" "$work/rpm-tmp"
tar -xJf "$producer_archive" -C "$work/producer"
tar -xJf "$entry_archive" -C "$work/entry-source"
tar -xJf "$runtime_archive" -C "$work/runtime"
verify runtime_sha256 "$work/runtime/runtime.sha256"
public=$work/entry-source/enrollment
verify enrollment_sha256 "$public/SHA256SUMS"
(cd -- "$public"; sha256sum -c --strict --quiet SHA256SUMS)
openssl dgst -sha256 -verify "$public/key.pub" \
    -sigopt rsa_padding_mode:pss -sigopt rsa_pss_saltlen:32 -sigopt rsa_mgf1_md:sha256 \
    -signature "$public/manifest.sig" "$public/manifest.bytes"
enrollment=$work/entry/usr/lib/uke-fedora-rescue
entry_init=usr/libexec/uke-fedora-usb-rescue-init
mkdir -p -- "$enrollment" "$work/entry/usr/libexec"
for asset in key.pub manifest.bytes manifest.sig policy; do
    install -m0444 "$public/$asset" "$enrollment/$asset"
done
bash "$work/entry-source/src/image/compile-fedora-rescue-entry.sh" fedora-usb "$work/entry/$entry_init"
ln -s -- "$entry_init" "$work/entry/init"
(cd -- "$work/entry"; sha256sum -- "$entry_init" usr/lib/uke-fedora-rescue/{policy,key.pub,manifest.bytes,manifest.sig}) \
    > "$work/entry/SHA256SUMS"
entry_hash=$(sha256sum < "$work/entry/SHA256SUMS")
rpmkeys --dbpath "$work/trust" --import "$copr_key"
core=$family-core-$kernel_evr.aarch64.rpm
source=$family-$kernel_evr.src.rpm
for package in "$core" "$source"; do
    curl -qfSsL --proto '=https' --proto-redir '=https' --connect-timeout 15 --max-time 240 --retry 2 \
        --max-filesize 500000000 "$location/$package" -o "$work/$package"
done
verify core_sha256 "$work/$core"
verify source_sha256 "$work/$source"
kit=$work/producer
inputs=$work/inputs
bash "$kit/boot/image/verify-fedora-rescue-kernel-rpms.sh" "$work/$core" "$work/$source" \
    "$work/trust" 2204a661ea630a5303500085538797e72a3e4eca \
    "$(jq -er .core_sha256 "$pins")" "$(jq -er .source_sha256 "$pins")" "$kernel_source" "$inputs" \
    --with-removable-module-inputs --with-source-build-inputs
verify kernel_inputs_sha256 "$inputs/kernel-inputs.json"
top=$inputs/source-build
spec=$top/SPECS/$family.spec
# The normal recipe seals the historical Kconfig with the COPR topdir in
# INITRAMFS_SOURCE. Keep that path while isolating this build's source inputs.
normal_top=/builddir/build
[[ -d $normal_top && -w $normal_top ]]
macros=(--target aarch64
    --define "_topdir $normal_top" --define "_sourcedir $top/SOURCES"
    --define "_specdir $top/SPECS" --define "_builddir $top/BUILD"
    --define "_tmppath $work/rpm-tmp" --define "dist $dist")
rpmbuild -bp --nodeps "${macros[@]}" "$spec"
rpmspec -P "${macros[@]}" "$spec" > "$work/normal-expanded.spec"
bash "$kit/packaging/rpm/kernel/render-standalone-rescue-build.sh" "$work/normal-expanded.spec" "$work/produce"
mapfile -d '' -t builders < <(find "$top/BUILD" -maxdepth 6 -type f -path '*/boot-recipe/src/boot/build-payload.sh' -print0)
[[ ${#builders[@]} == 1 ]]
tree=${builders[0]%/boot-recipe/src/boot/build-payload.sh}
cat > "$work/producer-command" <<'PRODUCER'
#!/usr/bin/bash
set -Eeuo pipefail
tree=$1
shift
kit=$1
shift
digest=$(bash "$kit/boot/image/hash-applied-linux-tree.sh" "$tree")
bash "$kit/boot/image/build-fedora-rescue-payload.sh" "$tree" "${@:1:10}" "$digest" "${11}" --fedora-usb-rescue
# Unwind the normal source overlays after the standalone image has been
# built. Their normal package output checks apply to the normal producer.
exit "${UKE_RESCUE_COMPLETE_STATUS:?}"
PRODUCER
chmod 0700 "$work/producer-command"
rescue_complete=86
status=0
(
    # Match the RPM build shell's modes for the stable-source three-way replay.
    umask 022
    cd -- "$tree" || exit
    UKE_RESCUE_COMPLETE_STATUS=$rescue_complete exec "$work/produce" \
        "$kit" "$work/producer-command" "$kit" "$work/kbuild" "$inputs" \
        "$(jq -er .kernel_inputs_sha256 "$pins")" "$work/entry" "${entry_hash%% *}" "$work/runtime/root" \
        "$work/runtime/runtime.sha256" "$runtime_hash" "$epoch" "$jobs" "$work/result"
) || status=$?
if [[ $status != "$rescue_complete" ]]; then
    printf 'Unexpected source replay exit %s before successful rescue completion.\n' "$status" >&2
    exit 1
fi
(cd -- "$work/result"; sha256sum -c --strict SHA256SUMS)
mv -T --no-clobber -- "$work/result" "$output"
[[ ! -e $work/result ]]
