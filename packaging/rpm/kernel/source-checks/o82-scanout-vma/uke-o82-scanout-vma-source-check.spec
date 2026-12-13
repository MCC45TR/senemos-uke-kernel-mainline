%global debug_package %{nil}
Name: uke-o82-scanout-vma-source-check
Version: 1.0.2
Release: 1%{?dist}
Summary: Check bounded Uke framebuffer VMA ownership
License: GPL-2.0-only
ExclusiveArch: aarch64
Source0: uke-o82-scanout-vma-source-check.tar.xz
BuildRequires: bash curl gnupg2 rpm-build cpio tar xz git-core
BuildRequires: clang llvm lld gcc libubsan compiler-rt
BuildRequires: make bc bison flex perl diffutils coreutils grep sed gawk
BuildRequires: elfutils-libelf-devel openssl openssl-devel ncurses-devel dwarves
BuildRequires: python3

%description
Run isolated lifetime assertions and compile the affected ARM64 objects from
the Linux 7.3.6 archive in the signed Uke kernel source RPM.

%prep
mkdir inputs
printf '%%s  %%s\n' "8f35783d953985842490b20eee316d4cda338d80badafcd86bc0dc4c89e4b0b1" "%{SOURCE0}" | sha256sum -c --strict
tar -xJf "%{SOURCE0}" -C inputs
(cd inputs; sha256sum -c --strict SHA256SUMS)

%build
bash inputs/qualify-source.sh "$PWD/inputs" "$PWD/validation.txt"

%install
install -Dm644 validation.txt "%{buildroot}%{_datadir}/doc/%{name}/validation.txt"

%files
%{_datadir}/doc/%{name}/validation.txt

%changelog
* Mon Nov 30 2026 Uke Linux Maintainers - 1.0.2-1
- Include framebuffer unwind and writeback error propagation.

* Mon Nov 30 2026 Uke Linux Maintainers - 1.0.1-1
- Restrict retention admission to the DPU plane prepare path.

* Mon Nov 30 2026 Uke Linux Maintainers - 1.0.0-1
- Check source replay, lifetime limits and ARM64 compilation.
