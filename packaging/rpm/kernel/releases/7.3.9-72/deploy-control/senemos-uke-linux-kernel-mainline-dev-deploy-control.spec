# SPDX-License-Identifier: GPL-2.0-only
# Kernel companion. Keep exactly the same EVR and install-only lifecycle.
%global krel %{version}-72-unstable
%global directory %{_libexecdir}/senemos/deploy-control/%{krel}
Name: senemos-uke-linux-kernel-mainline-dev-deploy-control
Version: 7.3.9
Release: 72%{?dist}
Summary: Offline integrity verification for the Senemos Uke kernel
License: GPL-2.0-only
SourceLicense: GPL-2.0-only AND MIT
URL: https://github.com/MCC45TR/senemos-uke-kernel-mainline
BuildArch: noarch
Source0: kernel-input
Source1: verify-installed
Source2: verify-build.sh
Source3: check-tree.sh
Source4: project.gpg
Source6: check-boot.sh
Source7: inspect-embedded-initramfs.sh
Provides: installonlypkg(kernel)
Requires: coreutils
Requires: findutils
Requires: diffutils
BuildRequires: coreutils
BuildRequires: bash /usr/bin/curl jq rpm rpm-build cpio tar xz zstd kmod perl-interpreter openssl gzip findutils grep gawk sed diffutils

%description
Verify the boot bundle and loadable drivers of one Senemos kernel against
the independent inventory of its signed COPR packages. Run the versioned
verify command with an optional mounted root directory.

%prep
%setup -q -c -T
grep -Fx '11590242 %{version}-72 cf1457ea6dd55ce4faee480bc9b54d5ed3dff4d6d0d2a5f95a2d93664c0b5984' %{SOURCE0}
for script in %{SOURCE1} %{SOURCE2} %{SOURCE3} %{SOURCE6} %{SOURCE7}; do bash -n "$script"; done

%build
bash %{SOURCE2} 11590242 %{version}-72 cf1457ea6dd55ce4faee480bc9b54d5ed3dff4d6d0d2a5f95a2d93664c0b5984 %{SOURCE4} "$PWD/SHA256SUMS"

%install
install -Dm755 %{SOURCE1} %{buildroot}%{directory}/verify
install -Dm644 SHA256SUMS %{buildroot}%{directory}/SHA256SUMS

%check
inventory=%{buildroot}%{directory}/SHA256SUMS
grep -E '^[a-f0-9]{64}  usr/lib/modules/%{krel}/vmlinuz$' "$inventory"
grep -F '  usr/lib/senemos/kernel-updates/%{krel}/linux.img' "$inventory"
grep -F '  usr/lib/senemos/kernel-updates/%{krel}/userdata.img' "$inventory"
test "$(grep -Fc '  usr/lib/modules/%{krel}/kernel/' "$inventory")" -gt 0
mkdir empty
if %{buildroot}%{directory}/verify "$PWD/empty" >/dev/null 2>&1; then exit 1; fi

%files
%{directory}

%changelog
* Thu Dec 24 2026 Senemos Uke contributors - 7.3.9-72
- Verify the published ARM64 artifacts for the matching kernel release.
