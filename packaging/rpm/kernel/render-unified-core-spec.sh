#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Carry the shared boot image in the existing unstable core RPM.
set -Eeuo pipefail
export LC_ALL=C
[[ $# == 4 ]] || {
    echo "Usage: ${0##*/} CUMULATIVE_SPEC UNIFIED_SOURCE_TAR ALLOCATED_RELEASE NEW_SPEC" >&2
    exit 2
}
parent=$(realpath -e -- "$1")
archive=$(realpath -e -- "$2")
revision=$3
output=$(realpath -m -- "$4")
[[ ${archive##*/} == uke-unified-boot-proof.tar.xz && $revision =~ ^[1-9][0-9]{0,5}$ ]]
[[ ! -e $output && ! -L $output ]]
current=$(sed -nE 's/^%global normal_rpm_release ([1-9][0-9]{0,5})$/\1/p' "$parent")
[[ $current =~ ^[1-9][0-9]{0,5}$ && $((current + 1)) == "$revision" ]]
version=$(sed -nE 's/^Version: ([0-9]+\.[0-9]+\.[0-9]+)$/\1/p' "$parent")
[[ $version =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]]
grep -Fxq 'Name: senemos-uke-linux-kernel-mainline-unstable' "$parent"
grep -Fxq '/usr/share/senemos/uke/%{krel}/' "$parent"
source=$(sed -nE 's/^Source([0-9]+): uke-unified-boot-proof\.tar\.xz$/\1/p' "$parent")
[[ $source =~ ^[0-9]+$ ]]
sha=$(sha256sum < "$archive")
commit=$(tar -xJOf "$archive" source-commit)
[[ $commit =~ ^[a-f0-9]{40}$ ]]
day=$(date '+%a %b %d %Y')

tmp=$(mktemp "${output}.XXXXXXXX")
trap 'rm -f -- "$tmp"' EXIT
awk -v revision="$revision" -v version="$version" -v day="$day" \
    -v source="$source" -v sha="${sha%% *}" -v commit="$commit" '
    function install_helper() {
        print "if test \"$(jq -er .android_bootstrap.profile_id \"$proof/unified-boot-manifest.json\")\" = axionos-2.9-20261123-uke; then install -m0755 \"$proof/axion-boot-modules\" \"$unified/\"; fi"
    }
    /^%global normal_rpm_release / {
        print "%global normal_rpm_release " revision
        release_count++
        next
    }
    $1 == "echo" && $2 ~ /^[0-9a-f]{64}$/ && $3 == "%{SOURCE" source "}" {
        $2 = sha
        print
        pin_count++
        next
    }
    /^test "\$\(jq -er \.proof_source_commit "\$proof\/unified-boot-manifest\.json"\)" = [0-9a-f]{40}$/ {
        old_source_check++
        next
    }
    /^grep -Fxq '\''CONFIG_ANDROID_BINDER_DEVICES="binder,hwbinder,vndbinder"'\'' "\$proof\/\.config"$/ {
        old_binder_check++
        next
    }
    /^printf '\''Unified boot build checks passed/ {
        print "test \"$(jq -er .proof_source_commit \"$proof/unified-boot-manifest.json\")\" = " commit
        print "grep -Fxq '\''CONFIG_ANDROID_BINDER_DEVICES=\"binder,hwbinder,vndbinder\"'\'' \"$proof/.config\""
        check_count++
    }
    /^unified=%\{buildroot\}%\{_datadir\}\/senemos\/uke\/%\{krel\}\/unified$/ { existing_install++ }
    /^if test .*install -m0755 "\$proof\/axion-boot-modules" "\$unified\/"; fi$/ { next }
    /^\(cd "\$unified" && sha256sum -c --strict --quiet SHA256SUMS\)$/ {
        if (existing_install != 1) exit 1
        install_helper()
        install_count++
    }
    /^%files$/ && existing_install == 0 {
        print "unified=%{buildroot}%{_datadir}/senemos/uke/%{krel}/unified"
        print "install -d -m0755 \"$unified\""
        print "install -m0644 \"$proof\"/{senemos-uke-unified.boot.img,unified-boot-manifest.json,.config,modules.sha256,SHA256SUMS} \"$unified/\""
        install_helper()
        print "(cd \"$unified\" && sha256sum -c --strict --quiet SHA256SUMS)"
        print ""
        install_count++
    }
    /^%changelog$/ {
        print
        print "* " day " Uke Linux <75160848+MCC45TR@users.noreply.github.com> - " version "-" revision
        print "- Carry the Fedora and AxionOS shared boot image in the unstable core package."
        print "- Package the signed boot module set verifier for AxionOS."
        print ""
        changelog_count++
        next
    }
    { print }
    END {
        if (release_count != 1 || pin_count != 1 || check_count != 1 ||
            install_count != 1 || changelog_count != 1 || existing_install > 1 ||
            old_source_check != old_binder_check || old_source_check != existing_install) exit 1
    }
' "$parent" > "$tmp"
ln -- "$tmp" "$output"
