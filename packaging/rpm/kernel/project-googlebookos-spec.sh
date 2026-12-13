#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail
export LC_ALL=C

[[ $# == 7 && -s $1 && $2 =~ ^[a-z0-9-]+$ && $3 =~ ^[1-9][0-9]*$ &&
   $4 =~ ^[0-9]+\.[0-9]+\.[0-9]+-[1-9][0-9]*-unstable$ &&
   $5 =~ ^[0-9a-f]{64}$ && $6 =~ ^[0-9a-f]{64}$ && $7 =~ ^[0-9a-f]{40}$ &&
   ${GBOS_RAM_PROBE:-0} =~ ^[01]$ ]]
if grep -Eq '^Source900[0-2]:' "$1"; then
    printf 'GooglebookOS sources overlap the Fedora source inventory.\n' >&2
    exit 1
fi

# Keep the source sequence through the production callback. The outer
# source wrappers unwind their temporary overlays on callback exit.
awk -v name="$2" -v rev="$3" -v release="$4" -v parent="$5" -v core="$6" -v commit="$7" \
    -v ram_probe="${GBOS_RAM_PROBE:-0}" '
    BEGIN {
        split(release, parent_release, "-")
        split(parent_release[1], linux_version, ".")
        rust_binder = linux_version[1] > 7 || (linux_version[1] == 7 && linux_version[2] >= 4)
    }
    /^%description$/ { section = "metadata"; next }
    /^%prep$/ {
        print "%prep"
        section = "prep"
        next
    }
    /^%build$/ { section = "build"; print; next }
    section == "" {
        if ($0 ~ /^Name:/) { print "Name: " name; next }
        if ($0 ~ /^Release:/) { print "Release: " parent_release[2] ".gbos" rev "%{?dist}"; next }
        if ($0 ~ /^Summary:/) { print "Summary: Uke mainline GooglebookOS kernel build artifacts"; next }
        if ($0 ~ /^(Requires|Recommends|Suggests|Provides|Obsoletes|Conflicts)(\([^)]*\))?:/) next
        print
        next
    }
    section == "metadata" && !described++ {
        print "Source9000: gbos-profile.tar.xz"
        print "Source9001: gbos-fedora.config"
        print "Source9002: gbos-inputs.sha256"
        print "BuildRequires: patch"
        if (ram_probe) print "BuildRequires: busybox"
        if (rust_binder) print "BuildRequires: rust, rust-src, bindgen-cli, clang-libs, elfutils-libelf-devel, elfutils-devel, zlib-devel"
        print ""
        print "%description"
        print "Kernel Image, Uke device tree and signed modules for GooglebookOS image composition."
        print "The artifacts are stored under /usr/share and carry no device activation hooks."
        print ""
    }
    section == "prep" { print; next }
    section == "build" {
        if ($0 ~ /^bash "\$[A-Za-z_][A-Za-z0-9_]*\/build-with-runtime-layer\.sh" /) {
            if (++starts != 1) exit 2
            print "(cd %{_sourcedir}; sha256sum -c --strict %{SOURCE9002})"
            print "gbos_profile=%{_topdir}/gbos-profile"
            print "gbos_export=%{_topdir}/gbos-export"
            print "mkdir \"$gbos_profile\""
            print "tar -xJf %{SOURCE9000} -C \"$gbos_profile\""
            print "gbos_status=0"
            print "if " $0
            next
        }
        if ($0 ~ /^[[:blank:]]+bash boot-recipe\/src\/boot\/build-payload\.sh /) {
            if (starts != 1 || ++callbacks != 1) exit 2
            print "    env GBOS_RAM_PROBE=" ram_probe " bash \"$gbos_profile/packaging/rpm/kernel/export-googlebookos-kernel.sh\" \"$PWD\" %{SOURCE9001} \"$gbos_export\" \"$jobs\" \"$gbos_profile\""
            print "then"
            print "    echo \"Expected cumulative layer unwind after GooglebookOS export\" >&2"
            print "    exit 1"
            print "else"
            print "    gbos_status=$?"
            print "fi"
            print "test \"$gbos_status\" -eq 42"
            print "(cd \"$gbos_export\"; sha256sum -c --strict SHA256SUMS)"
            print "printf \"%s\\n\" " release " > \"$gbos_export/fedora-parent.release\""
            print "printf \"%s\\n\" " parent " > \"$gbos_export/fedora-parent-srpm.sha256\""
            print "printf \"%s\\n\" " core " > \"$gbos_export/fedora-parent-core.sha256\""
            print "printf \"%s\\n\" " commit " > \"$gbos_export/gbos-profile.commit\""
            section = "end"
            next
        }
        if ($0 ~ /^%(check|install|files)([[:blank:]]|$)/) exit 2
        print
    }
    END { if (starts != 1 || callbacks != 1) exit 2 }
' "$1"

cat <<'SPEC'

%install
mkdir -p %{buildroot}%{_datadir}/%{name}
cp -a %{_topdir}/gbos-export/. %{buildroot}%{_datadir}/%{name}/

%files
%{_datadir}/%{name}
SPEC
