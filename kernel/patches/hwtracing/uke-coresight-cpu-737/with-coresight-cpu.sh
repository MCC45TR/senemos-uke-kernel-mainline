#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C
[[ $# -ge 2 ]]
assets=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)
kernel=$(realpath -e -- "$1")
shift
cd -- "$kernel"
boot=boot-recipe/src/boot/build-payload.sh
migration=native-profile/packaging/native/check-migration-boot-config731.sh
sha256sum -c --strict "$assets/pre.sha256"
work=$(mktemp -d "$kernel/native-generated/coresight-restore.XXXXXXXX")
mapfile -t tracked < <(awk '{print $2}' "$assets/pre.sha256")
tar -cf "$work/original.tar" -- "$boot" "$migration" "${tracked[@]}"
restore() {
    local status=$?
    trap - EXIT
    if tar -xpf "$work/original.tar" -C "$kernel" &&
       tar -df "$work/original.tar" -C "$kernel" &&
       sha256sum -c --strict "$assets/pre.sha256"; then
        rm -f -- "$work/original.tar" "$work/boot.new" "$work/migration.new"
        rmdir -- "$work"
    else
        printf 'Unable to restore CoreSight source preimages from %s\n' "$work/original.tar" >&2
        status=1
    fi
    exit "$status"
}
trap restore EXIT
trap 'exit 130' INT
trap 'exit 143' TERM HUP
awk '
    {print}
    pending {
        if ($0 != "    \"$kernel\" \"$out\" \"${release_args[@]}\"") exit 2
        print "bash \"$kernel/native-generated/uke-coresight-cpu-737/enable-config.sh\" \\"
        print "    \"$kernel\" \"$out\" \"${release_args[@]}\""
        inserted++
        pending=0
        next
    }
    $0 == "bash \"$kernel/native-generated/uke-mifc-peer-ulog-737/enable-config.sh\" \\" {pending=1}
    END {if (pending || inserted != 1) exit 2}
' "$boot" > "$work/boot.new"
awk '
    $0 == "bash \"$kernel/native-generated/uke-mifc-peer-ulog-737/project-config.sh\" \\" {
        print "bash \"$kernel/native-generated/uke-coresight-cpu-737/project-config.sh\" \\"
        print "    \"$effective\" > \"$stage/uke-coresight-cpu-inverse.config\""
        print "effective=\"$stage/uke-coresight-cpu-inverse.config\""
        inserted++
    }
    {print}
    END {if (inserted != 1) exit 2}
' "$migration" > "$work/migration.new"
bash -n "$work/boot.new"
bash -n "$work/migration.new"
patch -p1 --forward --fuzz=0 < "$assets/0001-uke-coresight-cpu-etf.patch"
sha256sum -c --strict "$assets/post.sha256"
bash "$assets/check-admission.sh" "$kernel"
cat "$work/boot.new" > "$boot"
cat "$work/migration.new" > "$migration"
"$@"
