#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Run the existing devel export and boot proof against the signed 7.4 sources.
set -euo pipefail
export LC_ALL=C
tree=$(realpath -e "$1")
assets=$(dirname "$(realpath -e "$0")")
test "$tree" = "$PWD"
test "$3" = 7.4.0-9-unstable
test "$assets" = "$tree/native-generated/uke-740"
test -s "$UKE_LINUX740"
sha256sum --strict --quiet -c "$assets/base.sha256"
echo "Verified cumulative Uke 7.3.9-71 preimages"
work=$(mktemp -d "$tree/.uke740.XXXXXXXX")
mkdir "$work/old" "$work/after"
tar -xJf "$UKE_LINUX740" -C "$work"
next=$work/linux-7.4
cp -a "$assets/files/." "$next/"
(cd "$next";sha256sum --strict --quiet -c "$assets/port.sha256")
restore() {
    local status=$? item failed=0
    trap - EXIT
    if [[ -f $work/provision.orig ]]; then mv -T "$work/provision.orig" "$profile740" || failed=1;fi
    if [[ -f $work/reference.orig ]]; then mv -T "$work/reference.orig" "$reference" || failed=1;fi
    shopt -s dotglob nullglob
    for item in "$work"/old/*;do
        name=${item##*/}
        if [[ -e $tree/$name || -L $tree/$name ]];then
            mv -T "$tree/$name" "$work/after/$name" || failed=1
        fi
        mv -T "$item" "$tree/$name" || failed=1
    done
    for name in "${newfiles[@]}";do
        if [[ -e $tree/$name || -L $tree/$name ]];then
            mv -T "$tree/$name" "$work/after/$name" || failed=1
        fi
    done
    sha256sum --strict --quiet -c "$assets/base.sha256" || failed=1
    if ((failed)); then echo "Cannot restore kernel parent" >&2;exit 44;fi
    find "$work" -depth -delete
    exit "$status"
}
newfiles=()
trap restore EXIT
trap 'exit 130' INT HUP TERM
reference=native-profile/tests/storage-full-config-delta733.mjs
printf '%s  %s\n' 2e012d71c266d26d8fdaea8d0f1668c9e37e08892c5df765dc9142405580536f "$reference" | sha256sum --strict -c -
printf '%s  %s\n' 1ec669521001a7386947c0e14fb58f1255b37d3653267228e2ceb7fd6ab7caf7 "$assets/reference.mjs" | sha256sum --strict -c -
cp -p "$reference" "$work/reference.orig"
install -m644 "$assets/reference.mjs" "$reference"
shopt -s dotglob nullglob
for item in "$next"/*;do
    name=${item##*/}
    case "$name" in native-*|boot-recipe|senemos-*) exit 1;;esac
    if [[ -e $tree/$name || -L $tree/$name ]];then
        mv -T "$tree/$name" "$work/old/$name"
    else
        newfiles+=("$name")
    fi
    mv -T "$item" "$tree/$name"
done
shopt -u dotglob nullglob
test "$(make -s kernelversion)" = 7.4.0
# The 7.3 manager output directories contain a parser without def_string.
# Input configs and the checks on all six roles stay intact.
for out in "$2" "$tree"/native-generated/migration-manager-{before-,}{native,cdsp,waydroid}; do
    kconfig=$out/scripts/kconfig
    if [[ -d $kconfig ]]; then
        [[ ! -L $kconfig && ! -L $out/scripts && ! -L $out ]]
        mv -T "$kconfig" "$work/kconfig-${out##*/}"
        echo "Regenerating host Kconfig tools in ${out##*/}"
    fi
done
touch scripts/kconfig/{lexer.l,parser.y}
# The shared recipe still uses the former host path during repeated
# provisioning links. Preserve only the hard link to this build's tool.
stale=scripts/remove-stale-files
echo "b304f9126aa71917420f354675a8700277434ffc7b3aff5f2e2af280ae5f68ed  $stale" | sha256sum --strict -c -
cp -p "$stale" "$work/stale.orig"
sed -i 's|^rm -f usr/gen_init_cpio$|if [ ! usr/gen_init_cpio -ef scripts/gen_init_cpio ]; then rm -f usr/gen_init_cpio; fi|' "$stale"
sh -n "$stale"
# Link all host consumers to the actual 7.4 generator after the first build.
# Use the existing provisioning entry point, before the first caller.
out740=$(realpath -e "$2")
test "$out740" != "$tree"
profile740=$tree/boot-recipe/src/boot/provision/build-profiles.sh
echo "9086ff181fa75b40db6504a8dba9b79c62dd8c3e3204e3d3a0f1a3450c054b54  $profile740" | sha256sum --strict -c -
cp -p "$profile740" "$work/provision.orig"
cat >"$work/entry" <<'ENTRY'
trap 'printf "Provisioning failure at line %s, exit %s\n" "$LINENO" "$?" >&2' ERR
echo "Checking Linux 7.4 production helper"
out740=$(realpath -e -- "$2")
[[ -x $out740/scripts/gen_init_cpio && ! -L $out740/scripts/gen_init_cpio && ! -L $out740/usr ]]
[[ ! -e $out740/usr/gen_init_cpio && ! -L $out740/usr/gen_init_cpio ]]
ln "$out740/scripts/gen_init_cpio" "$out740/usr/gen_init_cpio"
test "$out740/usr/gen_init_cpio" -ef "$out740/scripts/gen_init_cpio"
ENTRY
sed -i "/^umask 077$/r $work/entry" "$profile740"
grep -Fq 'Checking Linux 7.4 production helper' "$profile740"
bash -n "$profile740"
# Retain the existing controller choices. The 7.4 HID menu exposes one
# additional disabled symbol only while HID_NINTENDO is selected.
mapping=$tree/native-generated/uke-unified-boot-proof/boot/image
controllers=$mapping/prepare-android-device-mapper-controllers.sh
inactive=$mapping/inactive.config
echo "47780f81a10d943e6cbe34927060ce44ae9a1731669e20fd04f258eaf1528990  $controllers" | sha256sum --strict -c -
echo "60b92f1b1b3f504486031aa92404734eaeea08e561d6c0a9309d3924c273967f  $inactive" | sha256sum --strict -c -
sed -i 's/JOYSTICK_\.\*|/JOYSTICK_.*|NINTENDO_SWITCH2_USB|/' "$controllers"
echo '# CONFIG_NINTENDO_SWITCH2_USB is not set' >>"$inactive"
echo "690e9f52211392a800d3352dbbc3fb647239794dc56f2ff0ea2eced2385cf751  $controllers" | sha256sum --strict -c -
echo "632cfa06849a7ed521f0897d7fd58508b2b8ca30bcbaa5ddc48e2d579a2b86f3  $inactive" | sha256sum --strict -c -
sha256sum --strict --quiet -c "$assets/port.sha256"
bash "$assets/gem/build-with-layer.sh" "$tree" "$assets/gem" bash "$assets/io/build-with-layer.sh" "$tree" "$assets/io" bash "$assets/persist/build-with-layer.sh" "$tree" "$assets/persist" bash "$assets/eva/build-with-layer.sh" "$tree" "$assets/eva" bash "$assets/recovery/build-with-layer.sh" "$tree" "$assets/recovery" bash "$tree/native-generated/uke-kernel-devel/build-with-devel.sh" "$@"
mv -T "$work/stale.orig" "$stale"
echo "b304f9126aa71917420f354675a8700277434ffc7b3aff5f2e2af280ae5f68ed  $stale" | sha256sum --strict -c -
test -x "$out740/usr/gen_init_cpio"
test "$out740/usr/gen_init_cpio" -ef "$out740/scripts/gen_init_cpio"
sha256sum --strict --quiet -c "$assets/port.sha256"
