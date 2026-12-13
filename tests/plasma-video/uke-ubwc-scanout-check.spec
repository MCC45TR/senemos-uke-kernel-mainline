Name:           uke-ubwc-scanout-check
Version:        0.1
Release:        6%{?dist}
Summary:        Uke display DMA-BUF scanout diagnostics
License:        MIT
Source0:        uke-ubwc-scanout-check.cpp
Source1:        uke-iris-wayland-scanout-check.cpp
BuildRequires:  gcc
BuildRequires:  gcc-c++
BuildRequires:  pkgconfig
BuildRequires:  wayland-devel
BuildRequires:  pkgconfig(egl)
BuildRequires:  pkgconfig(gbm)
BuildRequires:  pkgconfig(glesv2)
BuildRequires:  pkgconfig(libdrm)
BuildRequires:  pkgconfig(gstreamer-allocators-1.0)
BuildRequires:  pkgconfig(gstreamer-app-1.0)
BuildRequires:  pkgconfig(gstreamer-video-1.0) >= 1.24
BuildRequires:  pkgconfig(wayland-client)
BuildRequires:  pkgconfig(wayland-protocols)

%description
Exercise Adreno UBWC import and Iris DMA-BUF presentation through native
Wayland. The diagnostics do not take DRM master or perform a modeset.

%prep
cp %{SOURCE0} %{SOURCE1} .

%build
%{__cxx} %{optflags} -std=c++17 -Wall -Wextra -Werror uke-ubwc-scanout-check.cpp \
    $(pkg-config --cflags --libs egl gbm glesv2 libdrm) %{build_ldflags} -o uke-ubwc-scanout-check

protocols=$(pkg-config --variable=pkgdatadir wayland-protocols)
generate_protocol() {
    name=$1
    shift
    for path; do
        if test -f "$protocols/$path"; then
            wayland-scanner client-header "$protocols/$path" "$name.h"
            wayland-scanner private-code "$protocols/$path" "$name.c"
            %{__cc} %{optflags} $(pkg-config --cflags wayland-client) -c "$name.c" -o "$name.o"
            return
        fi
    done
    printf 'Missing Wayland protocol: %%s\n' "$name" >&2
    return 1
}
generate_protocol xdg-shell stable/xdg-shell/xdg-shell.xml
generate_protocol viewporter stable/viewporter/viewporter.xml
generate_protocol presentation-time stable/presentation-time/presentation-time.xml
generate_protocol linux-dmabuf-v1 stable/linux-dmabuf/linux-dmabuf-v1.xml unstable/linux-dmabuf/linux-dmabuf-unstable-v1.xml
generate_protocol color-management-v1 stable/color-management/color-management-v1.xml staging/color-management/color-management-v1.xml
generate_protocol color-representation-v1 stable/color-representation/color-representation-v1.xml staging/color-representation/color-representation-v1.xml

%{__cxx} %{optflags} -std=c++20 -Wall -Wextra -Werror uke-iris-wayland-scanout-check.cpp \
    xdg-shell.o viewporter.o presentation-time.o linux-dmabuf-v1.o color-management-v1.o color-representation-v1.o \
    $(pkg-config --cflags --libs libdrm gstreamer-allocators-1.0 gstreamer-app-1.0 gstreamer-video-1.0 wayland-client) \
    %{build_ldflags} -o uke-iris-wayland-scanout-check

%install
install -D -m 0755 uke-ubwc-scanout-check %{buildroot}%{_libexecdir}/uke-ubwc-scanout-check
install -D -m 0755 uke-iris-wayland-scanout-check %{buildroot}%{_libexecdir}/uke-iris-wayland-scanout-check

%check
status=0
./uke-ubwc-scanout-check > /dev/null 2>&1 || status=$?
test "$status" = 1
status=0
./uke-iris-wayland-scanout-check > /dev/null 2>&1 || status=$?
test "$status" = 64
./uke-iris-wayland-scanout-check --check-hdr-caps

%files
%{_libexecdir}/uke-ubwc-scanout-check
%{_libexecdir}/uke-iris-wayland-scanout-check
