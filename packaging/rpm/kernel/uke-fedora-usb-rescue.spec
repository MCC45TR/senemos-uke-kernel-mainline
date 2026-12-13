Name:           uke-fedora-usb-rescue
Version:        1.0.0
Release:        1%{?dist}
Summary:        Independently enrolled Fedora USB rescue boot image for Uke
License:        GPL-2.0-only AND GPL-2.0-or-later AND LGPL-2.1-or-later AND MIT AND BSD-3-Clause AND Apache-2.0
URL:            https://github.com/MCC45TR/senemos-uke-kernel-mainline
BuildArch:      noarch
Source0:        standalone-producer.tar.xz
Source1:        operator-entry.tar.xz
Source2:        fedora-runtime.tar.xz
Source3:        copr-signing.asc
Source4:        inputs.json
Source5:        build-fedora-usb-rescue-rpm.sh

# The native worker replays the signed 7.3.7-16 normal source preparation.
BuildRequires:  (uke-plymonth = 1.1.0-3.fc46 without uke-core-meta)
BuildRequires:  alsa-lib-devel alsa-topology-utils alsa-utils android-tools
BuildRequires:  bash bc binutils bison compiler-rt coreutils cpio curl
BuildRequires:  clang = 23.1.7-1.fc46
BuildRequires:  lld = 23.1.7-1.fc46
BuildRequires:  llvm = 23.1.7-1.fc46
BuildRequires:  device-mapper device-mapper-devel dracut dtc e2fsprogs elfutils-libelf-devel f2fs-tools
BuildRequires:  dt-schema = 2026.09-1.fc46
BuildRequires:  findutils flex fontconfig gcc gcc-c++ git-core glibc-static gnupg2
BuildRequires:  grep gzip jq kmod libasan libfdt-devel libsodium-devel libsodium-static
BuildRequires:  json-devel = 3.12.0
BuildRequires:  libstdc++-static libubsan lz4 make ncurses-base ncurses-devel nodejs
BuildRequires:  openssl openssl-devel patch perl pkgconf-pkg-config
BuildRequires:  pkgconfig(libevdev) pkgconfig(libsystemd) pkgconfig(libtsm)
BuildRequires:  plymouth-graphics-libs plymouth-plugin-label plymouth-scripts python3
BuildRequires:  ripgrep rpm-build rsync sed systemd systemd-udev tar util-linux
BuildRequires:  xz zlib-ng-compat-static zstd
%global debug_package %{nil}
%global rescue_data %{_datadir}/%{name}

%description
An ARM64 boot image for the separately enrolled Fedora USB recovery volume
on Uke. The image and its build receipt are packaged as host-readable data.
Installation writes the image to the package data directory for manual
recovery use.

%prep
%setup -q -T -c

%build
bash %{SOURCE5} %{SOURCE4} %{SOURCE0} %{SOURCE1} %{SOURCE2} %{SOURCE3} \
    '%{?dist}' '%{_smp_build_ncpus}' "$PWD/result"

%install
install -d %{buildroot}%{rescue_data}
for item in fedora-usb-rescue.boot.img rescue-image.json System.map config; do
    install -m0644 "result/$item" "%{buildroot}%{rescue_data}/$item"
done
(
    cd %{buildroot}%{rescue_data}
    sha256sum fedora-usb-rescue.boot.img rescue-image.json System.map config > SHA256SUMS
)

%check
(
    cd %{buildroot}%{rescue_data}
    sha256sum -c --strict SHA256SUMS
    read -r boot_hash _ < <(sha256sum < fedora-usb-rescue.boot.img)
    jq -e --arg boot_hash "$boot_hash" '
       .layout == "fedora-standalone-usb-rescue-v1" and
       .kernel.architecture == "aarch64" and .kernel.kernel_release == "7.3.7-16-unstable" and
       .boot.boot_sha256 == $boot_hash and .boot.boot_bytes == 100663296 and
       .boot.external_ramdisk_bytes == 0 and .boot.initramfs_sha256 == .initramfs_sha256
    ' rescue-image.json >/dev/null
)

%files
%{rescue_data}/
