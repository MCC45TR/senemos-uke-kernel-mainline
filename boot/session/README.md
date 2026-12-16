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
