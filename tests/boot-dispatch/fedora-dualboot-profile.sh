#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# PC only. Use the reviewed, signed capture member and pinned ARM64 tools.
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# == 6 && $EUID != 0 && $(uname -sm) == 'Linux x86_64' ]]
base=$(realpath -e "$(dirname "$0")/../..")
stage=$base/boot/image/provision/stage-fedora-backup.sh
tmp=$(mktemp -d /dev/shm/test-fedora.XXXXXXXX)
trap 'find "$tmp" -depth -delete' EXIT
(( $(df -B1 --output=avail "$tmp" |tail -1)>512*1024*1024 ))
pair=$("$base/tools/boot/pair-fedora-dualboot.sh" "$tmp")
d=$pair/device
file=$d/backup-private.cpio.gz
bad=$(printf %064d 0)
reject(){
    if "$stage" "$@" >/dev/null 2>&1; then exit 1; fi
    [[ ! -e $file ]]
}
reject "$@" "$pair/host"
reject "$1" "$bad" "${@:3}" "$d"
reject "$1" "$2" "$3" "$bad" "$5" "$6" "$d"
reject "${@:1:5}" "$bad" "$d"
flags=$("$stage" "$@" "$d")
[[ $flags == 'senemos.boot=fedora-backup-v1 rd.systemd.unit=uke-fedora-backup.target' &&
   $(stat -c '%a:%h' "$file") == 600:1 ]]
sha256sum "$file" >"$tmp/original"
if "$stage" "$@" "$d" >/dev/null 2>&1; then exit 1; fi
sha256sum -c --quiet "$tmp/original"
gzip -dc "$file" |cpio --quiet -it |sort >"$tmp/paths"
diff -u - "$tmp/paths" <<'PATHS'
etc/uke-backup-pair
etc/uke-backup-pair/local.key
etc/uke-backup-pair/local.pem
etc/uke-backup-pair/peer.pem
usr/bin/e2image
usr/lib/systemd/system/uke-fedora-backup.service
usr/lib/systemd/system/uke-fedora-backup.target
usr/lib/systemd/system/uke-fedora-gadget.service
usr/libexec/uke-fedora-source
PATHS
mkdir "$tmp/root"
gzip -dc "$1" | (cd "$tmp/root" && cpio -idm --quiet --no-absolute-filenames -f dev/console)
gzip -dc "$file" | (cd "$tmp/root" && cpio -idm --quiet --no-absolute-filenames)
cmp "$3" "$tmp/root/usr/libexec/uke-fedora-source"
cmp "$5" "$tmp/root/usr/bin/e2image"
for part in local.pem local.key peer.pem; do
    cmp "$d/$part" "$tmp/root/etc/uke-backup-pair/$part"
done
if cmp -s "$pair/host/local.key" "$tmp/root/etc/uke-backup-pair/local.key"; then exit 1; fi
systemd-analyze --root="$tmp/root" verify uke-fedora-backup.target uke-fedora-backup.service uke-fedora-gadget.service
echo 'PASS private backup member, pinned inputs and offline unit verification'
