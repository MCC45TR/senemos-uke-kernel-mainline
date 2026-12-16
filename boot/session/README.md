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
Compositor names are local to the session. An Android display adapter,
persistent connector identity, task export, Android input delivery and explicit GPU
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
