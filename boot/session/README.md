# Android hosted session interfaces

These source interfaces belong to the Fedora session path. They are
not included in the native Android first stage or in the kernel RPM.

## Binder devices

Call `uke::session::setup_binder` once from the session's PID 1 with a
fresh private tmpfs directory for its future /dev. The supervisor must
already have established isolated user, mount, PID, network and IPC
namespaces, non-overlapping UID and GID mappings and private mount
propagation. Never pass a host directory. Discard the entire namespace
on failure. The function allocates a private Binder filesystem, validates
three distinct devices and their ABI, and creates relative device links.
The caller still owns the root switch and Android init handoff.

The guest must use the host's enforcing security policy. A successful
device probe does not authorize a service manager, a Binder transaction
or access to a host service. Do not grant general Binder permissions to
the desktop domain. The product needs dedicated service and app domains.

From the repository root on a PC with subordinate IDs, test only device
creation and teardown as a regular user:

```bash
mkdir -p build/session
c++ -std=c++20 -O2 tests/session/binder-live.cpp -o build/session/binder-live
stage=$(mktemp -d)
timeout -k 1 6 unshare --map-root-user --map-auto --mount --pid --ipc --net --uts \
  --fork --kill-child --mount-proc --propagation private \
  build/session/binder-live "$stage" --devices
rmdir "$stage"
```

For the paired IPC test, supply an x86 kernel with built-in namespaces,
Binder IPC and binderfs, and the Linux gen_init_cpio tool. This boots a
standalone initramfs without a Fedora userspace or its security policy.
It does not exercise the Android framework or establish Fedora policy
compatibility.

```bash
c++ -static -std=c++20 -O2 -DUKE_BINDER_TEST_VM tests/session/binder-live.cpp \
  -o build/session/binder-vm
bash tests/session/binder-vm.sh "$GEN_INIT_CPIO" build/session/binder-vm "$X86_KERNEL"
```

## Wayland presentation

Use `uke::session::Presentation` from `presentation.hpp` to connect
the Qt views to a hosted producer. Run one instance per unlocked user.
Call `showDisplays()` for all outputs or `showTask()` for each authorized
task. The offer callback receives a view and a borrowed Unix seqpacket
descriptor. Check the active user and task binding and pass a duplicate
only to the corresponding trusted Android display owner before returning
true. Do not retain the supervisor's copy. Returning false refuses the
stream. A lost channel requires revocation and a new view. Queue any
changes to the presentation outside callbacks. Call `clear()` before lock,
user switch or logout. Retire the producer and revoke input on disconnect.

Each socket carries configure, pixel and acknowledgement records. A
resize updates the revision on that socket. One sealed memory file
carries one tightly packed opaque RGB32 frame. The producer waits for
an acknowledgement before acquiring the next image. Acknowledgement
means that buffer may be released. It cannot prove display scanout.
This CPU path supports at most 16,777,216 pixels and 8192 pixels per
axis. Budget the source buffers, transfer file and presentation copies
for each concurrent surface.

### Android application surfaces

Include `android/FrameStream.java`, `android/HostedDisplay.java` and
`android/frame-jni.cpp` in the hosted ROM's display owner. Load the JNI
library as `libuke_frames.so` and preserve the class and native method
names when shrinking. Construct `HostedDisplay` on a dedicated Android
handler thread with the authorized endpoint as a ParcelFileDescriptor.
After construction the display owns that descriptor. Call `close()` on
the same thread before revoking the session. The listener receives the
private Android display and a teardown notification.

The adapter uses an own-content-only virtual display. A launcher can
pass a fresh, user-selected LauncherActivityInfo to `requestLaunch()`.
The entry must be enabled in the current unlocked profile and Android
must permit launch on that display. Confirm placement and task identity
with the ROM before routing input. A true result means the request was
dispatched. The adapter never retries on the default display. It does
not mirror the primary display or provide the ROM's system decorations.
Full Android login still requires the hosted primary display integration,
SystemUI, session manager and display policy.

The reader expects uncropped SDR RGBA_8888 images. Android must exclude
secure content before composition. Protected buffers, unsupported formats
and transport errors retire the stream. The public frame interface does
not authorize capturing arbitrary windows, forwarding DRM buffers or
granting cross-profile access.

### PC checks

Use a JDK 21, an API 35 or newer Android public SDK, D8, an Android
ARM64 C++ compiler driver targeting API 35 and GNU readelf. The following
commands build offline checks and exercise the Java/JNI endpoint with
synthetic images under an isolated KWin compositor.

```bash
export JAVA_HOME
tests/session/frames-build.sh "$ANDROID_CXX" "$ANDROID_JAR" "$D8_JAR" "$NEW_CHECK_DIR"
tests/session/frames-live.sh
```

For the optional Bionic check, use a fresh private directory holding
the resulting `probe` and `libuke_frames.so`, a trusted static
`qemu-aarch64-static`, and the Android runtime APEX's `bin/linker64`
and `lib64/bionic/` under `apex/com.android.runtime/`. Copy
`tests/session/frames-bionic.sh` into that directory and pass its
absolute path to `tests/session/frames-live.sh`. The wrapper runs under
Bubblewrap with a private network and no tablet storage. This checks
the ARM64 native sender separately from the host Java/JNI test. Neither
test runs an Android application or supplies SurfaceFlinger.

### Low-level views

Use `uke::session::Views` from the Qt 6 GUI thread in a trusted session
frontend. Set quitOnLastWindowClosed to false and handle logout in the
supervisor. `showDisplays()` creates an independent full-screen surface
per output. `showTask()` switches to windowed presentation and reuses the
window for an existing task. Switching presentation retires all routes
from the previous mode. The Android producer retains task ownership.

Each configure callback supplies a surface ID, revision, optional task
ID, compositor output name, pixel extent, scale and refresh rate.
Return the complete descriptor with a public RGB32 image to `submit()`.
Drop frames on refusal and request a new frame when the route is ready.
On retire, stop producing frames for that ID. A close request must go
to the task owner before calling `removeTask()`. Queue these changes
outside the callback. Call `clear()` on revocation and before logout.

This is a CPU copy path for public frames. It cannot display protected
content. The producer must exclude it before exporting any pixels.
Compositor names are local to the session. Persistent connector
identity, task export, Android input delivery and explicit GPU
synchronization remain separate integration work.

Run `bash tests/session/wayland-live.sh` on a PC with Qt 6 development
files, KWin Wayland, kscreen-doctor and dbus-run-session. It creates
an isolated virtual compositor with two outputs. No Android image,
display manager registration or change to the active desktop is required.

The optional pointer callback delivers touch, pen, mouse and wheel
samples with the current view descriptor. Positions are local pixels.
Use the task or display binding from that same revision. A TouchCancel
with the original tool type terminates its gesture before a resize,
focus loss or withdrawal. Cancel any remaining guest state at retire.
The callback does not inject events into the Linux desktop. The PC
test uses Qt Test synthetic contacts and stylus samples.

## Mediated file access

`Documents` accepts an already authorized directory FD on a dedicated
user media volume. Run as the owning user in one serialized broker.
Authenticate the profile, require an unlocked volume, enforce space and
transfer limits and obtain a per-directory grant before creating it.
Use a separate grant for each approved directory. Never grant a home
directory, Android private data or a raw block device.

A read grant serves bounded ranges from one named regular file. A
create grant additionally permits a new file published without replacing
an existing entry. A name collision returns EEXIST. Ask the user for a
different name or save a conflict copy. A changed source returns ESTALE.
Discard the failed buffer. A directory sync error after publication
requires checking the destination before retrying. Use a local filesystem
with openat2, O_TMPFILE, hard-link publication and directory fsync.

Keep all handles on the broker side. Revoke the grant on lock, unmount,
user change or withdrawal. This closes active descriptors and abandons
unpublished writes. Bytes already delivered cannot be recalled.
Run `bash tests/session/documents.sh` for the PC contract. Android's
DocumentsProvider, MediaStore and key management remain separate.
