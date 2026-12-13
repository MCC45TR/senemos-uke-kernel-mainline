#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Preserve the cumulative source callback pattern from project-googlebookos-spec.sh.
set -euo pipefail
export LC_ALL=C

[[ $# == 6 && -s $1 && $2 =~ ^senemos-uke-el2-(no-call|query-only)(-diskless)?-build$ &&
   $3 =~ ^(no-call|query-only)(-diskless)?$ && $4 =~ ^7\.3\.6-310[1234]-kvm$ &&
   $5 =~ ^[1-9][0-9]*$ && $6 =~ ^[0-9a-f]{40}$ ]]
[[ $2 == "senemos-uke-el2-$3-build" ]]
case "$3:$4" in
    no-call:7.3.6-3101-kvm|query-only:7.3.6-3102-kvm) ;;
    no-call-diskless:7.3.6-3103-kvm|query-only-diskless:7.3.6-3104-kvm) ;;
    *) exit 64 ;;
esac
if grep -Eq '^Source90(10|11):' "$1"; then
    echo 'Observation sources overlap the parent source inventory' >&2
    exit 65
fi

awk -v name="$2" -v profile="$3" -v abi="$4" -v revision="$5" -v commit="$6" '
    /^%description$/ { section="metadata"; next }
    /^%prep$/ { section="prep"; print; next }
    /^%build$/ { section="build"; print; next }
    section == "" {
        if ($0 ~ /^Name:/) { print "Name: " name; next }
        if ($0 ~ /^Release:/) { print "Release: 31.obs" revision "%{?dist}"; next }
        if ($0 ~ /^Summary:/) { print "Summary: Uke EL2 observation boot artifacts"; next }
        if ($0 ~ /^(Requires|Recommends|Suggests|Provides|Obsoletes|Conflicts)(\([^)]*\))?:/) next
        print
        next
    }
    section == "metadata" && !described++ {
        print "Source9010: uke-el2-observation.tar.xz"
        print "Source9011: uke-el2-observation-inputs.sha256"
        if (profile ~ /-diskless$/) print "BuildRequires: glibc-static libstdc++-static"
        print ""
        print "%description"
        print "Isolated diagnostic boot images and matching signed modules for Uke."
        print "The RPM stores verified artifacts under /usr/share."
        print ""
    }
    section == "prep" { print; next }
    section == "build" {
        if ($0 ~ /^bash "\$[A-Za-z_][A-Za-z0-9_]*\/build-with-runtime-layer\.sh" /) {
            if (++starts != 1) exit 65
            print "(cd %{_sourcedir}; sha256sum --strict -c %{SOURCE9011})"
            print "observation_src=%{_topdir}/uke-el2-observation-source"
            print "observation_export=%{_topdir}/uke-el2-observation-export"
            print "mkdir \"$observation_src\""
            print "tar -xJf %{SOURCE9010} -C \"$observation_src\""
            print "observation_status=0"
            print "if " $0
            next
        }
        if ($0 ~ /^[[:blank:]]+bash boot-recipe\/src\/boot\/build-payload\.sh /) {
            if (starts != 1 || ++callbacks != 1 || !sub(/%\{krel\}/, abi)) exit 65
            sub(/bash boot-recipe\/src\/boot\/build-payload\.sh /,
                "bash \"$observation_src/packaging/rpm/kernel/export-uke-el2-observation.sh\" \"$observation_export\" " profile " ")
            print
            print "then"
            print "    echo \"Expected source wrapper unwind after observation export\" >&2"
            print "    exit 1"
            print "else"
            print "    observation_status=$?"
            print "fi"
            print "test \"$observation_status\" = 42"
            print "printf \"%s\\n\" " commit " > \"$observation_export/experiment.commit\""
            print "(cd \"$observation_export\"; sha256sum experiment.commit >> SHA256SUMS; sha256sum --strict -c SHA256SUMS)"
            section="end"
            next
        }
        if ($0 ~ /^%(check|install|files)([[:blank:]]|$)/) exit 65
        print
    }
    END { if (starts != 1 || callbacks != 1) exit 65 }
' "$1"

cat <<'SPEC'

%install
mkdir -p %{buildroot}%{_datadir}/%{name}
cp -a %{_topdir}/uke-el2-observation-export/. %{buildroot}%{_datadir}/%{name}/

%files
%{_datadir}/%{name}
SPEC

printf '\n%%changelog\n* Sat Nov 28 2026 Senemos Maintainers <75160848+MCC45TR@users.noreply.github.com> - 7.3.6-31.obs%s\n- Build the isolated Uke %s observation artifact.\n' "$5" "$3"
