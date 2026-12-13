#!/usr/bin/bash
# SPDX-License-Identifier: MIT
# Preserve the verified native source preparation and replace the final build.
set -Eeuo pipefail
export LC_ALL=C
umask 077

[[ $# == 2 ]] || {
    echo "Usage: ${0##*/} EXPANDED_SIGNED_KERNEL_SPEC NEW_BUILD_SCRIPT" >&2
    exit 2
}
spec=$(realpath -e -- "$1")
output=$(realpath -m -- "$2")
[[ -f $spec && ! -e $2 && ! -L $2 ]]
stage=$(mktemp -- "${output}.XXXXXXXX")
trap 'rm -f -- "$stage"' EXIT

cat > "$stage" <<'SCRIPT'
#!/usr/bin/bash
set -Eeuo pipefail
[[ $(uname -m) == aarch64 && $# -ge 2 ]] || {
    echo "Usage on AArch64: $0 RESCUE_SOURCE_CAPSULE PRODUCER [ARGS...]" >&2
    exit 2
}
rescue_capsule=$(realpath -e -- "$1")
rescue_producer=$(realpath -e -- "$2")
[[ -d $rescue_capsule && -f $rescue_producer && -x $rescue_producer ]]
shift 2
rescue_args=("$@")
SCRIPT

awk '
    BEGIN {
        leaf = "env UKE_CAMSS_MANAGER_REFERENCE=1 bash \"$unified_proof_assets/packaging/rpm/kernel/with-unified-boot-proof.sh\" boot-recipe/src/boot/build-payload.sh \"$PWD\" "
        quote=sprintf("%c", 39)
        release="^" quote "[0-9]+[.][0-9]+[.][0-9]+-[1-9][0-9]*-unstable" quote "$"
    }
    /^Name:[[:space:]]+senemos-uke-linux-kernel-mainline-unstable$/ { names++ }
    $0 == "%build" { builds++; building=1; previous=""; next }
    /^%(check|install|files|changelog)([[:space:]]|$)/ { building=0 }
    {
        current=$0
        sub(/^[[:blank:]]+/, "", current)
        if (index(current, leaf) == 1) {
            leaves++
            count=split(substr(current, length(leaf)+1), args, /[[:blank:]]+/)
            if (!building || previous !~ /\\$/ || count!=5 || args[3] !~ release ||
                args[4] != "\"$jobs\"" || args[5] != "fs19xx-vi-diagnostic") invalid=1
            indentation=substr($0, 1, length($0)-length(current))
            print indentation "env UKE_CAMSS_MANAGER_REFERENCE=1 bash \"$rescue_capsule/packaging/rpm/kernel/run-standalone-rescue-source.sh\" \\"
            print indentation "    \"$unified_proof_assets\" \"$rescue_capsule\" \"$PWD\" \\"
            print indentation "    \"$rescue_producer\" \"${rescue_args[@]}\""
            building=0
            next
        }
        if (building) print
        previous=$0
    }
    END {
        if (names!=1 || builds!=1 || leaves!=1 || invalid) {
            print "Refused an unexpected native kernel source recipe" > "/dev/stderr"
            exit 1
        }
    }
' "$spec" >> "$stage"
bash -n "$stage"
chmod 0700 "$stage"
mv -T --no-clobber -- "$stage" "$output"
[[ ! -e $stage ]]
