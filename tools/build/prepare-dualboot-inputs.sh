#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Rebuild the dual-boot inputs of the existing 7.3.8-38 Dev recipe on a PC.
set -Eeuo pipefail
export LC_ALL=C
umask 077
penguin=
if [[ ${1:-} == --penguin ]];then
    penguin=$(realpath -e "$2")
    input_pin=$3
    [[ -d $penguin && $input_pin =~ ^[0-9a-f]{64}$ ]]
    shift 3
fi
[[ $# == 2 ]] || { echo "Usage: ${0##*/} [--penguin INPUT_DIR INPUT_PIN] RPM_TOPDIR NEW_OUTPUT" >&2; exit 2; }
base=$(realpath -e -- "$1")
parent=$(realpath -e -- "$(dirname -- "$2")")
dest=$parent/$(basename -- "$2")
[[ ! -e $dest && ! -L $dest ]] || { echo "Output exists" >&2; exit 1; }
repo=$(cd -- "$(dirname -- "$0")/../.." && pwd)
rev=$(git -C "$repo" rev-parse --verify HEAD)
recipe=senemos-uke-boot-recipe.tar.xz
producer=uke-shared-senemos-producer.tar.xz
layer=uke-axion-memory-738
old_layer=f95f4a735112526a05b53997923acf977aa1a9a3a30af9c736ec72eb4fb93142
spec=senemos-uke-linux-kernel-mainline-dev.spec
old_pin=5605fcd8b4571ade5c9408a1639418adfea809dfc9699cb1386d3909cb2a31de
old_commit=f2cde1f158d431343243f58ab30f36e652771dca
tmp=$(mktemp -d -- "$parent/.dualboot.XXXXXXXX")
trap 'find "$tmp" -depth -delete' EXIT
cd "$tmp"
# Apply all release overlays outside the caller's Git worktree.
export GIT_CEILING_DIRECTORIES=$tmp
mkdir inputs branch shared proof result
cp -- "$base/SOURCES/"{"$recipe","$producer","$layer.tar.xz",boot-payload.json,uke-unified-boot-proof.tar.xz,uke-shared-proof-order-738.patch} inputs/
cp -- "$base/SPECS/$spec" inputs/
(cd inputs; sha256sum --strict --quiet -c - <<PINS
8c88bc8c2a02c8aeffb92ca4c55f4172519a4408643c227642fb21e00eb0ca44  $recipe
f90fe6430cbfc4dc5cb0a2ac0bd23fe4902dbdc142f6f7cee62e4bd6c25bca0a  boot-payload.json
$old_pin  $producer
$old_layer  $layer.tar.xz
7cb3ec3dc6a45e29079bad888eb35cb3eed039a8d40f39170b73d3919611d0f2  uke-unified-boot-proof.tar.xz
8a10c778cb488609e6d912330f8e2a1e5baf23b858f17948265bcbc5e60d4611  uke-shared-proof-order-738.patch
PINS
)
git -C "$repo" archive "$rev" boot/image/boot-selector boot/image/provision/android-super.hpp \
    boot/initramfs/{uke-boot-dispatch.cpp,partition-readonly.h,unified-payload.cpp,unified-payload.h} \
    tests/boot/{boot-selector.cpp,boot-selector.sh,shared-boot-trial.cpp,shared-boot-routing.sh} \
    kernel/patches/boot/{uke-axion-memory-738,uke-android17-power.patch} \
    kernel/configs/features/uke-android17.config | tar -xf - -C branch
tar -xJpf "inputs/$recipe"
tar -xJpf "inputs/$producer" -C shared
[[ $(<shared/source-commit) == "$old_commit" ]]
verify_recipe() (
    cd boot-recipe
    cmp lock.json "$1"
    jq -e '(.source_assets | length) == (.source_assets | map(.path) | unique | length)' lock.json >/dev/null
    jq -r '.source_assets[] | .sha256 + "  " + .path' lock.json | sha256sum --strict --quiet -c -
)
verify_recipe ../inputs/boot-payload.json
for src in branch/boot/image/boot-selector/* branch/tests/boot/*; do
    case "$src" in
        branch/tests/*) path=tests/${src##*/} ;;
        *) path=src/boot/boot-selector/${src##*/} ;;
    esac
    file=boot-recipe/$path
    [[ -f $file && ! -L $file ]]
    case "$path" in
        tests/*.cpp) sed 's|\.\./\.\./boot/image/boot-selector/|../src/boot/boot-selector/|g' "$src" > "$file" ;;
        tests/boot-selector.sh)
            sed -e 's|/\.\./\.\."|/.."|' -e 's|root/boot/image/|root/src/boot/|g' \
                -e 's|root/tests/boot/|root/tests/|g' "$src" > "$file" ;;
        *) cat "$src" > "$file" ;;
    esac
    printf '%s\t%s\n' "$path" "$(sha256sum < "$file" | cut -d' ' -f1)"
done | jq -Rn '[inputs | split("\t") | {key:.[0],value:.[1]}] | from_entries' > updates.json
jq -e --slurpfile u updates.json '
    if (($u[0] | keys) - [.source_assets[].path]) != [] then error("untracked asset") else
    .source_assets |= map(.sha256 = ($u[0][.path] // .sha256)) end
' inputs/boot-payload.json > boot-recipe/lock.json
cp boot-recipe/lock.json result/boot-payload.json
verify_recipe ../result/boot-payload.json
bash boot-recipe/tests/boot-selector.sh

install -Dm644 branch/boot/image/provision/android-super.hpp shared/boot/image/provision/android-super.hpp
for file in branch/boot/initramfs/*; do
    cat "$file" > "shared/boot/initramfs/${file##*/}"
done
printf '%s\n' "$rev" > shared/source-commit
pack() {
    local top=$1 archive=$2
    shift 2
    tar --sort=name --format=gnu --mtime=@0 --owner=0 --group=0 --numeric-owner \
        -C "$top" -cf - "$@" | xz -T1 -6 > "result/$archive"
}
pack . "$recipe" boot-recipe
extra=()
if [[ -n $penguin ]];then
    # Keep ROM files out of the source tree and include only the three
    # reviewed inputs, even if the caller has other files in this directory.
    mkdir rom
    for input in SHA256SUMS init fstab.qcom vbmeta_system.img;do
        [[ -f $penguin/$input && ! -L $penguin/$input && $(stat -c%s "$penguin/$input") -le 33554432 ]]
        install -m644 "$penguin/$input" rom/
    done
    (cd rom
     [[ $(sha256sum <SHA256SUMS | cut -d' ' -f1) == "$input_pin" ]]
     sha256sum init fstab.qcom vbmeta_system.img | cmp - SHA256SUMS
     grep -Fxq 'cc64f4adc5796f1c5f681d69e2fc76f904c1859c8148264f7ae95fce1c642691  fstab.qcom' SHA256SUMS
     file init | grep -q 'ARM aarch64.*statically linked.*Android 37'
     [[ $(stat -c%s vbmeta_system.img) -le 8192 && $(head -c4 vbmeta_system.img) == AVB0 ]])
    child_pin=$(sha256sum <rom/vbmeta_system.img | cut -d' ' -f1)
    extra=(uke-shared-penguin-inputs.tar.xz)
    pack rom "${extra[0]}" .
    git -C "$repo" archive "$rev" boot/image/{axion-avb-signatures.sh,check-shared-android-link.sh} \
        boot/initramfs/android/{build-penguin-first-stage.sh,uke-android17.modules} \
        kernel/configs/features/uke-android17.config \
        tools/build/{stage-boot-modules.rs,prepare-android-first-stage.rs} |tar -xf - -C shared
    # Check the recovered archive before the packer publishes signing inputs.
    packer=shared/boot/image/package-systemd-shared.sh
    [[ $(grep -Fc '(cd "$out"; sha256sum senemos-uke-unified.boot.img' "$packer") == 1 ]]
    sed -i '/^(cd "\$out"; sha256sum senemos-uke-unified.boot.img/i \
bash "$repo/boot/image/check-shared-android-link.sh" --penguin "$UKE_SHARED_ANDROID_BUILD_INPUT" "$UKE_PENGUIN_INPUT_SHA256" "$work/cpio/initramfs.cpio.gz" "$out/unified-boot-manifest.json" "$out/.config" "$build/uke-boot-selector"' "$packer"
fi
pack shared "$producer" .
# Add the Android cpuset and wakeup interfaces to the dual-boot recipe.
# The layer also projects the exact prior config for historical checks.
tar -xJpf "inputs/$layer.tar.xz"
diff -qr "$layer" "branch/kernel/patches/boot/$layer"
fragment=branch/kernel/configs/features/uke-android17.config
printf '%s\n' CONFIG_CPUSETS_V1=y CONFIG_PM_WAKELOCKS=y CONFIG_PM_WAKELOCKS_LIMIT=100 \
    CONFIG_PM_WAKELOCKS_GC=y | cmp - "$fragment"
git -C "$layer" apply --whitespace=error-all "$tmp/branch/kernel/patches/boot/uke-android17-power.patch"
# init/Kconfig defaults PROC_PID_CPUSET to y only under CPUSETS_V1.
# Require that exact resolved value in both directions of the transform.
{ cat "$fragment"; echo CONFIG_PROC_PID_CPUSET=y; } >android-resolved
cat android-resolved >> "$layer/axion.config"
(
    cd "$layer"
    # The pinned 7.3.8 overlay added an ICE check only to systemd.
    # The common dispatcher now checks the same queue on both paths.
    # Omit that one hunk from this derived copy of the verified layer.
    grep -Fxq '@@ -777,6 +780,9 @@' shared.patch
    grep -Fq '+    axion::require_ice(partitions[1].disk,' shared.patch
    sed -i '/^@@ -777,6 +780,9 @@$/,+9d' shared.patch
    # Re-anchor the policy post-hook after checking logical mounts before staging.
    sed -i '/^@@ -798,6 +804,18 @@$/,+3c\
@@ -798,6 +804,18 @@\
     if (!prepare) return;\
     protect_android_partition(partitions[0], "/dev");\
     stage_android_root(std::move(entries), root, \&partitions[4]);' shared.patch
    sed -i -e 's/systemd_android_entries(archive)/std::move(entries)/g' \
        -e '/^@@ -803,7 +816,8 @@$/,+3c\
@@ -803,7 +816,8 @@\
     // Take ownership only after selection, with recovery on failure.\
     if (!prepare) return;\
     protect_android_partition(partitions[0], "/dev");' services.patch
    for file in axion.config axion-config.sh shared.patch services.patch;do
        sed -i "s/^.*  $file\$/$(sha256sum "$file")/" SHA256SUMS
    done
    if [[ -n $penguin ]];then
        # Apply the compatibility overlays first. Only replace the builder
        # used by the shared initramfs, leaving the legacy proof independent.
        echo 'install -m755 "$boot/android/build-penguin-first-stage.sh" "$boot/android/build-systemd-first-stage.sh"' >>stage.sh
        sed -i "s/^.*  stage.sh\$/$(sha256sum stage.sh)/" SHA256SUMS
    fi
    sha256sum --strict --quiet -c SHA256SUMS
)
pack . "$layer.tar.xz" "$layer"
tar -xJpf inputs/uke-unified-boot-proof.tar.xz -C proof
mkdir check
tar -xJpf "result/$producer" -C check
diff -qr shared check
mkdir overlay
tar -xJpf "result/$layer.tar.xz" -C overlay
diff -qr "$layer" "overlay/$layer"
bash "overlay/$layer/stage.sh" proof check
if [[ -n $penguin ]];then
    cmp check/boot/initramfs/android/{build-penguin-first-stage.sh,build-systemd-first-stage.sh}
    bash -n check/boot/initramfs/android/build-systemd-first-stage.sh
    grep -Fq 'check-shared-android-link.sh" --penguin' check/boot/image/package-systemd-shared.sh
    bash -n check/boot/image/package-systemd-shared.sh
fi
dispatcher=check/boot/initramfs/uke-boot-dispatch.cpp
grep -Fq 'check_android_crypto(partitions[1]);' "$dispatcher"
[[ $(grep -Fc 'check_android_layout(partitions);' "$dispatcher") == 4 ]]
if grep -Fq 'axion::require_ice(' "$dispatcher";then exit 1;fi
tail -n 5 proof/boot/image/axion.config | cmp - android-resolved
# The three child settings disappear entirely when projecting the original
# disabled interface. Ensure they do not leave synthetic "not set" lines.
cat proof/boot/image/axion.config > resolved
printf '%s\n' CONFIG_QUOTA_TREE=y CONFIG_DM_VERITY_FEC=y CONFIG_DM_SNAPSHOT=m \
    CONFIG_DM_DEFAULT_KEY=m >>resolved
bash proof/boot/image/prepare-android-device-mapper.sh --project resolved > prior
grep 'CONFIG_PM_WAKELOCKS' prior | cmp - <(echo '# CONFIG_PM_WAKELOCKS is not set')
grep -E 'CONFIG_(CPUSETS_V1|PROC_PID_CPUSET)' prior | cmp - <(echo '# CONFIG_CPUSETS_V1 is not set')
sed 's/^CONFIG_PROC_PID_CPUSET=y$/# CONFIG_PROC_PID_CPUSET is not set/' resolved >bad-cpuset
if bash proof/boot/image/prepare-android-device-mapper.sh --project bad-cpuset >/dev/null;then exit 1;fi
# The cumulative 7.3.9 recipe stages the controller wrapper immediately
# after Axion. It authenticates its parent before installing itself.
controllers=uke-fastrpc-controllers-738.tar.xz
old_controllers=
if grep -Fq "$controllers" "inputs/$spec";then
    old_controllers=b4910aaf7d82f077babe311a0a1ea60b537f588af28f2acf4ef4fc7a01e4fe7b
    # Original 7.3.8-38 Dev has its own Source653. Keep its controller
    # payload paired with the original spec when replaying this baseline.
    if [[ $(sha256sum <"inputs/$spec" |cut -d' ' -f1) == 21058592a09428d029e0d1eb5deb05176b34324d4a442769b568e023a2b639f6 ]];then
        old_controllers=2db2c640671357e5cfd0997d7d81749dbf0724d1ed5757259b3e0ad8f9185f9f
    fi
    old_mapper=7fe7f456c0c8f917a746bc7cfe59c60cd02282e5638135a7cc15e8853f2eb126
    [[ $(grep -Fc "$old_controllers" "inputs/$spec") == 2 ]]
    cp "$base/SOURCES/$controllers" inputs/
    echo "$old_controllers  inputs/$controllers" | sha256sum --strict --quiet -c -
    tar -xJpf "inputs/$controllers"
    (cd uke-fastrpc-ready-738; sha256sum --strict --quiet -c SHA256SUMS)
    (
        cd oss-738
        sha256sum --strict --quiet -c SHA256SUMS
        [[ $(grep -Fc "$old_mapper" stage.sh) == 1 ]]
        mapper=$(sha256sum <"../$layer/axion-config.sh" | cut -d' ' -f1)
        sed -i "s/$old_mapper/$mapper/" stage.sh
        sed -i "s/^.*  stage.sh$/$(sha256sum stage.sh)/" SHA256SUMS
        sha256sum --strict --quiet -c SHA256SUMS
    )
    pack . "$controllers" uke-fastrpc-ready-738 oss-738
    extra+=("$controllers")
    tar -xJpf "result/$controllers" -C overlay
    diff -qr uke-fastrpc-ready-738 overlay/uke-fastrpc-ready-738
    bash overlay/oss-738/stage.sh "$tmp/proof"
    cmp "$layer/axion-config.sh" proof/boot/image/prepare-android-device-mapper-axion.sh
    cat resolved overlay/oss-738/{controllers,inactive}.config > cumulative
    bash proof/boot/image/prepare-android-device-mapper.sh --project cumulative > historical
    cat overlay/oss-738/{controllers,inactive}.config > "delta"
    bash overlay/oss-738/controllers.sh --project-controllers delta > projected
    cat prior projected | cmp - historical
fi
git -C proof apply --check --whitespace=error-all "$tmp/inputs/uke-shared-proof-order-738.patch"
grep -q 'Android storage contains a LUKS header' check/boot/initramfs/uke-boot-dispatch.cpp

# Emit the source identity changes separately. Leave the caller's spec untouched.
pin=$(sha256sum < "result/$producer" | cut -d' ' -f1)
layer_pin=$(sha256sum < "result/$layer.tar.xz" | cut -d' ' -f1)
for value in "$old_pin" "$old_commit" "$old_layer"; do
    [[ $(grep -Fc "$value" "inputs/$spec") == 1 ]]
done
sed -e "s/$old_pin/$pin/" -e "s/$old_commit/$rev/" -e "s/$old_layer/$layer_pin/" "inputs/$spec" > updated.spec
if [[ -n $old_controllers ]];then
    # Keep the source check and publication metadata in agreement.
    controllers_pin=$(sha256sum <"result/$controllers" | cut -d' ' -f1)
    sed -i "s/$old_controllers/$controllers_pin/g" updated.spec
fi
if [[ -n $penguin ]];then
    bash "$repo/tools/build/penguin-kernel-date.sh" updated.spec
    old_inputs=4d4692caac564052e3c26d5572288cb406502f1e678ead5461e0e2b7271ca2fc
    old_child=c6087a6faf9485577cca422b86317117bb7c51783149c0dbe936e5fab20287a0
    for value in "$old_inputs" "UKE_SHARED_ANDROID_VBMETA_SHA256=$old_child" 'Source644: uke-shared-axion-inputs.tar.xz';do
        [[ $(grep -Fc "$value" updated.spec) == 1 ]]
    done
    inputs_sha=$(sha256sum <"result/${extra[0]}" |cut -d' ' -f1)
    sed -i -e 's/shared_axion_inputs/shared_penguin_inputs/g;s/uke-shared-axion-inputs/uke-shared-penguin-inputs/g' \
        -e "s/$old_inputs/$inputs_sha/" \
        -e "s/UKE_SHARED_ANDROID_VBMETA_SHA256=$old_child/UKE_PENGUIN_INPUT_SHA256=$input_pin UKE_SHARED_ANDROID_VBMETA_SHA256=$child_pin/" updated.spec
fi
diff -u --label "a/SPECS/$spec" --label "b/SPECS/$spec" "inputs/$spec" updated.spec \
    > result/dualboot-inputs.patch || [[ $? == 1 ]]
git -C inputs apply -p2 --check "$tmp/result/dualboot-inputs.patch"
(cd result; sha256sum "$recipe" boot-payload.json "$producer" "$layer.tar.xz" "${extra[@]}" dualboot-inputs.patch > SHA256SUMS)
mv -nT -- result "$dest"
[[ ! -d result ]]
