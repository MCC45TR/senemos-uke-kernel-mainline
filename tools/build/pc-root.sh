#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Recreate the private build root from an offline, pinned Fedora package set.
set -Eeuo pipefail
export LC_ALL=C
umask 077
if [[ $EUID != 0 ]];then
    [[ $# == 1 && $(uname -m) == x86_64 ]]
    self=$(realpath -e "$0")
    dir=$(realpath -e -- "$1")
    cd "$dir"
    [[ $(sha256sum <inputs.sha256 |cut -d' ' -f1) == "$SENEMOS_ROOT_DIGEST" ]]
    [[ $(sha256sum <"$SENEMOS_QEMU" |cut -d' ' -f1) == "$SENEMOS_QEMU_SHA256" ]]
    sha256sum --quiet --strict -c inputs.sha256
    if [[ -d $SENEMOS_ARM64_ROOT && ! -L $SENEMOS_ARM64_ROOT && -O $SENEMOS_ARM64_ROOT ]]; then
        cd "$SENEMOS_ARM64_ROOT"
        [[ ! -L .senemos-ready && -s .senemos-ready && $(<.senemos-ready) == "$(sha256sum <usr/lib/sysimage/rpm/rpmdb.sqlite |cut -d" " -f1)" ]] || { echo "Unexpected worker, refusing replacement" >&2;exit 1; }
        echo "Offline package set and prepared worker database verified"
        exit 0
    fi
    [[ ! -e $SENEMOS_ARM64_ROOT && ! -L $SENEMOS_ARM64_ROOT ]]
    df -Pk . |awk 'NR==2{exit ($4<28*1024*1024)}'
    df -Pi . |awk 'NR==2&&$2&&$4<230000{exit 1}'
    exec unshare --mount --net --map-auto --map-root-user --pid --fork --kill-child \
        --mount-proc bash "$self" "$dir"
fi
[[ $# == 1 && $$ == 1 && $PWD == "$1" ]]
awk '$1==0 && $2!=0 && $3==1 {ok=1}END{exit !ok}' /proc/self/uid_map
here=$(dirname "$(realpath -e "$0")")
parent=$(dirname "$SENEMOS_ARM64_ROOT")
dest=$(mktemp -d "$parent/.root.XXXXXXXX")
tmp=$(mktemp -d "$parent/.prep.XXXXXXXX")
cleanup() {
    local rc=$?
    trap - EXIT
    if [[ -n ${dest:-} && -d $dest ]]; then
        umount -R "$dest/proc" 2>/dev/null || :
        for p in null zero urandom random; do umount "$dest/dev/$p" 2>/dev/null || :;done
        rm -rf --one-file-system -- "$dest"
    fi
    umount "$tmp/fmt" 2>/dev/null || :
    rm -rf --one-file-system -- "$tmp"
    exit "$rc"
}
trap cleanup EXIT
umask 022
mkdir -p "$tmp/fmt" "$dest"/{dev,proc,run,sys,tmp,var/tmp,etc,usr/lib/sysimage/rpm,builddir,opt/pc}
chmod 1777 "$dest"/{tmp,var/tmp}
bash "$here/pc-binfmt.sh" "$tmp/fmt" "$SENEMOS_QEMU"
mount -t proc proc "$dest/proc"
for p in null zero urandom random;do touch "$dest/dev/$p";mount --bind "/dev/$p" "$dest/dev/$p";done
db=$dest/usr/lib/sysimage/rpm
rpmkeys --dbpath "$db" --import fedora.gpg
rpmkeys --dbpath "$db" -l |cut -d' ' -f1 |grep -Fx d924b10d3e810dabdd8b56b596e7e91491211fce
mapfile -t pkgs < <(awk '$2~/^kernel-rpms\/[A-Za-z0-9_+.~^-]+\.rpm$/ {print $2}' inputs.sha256)
[[ ${#pkgs[@]} -gt 500 ]]
rpmkeys --dbpath "$db" -K "${pkgs[@]}" >/dev/null
rpmkeys --dbpath "$db" --import project.gpg
ply=uke-plymonth-1.1.0-3.fc46.aarch64.rpm
rpmkeys --dbpath "$db" -Kv "$ply" |grep -F 'key fingerprint: 2204a661ea630a5303500085538797e72a3e4eca: OK'
dnf5 --installroot="$dest" --releasever=46 --forcearch=aarch64 --cacheonly --no-plugins -y \
    --setopt=install_weak_deps=0 --setopt=localpkg_gpgcheck=1 --setopt=tsflags=nodocs \
    install "${pkgs[@]}" "$ply"
# shellcheck disable=SC2016
chroot "$dest" /usr/bin/bash -ec '[[ $(uname -m) == aarch64 ]]; rpm -q clang rust rust-src bindgen-cli dt-schema uke-plymonth; rpmbuild --version'
umount "$dest/proc"
for p in null zero urandom random;do umount "$dest/dev/$p";done
chmod u+w "$dest"
sha256sum <"$db/rpmdb.sqlite" | cut -d' ' -f1 >"$dest/.senemos-ready"
chmod 555 "$dest"
mv -T "$dest" "$SENEMOS_ARM64_ROOT"
dest=
