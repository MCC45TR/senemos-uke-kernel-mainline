# SPDX-License-Identifier: MIT
# This package has its own source set. Never run the top-level kernel SRPM target.
%global debug_package %{nil}
%global commit 87787e8e5db4371233e9a933ef3faf4398d7e0d6
%global upstream https://raw.githubusercontent.com/MCC45TR/senemos-uke-kernel-mainline/%{commit}

Name:           uke-android-session
Version:        0.2.0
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
bb0b5c38f394340be102618ec65396b7bc09b4560f7254f9cf91368e678f341d  frontend.cpp
acec2874f05e3ab99889fd5908fdc27bd3a45180a6109b77afb570e1e6b467f6  frontend.hpp
5e175f5524cd5edd3fefc207b5b3d14d915c6ab009c69138b5cf638309083f15  seat.hpp
f2495d43003aae8596cd83e5bb28fbc072d78b6a944f3db0b35ecce663f3e77a  supervisor.hpp
3ce6ce0727b0111994389677ee294ce65b195a48ffb0aad9c8468e26a834478a  control.hpp
acd568f600663e6207a5c91219bd82669776313251a1e3b4a7487b70d80188fb  presentation.hpp
dd7c621803eea3f7d82f0d68d865b6167902b51a26487dbc4cdc80437d660b81  frame-channel.hpp
839295c029c529b829c2330473d652c46f4fb847b3549b603346f8581c40b915  frames.hpp
7a4b53cf274271c84980771c2cf32d4b5e52c6aea8cca855870b4763ee6e5af9  views.hpp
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
* Fri Dec 18 2026 MCC45TR <MCC45TR@users.noreply.github.com> - 0.2.0-1
- Negotiate primary and secondary displays and handle primary removal.

* Wed Dec 16 2026 MCC45TR <MCC45TR@users.noreply.github.com> - 0.1.0-1
- Add the login-bound Wayland frontend for both presentation modes.
