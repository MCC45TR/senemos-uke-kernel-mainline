#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Check the isolated fourth output and pass the runtime spec to its inherited checker.
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 5 ]]
contract=$(realpath -e -- "$1")
spec=$(realpath -e -- "$2")
shift 2
family=senemos-uke-linux-kernel-mainline-unstable
names=$(rpmspec --target aarch64 -q --qf '%{NAME}\n' "$spec")
[[ $names == "$(printf '%s\n' "$family" "$family-core" "$family-singleboot" "$family-unified-boot-proof")" ]]

work=$(mktemp -d)
trap 'find "$work" -depth -delete' EXIT
awk '
    /^# UKE_UNIFIED_PROOF_(PACKAGE|FILES)_BEGIN$/ {
        if (section) exit 1
        section = $0 ~ /PACKAGE/ ? "package" : "files"
        next
    }
    /^# UKE_UNIFIED_PROOF_(PACKAGE|FILES)_END$/ {
        end = $0 ~ /PACKAGE/ ? "package" : "files"
        if (section != end) exit 1
        sections[end]++
        section = ""
        next
    }
    section == "package" {
        if ($0 ~ /^%(package|description) unified-boot-proof$/) next
        if ($0 ~ /^%/ || $0 ~ /^[[:alnum:]_-]+:/ && $0 !~ /^Summary:/) exit 1
        next
    }
    section == "files" {
        if ($0 != "%files unified-boot-proof" && $0 != "%{_datadir}/senemos/uke-unified-proof/%{krel}/")
            exit 1
        next
    }
    {print}
    END { if (section || sections["package"] != 1 || sections["files"] != 1) exit 1 }
' "$spec" > "$work/runtime.spec"
bash "$contract" "$work/runtime.spec" "$@"
