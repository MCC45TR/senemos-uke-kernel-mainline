# Uke Linux 7.4 driver checks

Run host checks on the PC. Keep the development output separate from
installable releases.

* `check-drivers.sh TREE SOURCES` unpacks the pinned test inputs into a
  temporary directory. It exercises DP, QMP, Type-C, CAMSS, Iris and QDSP6 functions
  from the final kernel tree with host fixtures for their hardware interfaces.
* `check-host.sh TREE SOURCES` takes the patched tree and existing RPM sources.
  It checks driver digests, extracts the current functions and runs host tests.
  Q6V5 PAS, SoundWire, UCSI, GENI, CCI and DP LPCM checks use
  host stubs for external calls. Other groups use the pinned
  lifecycle fixtures in a temporary directory. Select a native compiler
  with `CC`. The compiler must support the undefined behavior sanitizer.
* `check-vm.sh DEVELOPMENT_OUTPUT` requires the cross-toolchain on PATH,
  SENEMOS_ARM64_ROOT, SENEMOS_VM_ROOT and SENEMOS_VM_FEDORA_DTB from the
  PC build environment. It boots a local image in an isolated ARM64 VM and
  loads selected modules and their dependencies. It checks module loading
  only.
* `check-device.sh RELEASE BOOT TEST` is a manual, single-boot lab check.
  Run from standard input as root on a previously identified, accepted tablet.
  Supply its exact running release and the first twelve hex digits of the
  SHA-256 of /proc/sys/kernel/random/boot_id including the newline. Check
  available resources and concurrent activity first. Never include this
  script in a kernel package or boot image.
  * `media` uses idle Iris nodes and the Adreno Vulkan driver to pass
    alternating synthetic frames through five pipelines. It checks both
    luminance and frame order, without reading a camera.
  * `interop` requires H.264 Iris decode into DMA-BUF and checks 24 EGL
    imports by the FD732 driver along with the downloaded frame order.
    It depends on the GStreamer GL upload diagnostics.
  * `ssc` observes an already active accelerometer stream.
  * `display` expects the two active test modes, host role and an authorized
    USB hub with a child. Run before and after physical attachment. Inspect
    the monitor, child device operation and audio separately.

No automatic submissions, installation, cable manipulation, camera capture,
power transitions or changes to device policy are part of these checks.
