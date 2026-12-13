#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C

(( $# >= 3 ))
kernel=$(realpath -e -- "$1")
shift
[[ $1 == -- ]]
shift

boot=$kernel/boot-recipe/src/boot/build-payload.sh
migration=$kernel/native-profile/packaging/native/check-migration-boot-config731.sh
[[ -f $boot && -f $migration ]]
scratch=$(mktemp -d)
cp -p -- "$boot" "$scratch/boot"
cp -p -- "$migration" "$scratch/migration"
restore() {
    local status=$?
    trap - EXIT
    if ! cp -p -- "$scratch/boot" "$boot" ||
       ! cp -p -- "$scratch/migration" "$migration" ||
       ! cmp -s -- "$scratch/boot" "$boot" ||
       ! cmp -s -- "$scratch/migration" "$migration"; then
        printf '%s\n' 'Unable to restore the boot configuration hooks.' >&2
        status=1
    fi
    for path in boot migration boot.new migration.new; do
        if [[ -e $scratch/$path ]]; then unlink -- "$scratch/$path"; fi
    done
    rmdir -- "$scratch"
    exit "$status"
}
trap restore EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

awk '
    {print}
    pending {
        if ($0 != "    \"$kernel\" \"$out\" \"${release_args[@]}\"") exit 2
        print "bash \"$kernel/native-generated/uke-mifc-peer-ulog-737/enable-config.sh\" \\"
        print "    \"$kernel\" \"$out\" \"${release_args[@]}\""
        inserted++
        pending=0
        next
    }
    $0 == "bash \"$kernel/native-generated/camera-streams/camera-stream-config.sh\" enable \\" {pending=1}
    END {if (pending || inserted != 1) exit 2}
' "$scratch/boot" > "$scratch/boot.new"
awk '
    $0 == "bash \"$kernel/native-generated/camera-streams/camera-stream-config.sh\" project \\" {
        print "bash \"$kernel/native-generated/uke-mifc-peer-ulog-737/project-config.sh\" \\"
        print "    \"$effective\" > \"$stage/uke-peer-log-inverse.config\""
        print "effective=\"$stage/uke-peer-log-inverse.config\""
        inserted++
    }
    {print}
    END {if (inserted != 1) exit 2}
' "$scratch/migration" > "$scratch/migration.new"
bash -n "$scratch/boot.new"
bash -n "$scratch/migration.new"
cat "$scratch/boot.new" > "$boot"
cat "$scratch/migration.new" > "$migration"
"$@"
