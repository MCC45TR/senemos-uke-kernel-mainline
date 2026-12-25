# SPDX-License-Identifier: GPL-2.0-only
# Already stripped and signed by Kbuild. Preserve the exact module bytes.
%global debug_package %{nil}
%global __os_install_post %{nil}
%global _build_id_links none
%global _binary_payload w5T%{?uke_rpm_jobs}%{!?uke_rpm_jobs:4}.zstdio
%global family senemos-uke-linux-kernel-mainline-unstable-local
%global abi %{version}-uke-local
%global dest %{_prefix}/lib/senemos/development/%{abi}
Name: %{family}-core
Version: 7.4.0
Release: %{local_revision}%{?dist}
Summary: ARM64 Senemos Uke development kernel and symbols
License: GPL-2.0-only
ExclusiveArch: aarch64
AutoReqProv: no
Source0: Image
Source1: sm7675-xiaomi-uke.dtb
Source2: config
Source3: kernel.release
Source4: System.map
Source5: Module.symvers
Source6: signing_key.x509
Source7: modules.tar.zst
Source8: SHA256SUMS
Requires: %{family}-modules = %{version}-%{release}

%description
Local ARM64 Image, Uke device tree and kernel development metadata.
Installed in an isolated directory without boot slot integration.

%package -n %{family}-modules
Summary: Signed ARM64 modules for the local Senemos Uke development kernel
AutoReqProv: no

%description -n %{family}-modules
The stripped modules, built-in list and module order for this development ABI.

%prep
%setup -q -c -T
test "$(cat %{SOURCE3})" = "%{abi}"

%install
dest=%{buildroot}%{dest}
install -d -m755 "$dest"
install -m644 %{SOURCE0} %{SOURCE1} %{SOURCE2} %{SOURCE3} %{SOURCE4} %{SOURCE5} %{SOURCE6} "$dest/"
tar --zstd -xf %{SOURCE7} --strip-components=3 --no-same-owner -C "$dest" lib/modules/%{abi}
find "$dest" -type d -exec chmod 755 {} +
find "$dest" -type f -exec chmod 644 {} +

%check
cd %{buildroot}%{dest}
find kernel -type f -name '*.ko' | LC_ALL=C sort > ../actual
LC_ALL=C sort modules.order | cmp - ../actual
rm ../actual
test -s modules.order
test -s modules.builtin
test -s modules.builtin.modinfo

%files
%dir %{dest}
%{dest}/Image
%{dest}/sm7675-xiaomi-uke.dtb
%{dest}/config
%{dest}/kernel.release
%{dest}/System.map
%{dest}/Module.symvers
%{dest}/signing_key.x509

%files -n %{family}-modules
%{dest}/kernel
%{dest}/modules.order
%{dest}/modules.builtin
%{dest}/modules.builtin.modinfo

%changelog
* Wed Dec 16 2026 Senemos Uke contributors - 7.3.9-1
- Build local development packages for Linux 7.3.9.

* Sat Dec 12 2026 Senemos Uke contributors - 7.3.8-0.local
- Package isolated AArch64 development images and signed kernel modules.
