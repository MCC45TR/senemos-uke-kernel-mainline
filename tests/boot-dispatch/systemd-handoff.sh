#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Host fixture for the private tmpfs prepared before systemd execs Android init.
set -Eeuo pipefail
[[ $# == 4 ]]
generator=$(realpath -e -- "$1")
dispatcher=$(realpath -e -- "$2")
init=$(realpath -e -- "$3")
work=$(realpath -m -- "$4")
mkdir -m 700 -- "$work"
cd "$work"
ln -s "$init" init-fixture
printf 'Android fixture\n' > payload
cat > android.list <<'EOF'
dir /dev 0755 0 0
file /init init-fixture 0750 0 0
file /target payload 0644 0 0 /target-alias
EOF
make_manifest() {
    "$generator" -t 0 "$1" | gzip -n > "$2.gz"
    printf 'uke-android-first-stage 1\n7.3.8-31-unstable\n%s %s %s\n8192 %064d\n' \
        "$(stat -c %s "$2.gz")" "$(gzip -dc "$2.gz" | wc -c)" "$(sha256sum < "$2.gz" | cut -d ' ' -f 1)" 0 > "$2.manifest"
}
make_manifest android.list android
sed 's/init-fixture 0750/init-fixture 0777/' android.list > writable-init.list
make_manifest writable-init.list writable

[[ $("$dispatcher" --check-android-slot-fixture 'androidboot.slot_suffix=_b rw' '') == _b ]]
[[ $("$dispatcher" --check-android-slot-fixture '' $'androidboot.slot_suffix = "_b"\n') == _b ]]
if "$dispatcher" --check-android-slot-fixture 'androidboot.slot_suffix=_a' 'androidboot.slot_suffix = "_b"'; then exit 1; fi
if "$dispatcher" --check-android-slot-fixture '' $'androidboot.slot_suffix = "_b"\nandroidboot.slot_suffix = "_b"\n'; then exit 1; fi
"$dispatcher" --check-shared-handoff-fixture 'root=PARTLABEL=linux senemos.boot=shared-v1 senemos.android_handoff=valid'
for cmdline in \
    'root=PARTLABEL=linux senemos.boot=shared-v1' \
    'root=PARTLABEL=linux senemos.android_handoff=valid' \
    'senemos.boot=shared-v1 senemos.android_handoff=valid senemos.android_handoff=valid' \
    'senemos.boot=shared-v1 senemos.android_handoff=valid senemos.boot=unexpected'; do
    if "$dispatcher" --check-shared-handoff-fixture "$cmdline"; then exit 1; fi
done

unshare -Ur -m --propagation private bash -Eeuo pipefail -c '
    "$1" --stage-android-fixture android.manifest android.gz "$PWD/android-root"
    mountpoint -q android-root
    [[ $(findmnt -nro FSTYPE -M android-root) == tmpfs ]]
    [[ $(stat -c "%u:%g:%a" android-root/init) == 0:0:750 ]]
    for path in dev proc sys run; do [[ -d android-root/$path && ! -L android-root/$path ]]; done
    cmp init-fixture android-root/init
    cmp payload android-root/target
    [[ $(stat -c %i android-root/target) == "$(stat -c %i android-root/target-alias)" ]]
    if "$1" --stage-android-fixture android.manifest android.gz "$PWD/android-root"; then exit 1; fi
    umount android-root
    if "$1" --stage-android-fixture writable.manifest writable.gz "$PWD/writable-root"; then exit 1; fi
    [[ ! -e writable-root ]]
' bash "$dispatcher"
printf '%s\n' 'Systemd Android tmpfs staging, init mode, hardlinks, cleanup and slot disagreement passed'
