# PenguinOS 17 for Uke with Delano GKI

This separate Android product uses the prebuilt Delano 6.1.138 GKI,
the Uke device tree, Qualcomm common sources and the PenguinOS GApps
configuration. The [shared Senemos product](../penguin/README.md) uses a
different kernel, boot chain and storage contract. Never install a standalone
OTA or fastboot package on a tablet with Fedora on userdata. A slot switch
cannot isolate the shared partitions.

## Recover the sources

Use [PenguinOS celerity](https://github.com/Project-PenguinOS/manifest/tree/0f475831881a4ecf0b451ac96fd0477c1d8fd30a)
with repo v2.75 and Git LFS. The resolved upstream.xml pins 1,113 sources.
Preserve the manifest remote URL when resolving relative project URLs.
The two local manifests in kit add the device and Qualcomm projects. Drop
the extend-project elements from uke.xml as in the shared build, and omit
device/xiaomi/uke-kernel from repo sync. Keep the original local manifest
entry on disk for the host check. Check out the separate
[Delano kernel](https://github.com/Xiaomi-Pad-7-Development/android_device_xiaomi_uke-kernel/tree/ffba8f113e3c952bca82072b740d65efd4b87f6d)
at that path. Do not sync the Lineage kernel over it.

Prefer a working copy of the preserved offline cache. It contains the
Git and LFS objects, the resolved manifest, the two local manifests and
the generated device and vendor inputs. Keep the original archive intact.
Before recreating the worktrees on a sufficiently large x86_64 build host,
run these commands from this directory.

```bash
bash check-cache.sh "$PENGUIN_ROOT" "$DELANO_KERNEL"
for check in kit/test-*; do bash "$check"; done
```

The offline check compares the manifest set to projects.lock, resolves
each local HEAD to a commit and verifies the generated files and kernel
payloads. Check the private archive's full object checksums separately.
The locks cannot replace missing third-party objects, LFS content, signing
keys, licensed files or the final ROM. Keep those outside this repository.

## Build host

Use a disposable checkout under `$HOME/uke-android/penguin`. Populate
the worktrees from the cache with repo sync in local-only mode for the
paths in projects.lock. Restore the private generated files and the
Delano kernel tree. Keep the shared product inputs in place. Copy kit to
a fresh `$HOME/uke-android/delano1218/tryNN` directory with a two-digit
run number. The host script accepts `check` and `build`. It temporarily
edits a dedicated checkout. The optional build wrapper expects an existing
bin directory with repo, a logs directory, and a start.epoch file under
delano1218 recording the actual instance start time in Unix seconds.
It assumes a 24-hour lease and the ens4 interface. Recheck those limits
and the disk, network and cost allowances before running it.

The original 18 December 2026 product inputs are in commit 4374d1a4.
The current verifier uses the final target_files images and the product
OTA location. The build target remains aospa_uke, cp2a, userdebug.
Verify the OTA, Fastboot archive and recovery together before device testing.
