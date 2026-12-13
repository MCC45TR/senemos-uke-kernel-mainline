#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C

assets=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P)
cd -- "$1"
shift
(( $# > 0 ))
patch=$assets/0001-drm-msm-skip-gpu-initialization-on-kms-only-open.patch
source=drivers/gpu/drm/msm/msm_drv.c
before=cd2cf7b683afd7e031b05a9d847889672b35465b924a6aae9e414c5bfdeca05a
after=ca832f86a6d964428cfd3e977c20097bad3d8526eacf79b4ab2ebb8169bcbef1
printf '%s  %s\n' "$before" "$source" | sha256sum --strict --check
git apply --check --whitespace=error-all "$patch"
git apply --whitespace=error-all "$patch"
restore() {
    local status=$?
    trap - EXIT
    if ! git apply --reverse --check "$patch" ||
       ! git apply --reverse "$patch" ||
       ! printf '%s  %s\n' "$before" "$source" | sha256sum --strict --check; then
        printf '%s\n' 'Unable to restore the MSM KMS-open source.' >&2
        status=1
    fi
    exit "$status"
}
trap restore EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
printf '%s  %s\n' "$after" "$source" | sha256sum --strict --check
"$@"
