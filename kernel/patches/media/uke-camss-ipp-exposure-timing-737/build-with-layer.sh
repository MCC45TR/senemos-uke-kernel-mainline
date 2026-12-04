#!/usr/bin/bash
set -Eeuo pipefail
export LC_ALL=C
umask 077
[[ $# -ge 3 && -d $1 && -d $2 ]]
tree=$(realpath -- "$1")
assets=$(realpath -- "$2")
shift 2
(
    cd -- "$assets"
    sha256sum --check --strict --quiet SHA256SUMS
)
(
    cd -- "$tree"
    sha256sum --check --strict --quiet "$assets/preimages.sha256"
    git apply --check "$assets/change.patch"
    git apply "$assets/change.patch"
)
restore() {
    local status=$?
    trap - EXIT
    (
        cd -- "$tree"
        sha256sum --check --strict --quiet "$assets/postimages.sha256"
        git apply --check --reverse "$assets/change.patch"
        git apply --reverse "$assets/change.patch"
        sha256sum --check --strict --quiet "$assets/preimages.sha256"
    ) || exit 78
    exit "$status"
}
trap restore EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
(
    cd -- "$tree"
    sha256sum --check --strict --quiet "$assets/postimages.sha256"
)
bash "$assets/check.sh" "$tree" "$assets/fixture.c"
"$@"
