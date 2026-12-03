#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C

tree=$(realpath -e -- "$1")
assets=$(realpath -e -- "$2")
receipt=$(realpath -m -- "$3")
shift 3
arm64_kconfig_only=false
if [[ ${1:-} == --arm64-kconfig-only ]]; then
    arm64_kconfig_only=true
    shift
fi
[[ $# -gt 0 && -f $tree/Makefile ]]
(cd "$assets" && sha256sum --check --strict --quiet SHA256SUMS)
mkdir -p -- "$(dirname -- "$receipt")"
work=$(mktemp -d "$(dirname -- "$receipt")/source-rebase.XXXXXXXX")
cd "$tree"

changed=()
created_dirs=()
restore() {
    local status=$? path directory i

    trap - EXIT
    for path in "${changed[@]}"; do
        if [[ -f $work/original/$path ]]; then
            cp -p -- "$work/original/$path" "$path" &&
                cmp -s -- "$work/original/$path" "$path" || status=44
        elif [[ -f $path || -L $path ]]; then
            unlink -- "$path" || status=44
        else
            [[ ! -e $path ]] || status=44
        fi
    done
    for ((i=${#created_dirs[@]} - 1; i >= 0; i--)); do
        directory=${created_dirs[i]}
        rmdir -- "$directory" || status=44
    done
    if ((status == 44)); then
        printf 'Source restoration needs examination in %s\n' "$work" >&2
    else
        find "$work" -depth -delete
    fi
    exit "$status"
}
trap restore EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

same_file() {
    if [[ -f $1 && -f $2 ]]; then
        cmp -s -- "$1" "$2" && [[ $(stat -c %a -- "$1") == "$(stat -c %a -- "$2")" ]]
    else
        [[ ! -e $1 && ! -e $2 ]]
    fi
}

paths=()
declare -A resolved_preimage=()
if [[ $arm64_kconfig_only == false && -f $assets/resolved-preimages.sha256 ]]; then
    while read -r digest path; do
        [[ $digest =~ ^[a-f0-9]{64}$ && $path =~ ^[A-Za-z0-9_./,+@-]+$ &&
           $path != /* && /$path/ != */../* && -f $assets/resolved/$path &&
           ! -L $assets/resolved/$path ]]
        resolved_preimage[$path]=$digest
    done < "$assets/resolved-preimages.sha256"
fi
conflicts=0
: > "$receipt"
while IFS= read -r path; do
    [[ $path =~ ^[A-Za-z0-9_./,+@-]+$ && $path != /* && /$path/ != */../* ]]
    old=$assets/old/$path
    new=$assets/new/$path
    merged=$work/next/$path
    for file in "$path" "$old" "$new"; do
        [[ ! -L $file && ( ! -e $file || -f $file ) ]]
    done
    if [[ -n ${resolved_preimage[$path]:-} ]]; then
        if ! printf '%s  %s\n' "${resolved_preimage[$path]}" "$path" |
            sha256sum --check --strict --quiet -; then
            printf 'conflict\t%s\n' "$path" >> "$receipt"
            ((++conflicts))
            continue
        fi
        printf 'resolved\t%s\n' "$path" >> "$receipt"
        if same_file "$path" "$assets/resolved/$path"; then
            continue
        fi
        mkdir -p -- "${merged%/*}"
        cp -p -- "$assets/resolved/$path" "$merged"
        paths+=("$path")
        continue
    fi
    [[ -f $old || -f $new ]]
    if same_file "$path" "$new"; then
        printf 'already-applied\t%s\n' "$path" >> "$receipt"
        continue
    fi

    mkdir -p -- "${merged%/*}"
    if same_file "$path" "$old"; then
        if [[ -f $new ]]; then
            cp -p -- "$new" "$merged"
        fi
        printf 'upstream\t%s\n' "$path" >> "$receipt"
    elif [[ -f $path && -f $old && -f $new ]] &&
         [[ $(stat -c %a -- "$old") == "$(stat -c %a -- "$new")" ]] &&
         git merge-file -p -- "$path" "$old" "$new" > "$merged"; then
        chmod --reference="$path" -- "$merged"
        printf 'merged\t%s\n' "$path" >> "$receipt"
    else
        printf 'conflict\t%s\n' "$path" >> "$receipt"
        ((++conflicts))
        continue
    fi
    paths+=("$path")
done < <(
    if [[ $arm64_kconfig_only == true ]]; then
        printf '%s\n' arch/arm64/Kconfig
    else
        { cat "$assets/upstream-paths"; printf '%s\n' "${!resolved_preimage[@]}"; } | awk 'NF' | sort -u
    fi
)
awk -F '\t' '{count[$1]++} END {for (state in count) print state, count[state]}' "$receipt" | sort
if ((conflicts)); then
    awk -F '\t' '$1 == "conflict" {print $2}' "$receipt" >&2
    exit 1
fi

for path in "${paths[@]}"; do
    original=$work/original/$path
    merged=$work/next/$path
    if [[ -f $path ]]; then
        mkdir -p -- "${original%/*}"
        cp -p -- "$path" "$original"
    fi
    changed+=("$path")
    if [[ -f $merged ]]; then
        if [[ $path == */* ]]; then
            directory=${path%/*}
            missing_dirs=()
            while [[ ! -d $directory ]]; do
                missing_dirs+=("$directory")
                [[ $directory == */* ]] || break
                directory=${directory%/*}
            done
            for ((i=${#missing_dirs[@]} - 1; i >= 0; i--)); do
                mkdir -- "${missing_dirs[i]}"
                created_dirs+=("${missing_dirs[i]}")
            done
        fi
        cp -p -- "$merged" "$path"
    else
        unlink -- "$path"
    fi
    same_file "$path" "$merged"
done

"$@"
