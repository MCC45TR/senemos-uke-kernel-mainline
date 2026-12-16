# SPDX-License-Identifier: MIT
# This package has its own source set. Never run the top-level kernel SRPM target.
%global debug_package %{nil}
%global commit a50ea91b4d3bc2f9b06a8f05561a4a74ac7392a8
%global upstream https://raw.githubusercontent.com/MCC45TR/senemos-uke-kernel-mainline/%{commit}

Name:           uke-android-session
Version:        0.1.0
Release:        1%{?dist}
Summary:        Wayland frontend for the Uke hosted Android session
License:        MIT
URL:            https://github.com/MCC45TR/senemos-uke-kernel-mainline/tree/7.3.x-dualboot/boot/session
Source0:        %{upstream}/LICENSE
Source1:        %{upstream}/boot/session/frontend.cpp
Source2:        %{upstream}/boot/session/frontend.hpp
Source3:        %{upstream}/boot/session/seat.hpp
Source4:        %{upstream}/boot/session/supervisor.hpp
Source5:        %{upstream}/boot/session/control.hpp
Source6:        %{upstream}/boot/session/presentation.hpp
Source7:        %{upstream}/boot/session/frame-channel.hpp
Source8:        %{upstream}/boot/session/frames.hpp
Source9:        %{upstream}/boot/session/views.hpp
Source10:       %{upstream}/boot/session/contacts.hpp
ExclusiveArch:  aarch64
BuildRequires:  gcc-c++
BuildRequires:  pkgconfig(Qt6Gui)
BuildRequires:  pkgconfig(Qt6DBus)
BuildRequires:  coreutils
Requires:       qt6-qtbase-gui
Requires:       systemd

%description
Internal Wayland frontend for Android application windows and independent
full-screen displays. The session owner must provide the authorized ROM
endpoint and the local Wayland compositor. This package contains no ROM,
kernel, boot assets or display manager registration.

%prep
%setup -q -c -T
install -pm 0644 "%{SOURCE0}" LICENSE
install -pm 0644 "%{SOURCE1}" frontend.cpp
install -pm 0644 "%{SOURCE2}" frontend.hpp
install -pm 0644 "%{SOURCE3}" seat.hpp
install -pm 0644 "%{SOURCE4}" supervisor.hpp
install -pm 0644 "%{SOURCE5}" control.hpp
install -pm 0644 "%{SOURCE6}" presentation.hpp
install -pm 0644 "%{SOURCE7}" frame-channel.hpp
install -pm 0644 "%{SOURCE8}" frames.hpp
install -pm 0644 "%{SOURCE9}" views.hpp
install -pm 0644 "%{SOURCE10}" contacts.hpp
sha256sum --strict -c - <<'DIGESTS'
3261559b7f050f1691b0001544b8497469dea818a3b03136fc5cca0478b595ee  LICENSE
ff2c435c219a51ed379eabb7a434a4c7ac3d2dd61c2e9c051154de2eac1b5d6f  frontend.cpp
acec2874f05e3ab99889fd5908fdc27bd3a45180a6109b77afb570e1e6b467f6  frontend.hpp
5e175f5524cd5edd3fefc207b5b3d14d915c6ab009c69138b5cf638309083f15  seat.hpp
742b7ea2f51b43130347e20fa2c06779e01dfef52fa5c6c74c3bc659e05d298c  supervisor.hpp
19f333b99946587afa0b36ee7ed60a0c6fcc73d9454f6d87459086714aef682b  control.hpp
acd568f600663e6207a5c91219bd82669776313251a1e3b4a7487b70d80188fb  presentation.hpp
dd7c621803eea3f7d82f0d68d865b6167902b51a26487dbc4cdc80437d660b81  frame-channel.hpp
839295c029c529b829c2330473d652c46f4fb847b3549b603346f8581c40b915  frames.hpp
616a3b7e880eb3f957396c33f0c95d85bb44d2ba154402e4dd6235bb7585cbae  views.hpp
66f25f3df5e9767b872e53f6f6f8c92da6ac30503f31fe2a598c147ad915af61  contacts.hpp
DIGESTS

%build
"$(pkg-config --variable=libexecdir Qt6Core)/moc" seat.hpp -o moc_seat.cpp
%{__cxx} %{build_cxxflags} -std=c++20 -fPIC $(pkg-config --cflags Qt6DBus Qt6Gui) \
    frontend.cpp moc_seat.cpp %{build_ldflags} -o %{name} $(pkg-config --libs Qt6DBus Qt6Gui)

%install
install -Dpm 0755 %{name} %{buildroot}%{_libexecdir}/%{name}

%check
program=%{buildroot}%{_libexecdir}/%{name}
test "$("$program" --version)" = "%{name} %{version}"
for mode in --outputs --windows; do
    status=0
    "$program" "$mode" 3<&- || status=$?
    test "$status" = 77
done
status=0
"$program" --invalid || status=$?
test "$status" = 64

%files
%license LICENSE
%{_libexecdir}/%{name}

%changelog
* Wed Dec 16 2026 MCC45TR <MCC45TR@users.noreply.github.com> - 0.1.0-1
- Add the login-bound Wayland frontend for both presentation modes.
