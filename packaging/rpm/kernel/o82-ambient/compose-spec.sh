#!/usr/bin/bash
set -Eeuo pipefail
source_spec=$(realpath -e "${1:?approved cumulative spec}")
source_id="${2:?unused RPM source number}"
output=${3:?new cumulative spec}
[[ "$source_id" =~ ^[1-9][0-9]{2,3}$ && ! -e "$output" ]]
! grep -q "^Source$source_id:" "$source_spec"
! grep -q 'o82-ambient.tar.xz' "$source_spec"
[[ $(grep -c '^%description$' "$source_spec") == 1 ]]
[[ $(grep -c '^bash boot-recipe/src/boot/build-payload.sh "\$PWD"' "$source_spec") == 1 ]]
awk -v number="$source_id" '
    /^%description$/ {
        print "Source" number ": o82-ambient.tar.xz"
        print ""
    }
    /^bash boot-recipe\/src\/boot\/build-payload.sh "\$PWD"/ {
        print "ambient_assets=$PWD/native-generated/o82-ambient"
        print "mkdir -p \"$ambient_assets\""
        print "tar -xJf %{SOURCE" number "} -C \"$ambient_assets\" --strip-components=1"
        print "bash \"$ambient_assets/apply.sh\" \"$PWD\""
        print $0
        print "bash \"$ambient_assets/check-linked.sh\" \"$PWD\" %{_uke_out}"
        print "bash \"$ambient_assets/apply.sh\" \"$PWD\" --reverse"
        next
    }
    { print }
' "$source_spec" > "$output"
