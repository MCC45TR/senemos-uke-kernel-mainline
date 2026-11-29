#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C

assets=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)
cd -- "$1"
shift
(( $# > 0 ))
patch=$assets/0001-asoc-qcom-start-uke-capture-reads-on-pcm-start.patch
source=sound/soc/qcom/qdsp6/q6apm-dai.c
before=78101687586ee7c5bd3c6ba733601dc5dfc18b6031155a884215f77810d2d030
after=83b3dc3dc9d6aa9d277935b007d6e341c4285458d51e97f082cfe236ceaba356
checksum() {
    printf '%s  %s\n' "$1" "$source" | sha256sum --strict --check
}
checksum "$before"
git apply --check --whitespace=error-all "$patch"
git apply --whitespace=error-all "$patch"
restore() {
    local status=$?
    trap - EXIT
    if ! git apply --reverse --check "$patch" ||
       ! git apply --reverse "$patch" || ! checksum "$before"; then
        printf '%s\n' 'Unable to restore the microphone PCM source.' >&2
        status=1
    fi
    exit "$status"
}
trap restore EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
checksum "$after"
bash "$assets/check-capture-start.sh" "$source" "$assets/capture-start-fixture.c"
"$@"
