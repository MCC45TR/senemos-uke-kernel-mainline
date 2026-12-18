# Android hosted session interfaces

These source interfaces belong to the Fedora session path. They are
not included in the native Android first stage or in the kernel RPM.

## Selecting a verified Android 17 root

Use `rom-layout.sh` on a trusted Linux build PC with avbtool, GNU awk
and reflink support. It consumes one paired set of five raw ext4 images
with SHA-256 AVB trees. Obtain a SHA-256 sums file and its independent
pin from the authorized build. The sums file uses the exact output
format of `sha256sum` for these paths, in order.

```text
system.img
system_ext.img
product.img
vendor.img
odm.img
ramdisk/init
system/bin/init
```

The build operator reviews the layout and authorizes its SHA-256 digest
and ROM ID together through the host release policy. Never take the
approval digest from the image directory, a desktop application or the
guest. An image's own AVB footer can be unsigned. The independently
authenticated layout supplies the root hashes used at runtime.

```bash
bash boot/session/rom-layout.sh "$ID" "$PAIR" "$SUMS" "$SUMS_PIN" > "$WORK/layout"
sha256sum "$WORK/layout"
c++ -std=c++20 -O2 -Wall -Wextra -Werror tests/session/rom-selection.cpp \
  -lcrypto -o "$WORK/select"
"$WORK/select" "$ID" "$PAIR" "$WORK/layout" "$APPROVED_LAYOUT_SHA256"
```

In the trusted Fedora broker, open the selected release directory once.
Construct `uke::session::rom::Source` from `rom-source.hpp` with its
directory FD, authorized ROM ID, approved digest and layout bytes.
Use `source.id()` for the window signal. The source pins all five files
and retains the verified first-stage bytes. Keep release files immutable
and serialize transitions with the data owner. Stage a new release in a
separate directory and stop the previous runtime before switching.

Call `source.root(scratch)` only in a dedicated privileged broker with
private mount propagation and a fresh empty root-owned 0700 directory
on a trusted path. The broker needs procfs, devtmpfs, loop control,
device mapper, dm-verity and ext4. It returns a detached read-only
recursive mount FD after checking the second init through dm-verity.
Only verified reads are exposed. A later integrity error must end the
session. Discard the namespace and all descriptors on failure. Keep
raw devices, image FDs and broker privileges outside the Android guest.

For the PenguinOS 17 factory bootstrap profile, call
`rom::bootstrapRoot(source, scratch)` from `rom-apex.hpp`. This wraps
`source.root(scratch)` and requires five additional loop devices in the
broker. The factory packages for runtime, i18n, tzdata, virt and the
vendor DRM composer come from the selected release's verified system
and vendor filesystems. Each must have a stored ext4 payload as its
first ZIP entry at offset 4096. Only the supported factory manifest
fields are accepted. The enclosing partition's dm-verity mapping
authenticates reads. Do not use this path for data updates or external
packages.

The result includes read-only active and versioned mounts under
`/bootstrap-apex` and an inventory for Android linkerconfig. A compatible
hosted init must preserve this subtree when setting up mount namespaces.
The generated system/core patch checks it before Android recursively
binds it to `/apex` in the bootstrap namespace. Standalone init creates
its own tmpfs there. The factory set covers early startup
only. Later APEX activation, including compressed modules, requires a
separate post-data view.

Use `rom-guest.hpp` in a dedicated single-threaded broker. Pass the
detached tree, the login's allocated user and group ranges and a trusted
bootstrap callback to `Guest::start`. Before cloning a namespace, this
requires a successful host policy check as described below. The isolated
namespace tests exercise the lower layer separately. Guest ID zero maps to the login.
Provision exclusive subordinate ranges large enough for every Android
profile. Keep the guest object alive and monitor its pidfd. A successful
return confirms the mapping handshake and completion of both policy
responses. Service and UI readiness must be checked separately.
Call `stop()` to terminate
and reap the namespace before releasing the profile.

In the bootstrap child prepare the four boot files described below before
calling `rom::enterRoot(tree, staging)`. Supply a fresh empty 0700 directory
on a trusted broker path. The kernel must support recursive mount ID
mapping and `OPEN_TREE_NAMESPACE`. The new namespace is rooted at the
Android tree, including after Android changes mount namespaces. It has
private Binder devices, a PID-only read-only procfs and temporary staging
mounts. The hosted mount watcher reads `/proc/self/mounts`.

Call `rom::sealForExec(true)` immediately before exec with an explicit
environment. It replaces standard streams with the guest null device and
retains the four prepared descriptors and the policy channel. Any error must terminate the
child. Require the hosted init contract, compatible service policy,
profile ownership and rollback eligibility separately before execution.
Keep standalone ROMs out of Fedora sessions.

For a diskless ARM64 test, use the Senemos output with signed dm-verity
and 9p modules, the matching Fedora ARM64 sysroot with libcrypto.so.4,
an ARM64 C++ compiler configured for that sysroot, and QEMU with virtio
9p support. The test exports only disposable read-only copies. It uses
the selected kernel. By default it exercises the root switch with four
temporary endpoints without executing the ROM. Omit `--penguin-gapps`
for other profiles.

```bash
"$ARM64_CXX" -std=c++20 -O2 -Wall -Wextra -Werror tests/session/rom-vm.cpp \
  -lcrypto -o "$WORK/rom-vm"
bash tests/session/rom-vm.sh --penguin-gapps "$ID" "$PAIR" "$WORK/layout" \
  "$APPROVED_LAYOUT_SHA256" "$SENEMOS_OUTPUT" "$GEN_INIT_CPIO" \
  "$WORK/rom-vm" "$ARM64_SYSROOT"
```

For a trusted standalone PenguinOS test image only, insert
`--second-stage` before the other options. This diagnostic runs the
verified second init directly as PID 1 inside the diskless VM. It skips
first-stage and SELinux setup, aliases the private mount list for the
standalone binary and collects a bounded log through a private FIFO.
It checks for property socket creation and early-init actions. Later
service failure or guest shutdown may follow those markers. This test
cannot certify boot completion, policy enforcement or a usable desktop.

Use `--bootstrap` in place of `--second-stage` for the factory bootstrap
test. It requires host debugfs. Inside the VM it runs the ROM's
`linkerconfig` and checks the generated system, vendor and product paths.
The ROM's `linker64 --list` must resolve the Binder and Bionic libraries
for servicemanager. It also rejects a changed runtime APEX on a disposable
copy before the guest starts. This mode does not launch Android init.

To exercise the first-stage checks and mount functions from the patched
PenguinOS tree in the same diskless VM, build the Bionic test for ARM64
with the bootstrap interpreter. Set `ANDROID_SELINUX_SO` to the matching
ARM64 system libselinux.so. Use a new output directory and keep generated
sources local.

```sh
bash tests/session/init-apex.sh "$ANDROID_BUILD_TOP/.repo/projects" "$WORK/mount-source"
"$ANDROID_CXX" -std=c++20 -O2 -fno-exceptions -fno-rtti -nostdlib++ \
  -Wl,--dynamic-linker=/system/bin/bootstrap/linker64 \
  -I"$WORK/mount-source/core/init" tests/session/init-apex.cpp \
  "@$WORK/mount-source/observer.rsp" "$ANDROID_LIB64/libc++.so" "$ANDROID_LIB64/liblog.so" \
  "$ANDROID_SELINUX_SO" -o "$WORK/init-apex"
bash tests/session/rom-vm.sh --init-mounts "$WORK/init-apex" --bootstrap \
  "$ID" "$PAIR" "$WORK/layout" "$APPROVED_LAYOUT_SHA256" \
  "$SENEMOS_OUTPUT" "$GEN_INIT_CPIO" "$WORK/rom-vm" "$ARM64_SYSROOT"
```

This test runs the extracted mount functions and hooks as PID 1 with
test implementations of logging, Android properties and utility wrappers.
It selects the two-namespace configuration and uses the ROM's linkerconfig.
The mount test checks Binder aliases, device isolation and PTY allocation.
Set ANDROID_LIB64 to the matching system/lib64 directory. The response
file selects the pinned platform headers and the patched PenguinOS
BinderObserverConfig translation unit. Each guest gets a new random
UUID in a read-only bind mount at `/dev/uke-boot-id`. The test verifies
the observer's three sampling tokens before and after exec and rejects
pre-existing entries. The guest cannot see the host's procfs boot ID.
This test links the observer directly and does not replace libbinder.so
in the supplied system image.
A separate PID 1 must reject the policy-free VM before launching services.
This cannot establish a successful enforcing transition, apexd startup or
a complete Android boot.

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

### Session ownership

For a local Qt 6 session owner, use `uke::session::Launcher` from
`launcher.hpp` on the application's main thread. Link Qt Core and
DBus and generate the meta-object code for `seat.hpp`. Start after
the chosen ROM and an authorized endpoint receiver are ready. Keep
the launcher alive and the event loop running for the entire session.

```cpp
uke::session::Launcher presentation;
auto endpoint = presentation.start(uke::session::Launcher::Mode::windows);
```

Use `Mode::outputs` for a login session. Both forms require a local
unlocked Wayland login, a named Wayland display and the installed
`/usr/libexec/uke-android-session`. The owner creates an anonymous
socket pair and launches the fixed executable without a shell. It
retains a local shutdown handle and returns the Android endpoint in
an owning file descriptor. Transfer a duplicate of `endpoint.value`
only to the authorized ROM owner, then call `endpoint.reset()`.
Call `presentation.stop()` if the transfer fails or the profile is
revoked. A stopped launcher cannot be reused. `running()` reports
process state only. The host must still authenticate the ROM, enforce
one active profile, arrange the namespace and deliver the endpoint.

The Fedora frontend accepts one of two invocations from the trusted
session owner. Start it directly inside the authenticated user's local
Wayland login, with the private connected Unix seqpacket endpoint on
descriptor 3. Use `uke-android-session --outputs` for independent
full-screen surfaces or `uke-android-session --windows` for individual
application windows. Only pass endpoints for a ROM that implements
contact authorization. Close all other copies after launch.

The frontend resolves its own PID through login1 on the system bus.
It requires an active, unlocked Wayland user session on a local seat
with the same UID. A service outside the login scope may have no
session and will be refused. The frontend drops its views and channels
on lock, seat loss, suspend, shutdown, logout or loss of login1. Start
a new instance after reauthorization. The login1 checks do not unlock
an Android profile. The ROM owner remains responsible for revoking
guest privileges and stopping its producers independently.

This executable is one part of the session. It does not select a ROM,
start a compositor or create a display manager entry. For the isolated
PC check use `tests/session/seat-live.sh` with Qt 6 Gui, Widgets and D-Bus
development files, dbus-daemon, dbus-run-session, Bubblewrap and KWin
Wayland. A private login1 fixture and mount namespace supply the
system bus and executable paths. The test runs the frontend as a
separate process. With the graphics fixture prepared below, use
`bash tests/session/seat-live.sh --canvas "$NEW_GRAPHICS_DIR"`
to connect an independent ARM64 ART process and check both output
and window modes on lock. Task placement and login events are simulated.
On a PC with subordinate UID and GID ranges, set `UKE_TEST_SUBIDS=1`
to also check mapped Android system credentials using util-linux unshare.

After authenticating an unlocked seat and its Android profile, create a
private Unix `SOCK_SEQPACKET | SOCK_CLOEXEC` socket pair per session. Hand
one endpoint to `uke::session::Supervisor` in `supervisor.hpp` on the Qt
Wayland GUI thread and the other to the trusted ROM owner. Close all
extra copies. Keep this channel out of applications and use a fresh
pair after a lock or user switch. These classes depend on the enclosing
session manager for authentication, namespace setup and endpoint delivery.

* For application windows, select `Supervisor::Mode::windows`. Construct
  `HostedSession` with the Android endpoint, the current user's context,
  a dedicated Handler and a trusted ROM task owner. Call `launch()` with
  a fresh local launcher selection. Keep the returned request number
  separate from the actual Android task ID. The Fedora side receives
  the request number and offers a per-view socket. The Android component
  and user identity remain on the Android side.
* The owner uses `onLaunchRequested()` to associate a request with an
  Android display. On an authoritative task placement observation, call
  `placed()` with the request, task ID, display ID, user and base component.
  Stop the route with `removed()` when placement changes, the task exits
  or the user grants removal in response to `onCloseRequested()`.
  Discard pending state in `onRemoved()` and all state in `onEnded()`.
  The supervisor rejects early frame data, removes unbound views after
  15 seconds and withholds input until the binding is active.
* For a dedicated login, select `Supervisor::Mode::outputs`. Construct
  `HostedOutputs` on the trusted compositor's output thread with the
  Android endpoint and a separate, readable local wake descriptor.
  The object takes ownership of the endpoint on success. Keep the
  wake descriptor open until the session closes. This mode rejects
  application window requests and binds each output with task zero.
  With frontend 0.2.0 or later, HostedOutputs requests explicit roles.
  Route Android's default display to the output marked `primary` and
  assign independent displays to other outputs. Arrival order and view
  numbers are unrelated to Android display IDs. A primary change retires
  affected views before their replacements. Older clients using the
  original outputs handshake keep receiving unlabelled offers.

Call `next()` on that same thread. It sleeps until a socket or the
local wake source changes. The ROM must provide its own compositor
integration and seat authorization. Keep protected layers out of these
buffers during composition. Never use this path for a protected display.

* On CONFIGURE, allocate or resize the compositor output using the
  supplied dimensions, DPI and refresh rate. Call `attach(output)` once
  after reserving a new output. Keep only the newest Output object for
  a view, even when the dimensions stay the same.
* On CONFIGURE, READY or local damage, check `ready(output)`. Call
  `submit(output, publicRgba, rowStride)` with a direct public RGBA
  buffer only when the current revision has damage. The method copies
  synchronously. A false result means to wait for another event.
  One frame per output can await release. READY permits another frame
  and does not imply physical presentation.
* On WAKE, drain the local source and process revocation before damage.
  Wake this thread immediately on lock, logout, profile change or
  authorization loss. Close the session and discard outstanding frames.
* On RETIRE, release that view. On END or failure, release all outputs.
  Always use try-with-resources for `HostedOutputs`. A new login needs
  fresh descriptors.

The supervisor accepts up to 16 simultaneous routes. Its input callback
receives the view, the confirmed task ID (zero for a display) and a
pointer sample. The window field in the view is the local request ID.
Queue changes outside callbacks. Call `revoke()` before a seat change,
lock or logout and `HostedSession.close()` from the Android handler on
loss of authorization. Do not reuse the supervisor after termination.

### Hosted Android 17 WM Shell

Use the optional `Android.bp` inputs only in the hosted product. Add
`:uke_hosted_shell_sources` to the existing `WindowManager-Shell`
sources and `libuke_frames` to the 64-bit SystemUI JNI libraries.
Keep the native method names on `org.senemos.session.FrameStream` and
`SessionLink` through optimization. Compile against the ROM's platform
APIs and check its Shell listener signatures. The standalone public SDK
build excludes this adapter. Never include the PC test source tree.

For PenguinOS, generate the five patches from the synchronized Git projects
on the PC. Use a separate hosted checkout with clean component trees.
Check and apply each patch in its own repository. Keep the standalone
product unchanged.

```sh
bash boot/session/penguin-shell.sh "$ANDROID_BUILD_TOP/.repo/projects" "$NEW_PATCH_DIR"
(cd "$NEW_PATCH_DIR" && sha256sum -c SHA256SUMS)
git -C "$ANDROID_BUILD_TOP/external/selinux" apply --check "$NEW_PATCH_DIR/external-selinux.patch"
git -C "$ANDROID_BUILD_TOP/frameworks/native" apply --check "$NEW_PATCH_DIR/frameworks-native.patch"
git -C "$ANDROID_BUILD_TOP/system/core" apply --check "$NEW_PATCH_DIR/system-core.patch"
git -C "$ANDROID_BUILD_TOP/frameworks/base" apply --check "$NEW_PATCH_DIR/frameworks-base.patch"
git -C "$ANDROID_BUILD_TOP/packages/apps/PenguinSystemUI" apply --check "$NEW_PATCH_DIR/penguin-systemui.patch"
```

Use absolute paths. Repeat the five Git commands without `--check` to
apply. The generator verifies nineteen input file digests and refuses to
replace an existing destination. Recheck the platform APIs and affected
build targets before updating the digests. The Shell patch adds the
adapter to the production source group and tracks registration of the
existing organizer. The hosted framework patch also modifies the parent
branch of nativeForkSystemServer in libandroid_runtime. It attempts one
nonblocking registration after the existing child death check. Failure
leaves Android startup intact and window authorization unavailable.
SystemServer registers HostedWindowManager with LocalServices. No
display worker starts at boot.
The app patch keeps the existing JNI library and adds the frame library,
internal app picker, private bound service, English and Turkish titles
and optimizer rules to PenguinSystemUI.

### Preserving the boot sockets across first-stage init

The hosted system/core patch selects the private path before mounting
any physical filesystems or loading modules. The broker supplies the
verified root, private Binder devices, four standard character devices,
PID-only procfs and mount staging. The hosted first stage checks the
user and group maps, isolation flags, device inventory and Binder ABI.
It creates a private devpts instance and the socket directory under the
existing `/dev`. Never execute the physical device's init against
Fedora's live devices.

1. After `signal.prepareZygote()`, take the private directory containing
   `signal.path()`. In the owning login, call
   `uke::session::hosted::BootFiles::pin` from `boot-files.hpp` on an
   instance with this absolute directory path. Keep the instance alive
   through creation of the bootstrap child.
2. Reserve descriptors 48 through 51 in that child. Call
   `exportToChild()` before the bootstrap exec. These slots must be
   unused. The inherited O_PATH references identify, in order, the
   Zygote listener, readiness listener, empty request file and window
   listener. All four must refer to distinct inodes. Reserve descriptor
   52 for the policy channel installed by `Guest::start` before invoking
   the callback. Preserve it through the first stage and SELinux setup.
3. Inside the isolated user and mount namespaces, run
   `uke::session::hosted::prepareBootFiles(directory)` as PID 1 before
   detaching the old root. This reopens the sources in the new mount
   namespace, checks them against the original inodes and replaces the
   references with detached, read-only, nosuid, nodev, noexec mounts.
4. Remove all access to the host root and unrelated descriptors before
   executing the authenticated hosted first stage with the sole argument
   `--uke-hosted`. Preserve the four slots across that exec. The hook
   verifies all mounts, attaches them under `/dev/uke-host`, closes the
   slots and finally grants traversal to Android group 1000. Failure
   exits the hosted first stage with status 125. Discard the namespace
   on any failed step. Keep the request and window mounts for the
   lifetime of the selected ROM.

The hosted first stage also publishes the identities of the read-only
factory mounts and inventory across exec. The second stage consumes this
value before mounting the extra filesystems. It requires the isolated
PID 1, no-new-privileges flag, private endpoint directory and two mount
namespaces. After Android switches back to the bootstrap namespace,
both paths must still identify the original mounts. A missing or
inconsistent handoff terminates the hosted path. The marker does not
authorize a ROM or replace the platform policy.

The hosted SELinux stage rechecks the published view and Binder devices.
It requires an existing enforcing policy with distinct executable
transitions and entrypoint permissions for apexd and servicemanager.
The checks include the restrictions imposed by no-new-privileges and
nosuid. The hosted branch never loads policy or changes enforcement.
Missing policy query support or a refused transition stops startup with
status 125. The dedicated helper answers only the bootstrap queries.
Keep the runtime disabled until an enforcing host integration is available.

`rom::enterRoot` creates a read-only tmpfs over the guest's empty
`/sys`. Under `/sys/fs/selinux` it attaches individual read-only clones
of `enforce`, `status`, `mls`, `deny_unknown` and the class directory.
These mounts are nosuid, nodev and noexec. The SELinux setup process
checks the view before setting libselinux's mount path for that exec.
It can read enforcement and resolve classes. The view excludes the
host control files and both read-write query nodes. Never expose the
host selinuxfs root. Second-stage init must recheck the view and set
the library path again before processing service definitions.

The single-session Fedora profile pins init to
`system_u:system_r:uke_android_init_t:s0` and requires the dedicated
executable and service labels in `hosted.cil`. Each service needs access
to the file descriptor used to map its executable across the transition.
Close unrelated descriptors before exec.

The host broker checks the owner, mode and SELinux label of
`/usr/libexec/uke-android-policy-query` and runs that inode with
no-new-privileges and an empty environment. Its dedicated `uke_android_query_t` domain
queries the live kernel for a fixed set of transitions, required
permissions and prohibited access. Only the selinuxfs `access` and
`create` transactions need read-write opens. The helper checks the
enforcement state and policy generation across the queries.

In `--bootstrap` mode the helper creates an anonymous Unix seqpacket
pair after preflight and passes one endpoint to the broker. The broker
and init verify its SELinux peer label. SELinux setup and second-stage
init each issue one ordered request with a fresh nonce and a snapshot
of the kernel status. The helper repeats its fixed queries and returns
the two kernel-computed contexts only if all checks pass. It accepts
no caller-selected paths, labels or permissions. Second-stage init
closes descriptor 52 before starting services. The service lookup
requires a matching executable path, label, current init domain and
unchanged policy. Explicit service context overrides are refused in
hosted mode. Other Android services still need policy integration.

The offline combined policy appends the Android `service_manager` class
after the Fedora classes. Preserve their existing order. PolicyQuery checks
exactly two permissions on `uke_android_manager_service_t`. Only the
servicemanager domain can add this record and only the Android init domain
can find it. The service context in the pinned ROM maps `manager` alone to
`u:object_r:service_manager_service:s0`. Recheck that mapping on ROM changes.
Extra rights and a missing registration permission must fail admission.

Immediately before executing servicemanager, the init child sends the
approved status generation over a private seqpacket pair and closes the
sender. The receiver survives exec. The read and write permissions match
the socket's open mode during kernel revalidation. The hosted libselinux
constructor checks the peer SID, PID, parent and status, closes the
descriptor and removes its environment entry. The two service decisions
require an exact source, target and operation and the same enforcing
policy generation on every use. A policy change requires a fresh session.
No service receives the host query interface.

The fragment supplies no production launcher transition, file labelling,
device access or general Android SELinux interface. The helper is a development
input and is absent from the session RPM. Do not install the fragment
or relabel the original Android filesystem.

On a development PC, supply a private copy of a Fedora targeted version
35 binary policy. The test uses checkpolicy and secilc with MLS enabled.
The optional diskless ARM64 VM loads a separate fixture policy into the
test kernel and runs static probes under the expected process labels.
It exercises the real query executable and repeats the boot with a
missing transition permission and an excess cross-service permission.
Both variants must stop before either service probe runs. The fixture
rules in `tests/session/hosted-vm.cil` apply only to that VM. The probes
check kernel transitions without starting Android services.

```sh
bash tests/session/hosted-fedora.sh "$FEDORA_POLICY"
aarch64-linux-gnu-g++ -std=c++20 -O2 -static tests/session/hosted-vm.cpp -o "$WORK/probe"
aarch64-linux-gnu-g++ -std=c++20 -O2 -static boot/session/policy-query.cpp -o "$WORK/query"
bash tests/session/hosted-fedora.sh "$FEDORA_POLICY" --vm \
  "$KERNEL/Image" "$GEN_INIT_CPIO" "$WORK/probe" "$WORK/query"
```

For the Bionic variant use the generated headers from `init-apex.sh`
above and the matching raw PenguinOS GApps system image. The test
extracts and verifies the pinned files with debugfs and SHA-256.
It runs a mapped PID 1 with the Android bootstrap linker, reads the
labels of two service files in RAM and repeats the live checks across
exec. It tests missing transport, an incomplete view, wrong order,
stale policy, disconnect and nonce reuse. The fixture uses the linker's default
library search path. Only the optional services variant executes the service files.

```sh
"$ANDROID_CXX" -std=c++20 -O2 -fno-exceptions -fno-rtti -static-libstdc++ \
  -Wl,--dynamic-linker=/system/bin/bootstrap/linker64 \
  -I"$WORK/mount-source/core/init" tests/session/hosted-bionic.cpp \
  "$ANDROID_SELINUX_SO" -o "$WORK/bionic-policy"
bash tests/session/hosted-fedora.sh "$FEDORA_POLICY" --vm \
  "$KERNEL/Image" "$GEN_INIT_CPIO" "$WORK/probe" "$WORK/query" \
  --bionic "$WORK/bionic-policy" "$PAIR/system.img"
```

For the isolated service probe, append
`--services "$ANDROID_BUILD_TOP/.repo/projects" "$NEW_PATCH_DIR/external-selinux.patch"`
to that invocation. Export ANDROID_CLANG, ANDROID_SYSROOT and ANDROID_ABI.
Use the ARM64 Android toolchain with lld, the matching sysroot and an ABI
directory with crtbegin_so.o, crtend_so.o and libclang_rt.builtins-aarch64-android.a.
The probe verifies 24 additional files and compares exported global symbols
before using the rebuilt libselinux in the RAM filesystem. The service
domains can open the read-only policy view. Unknown classes and permissions
fail closed. The VM has private Binder and proc mounts, a regular RAM log
file in place of the kernel log device and no disk or network.

The test requires servicemanager to refuse a missing or stale handoff,
reply to a Binder ping and return a strong handle for `checkService("manager")`
and null for an absent name. This early Android 17 Parcel probe operates
before the property service is available. The standard NDK client still
requires the `servicemanager.ready` property. The VM records the apexd
bootstrap wait with loop-control absent. APEX activation, a working login
and device support need separate validation. Keep the hosted runtime disabled.

Use the offline policy checker on the development PC. Supply the binary
policy, the init process context and the executable file contexts from
the same candidate. The check computes the destination domains with
libsepol and reports each required permission. It returns 0 for allowed
transitions, 1 for an incompatible policy and 2 for an evaluation error.
It never installs policy and cannot verify a live domain switch.

```sh
c++ -std=c++20 -O2 -I"$LIBSEPOL/include" tests/session/hosted-policy.cpp \
  -Wl,--gc-sections "$LIBSEPOL/src/libsepol.a" -o "$WORK/hosted-policy"
"$WORK/hosted-policy" "$POLICY" "$INIT_CONTEXT" "$APEXD_FILE_CONTEXT" \
  "$SERVICEMANAGER_FILE_CONTEXT"
```

### Passing a window endpoint into a running guest

Use `WindowLaunch` from `window-handoff.hpp` only for application
windows. Run the owner with a QApplication and Qt 6 Widgets so it can
show a local confirmation. The separate frontend still uses Qt Gui.
The trusted supervisor must select and authenticate the ROM and bind
the active login to one foreground Android profile.
Use a fresh private PID and user namespace
with the desktop UID and GID mapped to guest root. The host launcher
must remain outside the guest PID namespace.

1. Construct `WindowSignal signal(romId, {systemUid, systemGid})` for
   the hosted ROM on the Qt Wayland GUI thread. Select a stable ID from
   the authenticated host registry matching `[A-Za-z0-9][A-Za-z0-9_.-]{0,63}`.
   Supply the host UID and GID mapped to Android system (1000) by the
   supervisor. Never take IDs or labels from an incoming connection.
   Keep this object for the ROM lifetime. Its request file will appear
   read-only at `/dev/uke-host/request` after first-stage setup.
   The corresponding listener appears at `/dev/uke-host/windows`.
   Limit guest access to system_server using the enclosing directory
   and enforcing policy. Keep the host runtime directory private.
2. Before starting hosted PenguinOS, call `signal.prepareZygote()` once.
   Require a nonempty result and use the first-stage handoff above for
   `/dev/uke-host/zygote` and `/dev/uke-host/ready`. Keep the directory and both
   mounts under supervisor control. Enforcing policy must restrict the
   first socket and child pidfd transfer to the primary Zygote, and the
   second connection to system_server. File ownership alone cannot
   distinguish other guest root services.
   Obtain a trusted init pidfd at namespace creation. Call
   `signal.waitForBoot(initPidfd, onBoot)` on the Qt thread. A false
   return indicates setup failure. Otherwise keep the signal and event
   loop alive through the single `onBoot(bool ready)` callback. The
   default deadline is 180 seconds. Init exit also ends the wait.
   The owner closes and unlinks the two boot listeners at completion.
   Their inert mounts expire with the namespace. Discard the runtime
   on setup failure or a negative callback.
   Never retry against another process or fall back to a PID lookup.
3. After a positive callback, construct `WindowLaunch launch(signal)`
   for each authorization. If `launch.path()` is empty, discard this
   launch. Each signal allows one pending or active session.
   Call `launch.arm(androidUser, report)` on the same GUI thread.
   Use the selected Android user number, independent of
   the Linux UID. A false return means setup failed. Otherwise keep the
   launch object alive.
4. The local dialog names the ROM and Android user and asks permission
   for windows and pointer input during this session. Cancel is the default.
   The prompt expires after 25 seconds. Only explicit approval with the
   original login still active signals the guest. The listener then waits
   up to 15 seconds for a new connection and the exact 16-byte request
   with no descriptors. Delivery requires SO_PEERPIDFD, matching live
   pidfd identities and a fresh login check. The fixed frontend starts
   after these checks. This permission
   grants no document access.
5. Keep the mounted listener across launches. Each accepted connection
   belongs to a single attempt. A true result from `report(bool sent)`
   means the host sent one anonymous endpoint.
   Wait for the guest grant before announcing application readiness.
   Call `launch.stop()` and discard the grant on failure or revocation.
   Both a pending transfer and a running session observe login loss
   and the exit of the pinned server, even with other socket copies open.
   Discard the launch after teardown. A new launch for the same runtime
   uses the existing signal and pin but requires new permission.

The registration packet is the four bytes `UKZ1` and one SCM_RIGHTS
pidfd. The guest checks that the listener maps to root outside its PID
namespace. Fedora identifies the sender with SO_PEERPIDFD and checks the
init, Zygote and child relationship using PIDFD_GET_INFO in its own PID
namespace. The child may still have root credentials at send time.
At acceptance it must be a live process leader with the mapped Android
system UID and GID. The readiness connection must have the same kernel
process identity as that child. This registration conveys no display
authority. ROM authentication, trusted init creation and guest policy
are responsibilities of the supervisor.

For a different provider that obtains an independently authenticated
system_server pidfd, use `signal.pinServer(serverPidfd)` without calling
`prepareZygote()`. Require success before launch. For this provider
only, bind each `launch.path()` read-only at `/dev/uke-host/windows`
and unmount it after setup failure or the delivery callback.
The caller may close its original descriptor. Restarting either runtime requires a fresh
signal, private mounts and process pin.

On a PC with subordinate IDs and Qt 6 Widgets and D-Bus development
files, run `bash tests/session/zygote.sh` as a regular user. To include
the ARM64 Bionic sender, build the test with the Android NDK and supply
the prepared graphics fixture described below.

```sh
"$ANDROID_ARM64_CXX" -std=c++20 -O2 -fPIE -pie -nostdlib++ \
    tests/session/zygote-android.cpp -o "$WORK/zygote-android"
bash tests/session/zygote.sh "$QEMU_AARCH64_STATIC" "$NEW_GRAPHICS_DIR" "$WORK/zygote-android"
```

Use an API 31 or newer compiler target for pidfd_open. Prepare the
current test DEX on a filesystem with reflink support and a writable
parent directory. The test runs the mount hook in an isolated Bionic
PID 1 before starting the Zygote parent fixture.
The mapped child runs the hosted manager in ART with simulated boot
phases. This does not start the whole framework or validate device policy.

At PHASE_BOOT_COMPLETED the hosted service watches the guest-root-owned
request inode and closes a read-only handle. Only the first CLOSE_NOWRITE
callback makes a nonblocking readiness connection. No data or descriptors
are sent. This confirms that the observer can receive events. It does not
establish user unlock or SystemUI readiness. The service ignores existing
contents and waits for CLOSE_WRITE to handle an authorized request.
One worker reads a 16-byte UKW4 record with the Android user number and
a fresh serial. The handler checks the unlocked foreground user and
subscribes to lock events before connecting. It sends the record back
on the private socket, requires the same record with the endpoint in
reply and rejects a profile change during setup.
The serial correlates the two records. Authentication still requires
the private mounts, the checked peer and the trusted host supervisor.

An authorized caller already inside system_server with an owned endpoint
can use `open(profile, user, worker, lifetime, endpoint, listener)`.
Keep the handler alive through teardown. The call consumes the endpoint even if
it refuses an overlapping session. Switching users or stopping the
owning user shuts down the socket, including outstanding copies. Wait for
the ended callback before opening a replacement after a successful call.
The grant validates SystemUI's signature, service and UID, then binds
explicitly to its primary process. No public Binder endpoint is installed.
The connected callback indicates that the picker request was accepted.
Wait for the task and its first frame before showing a running application.
With a caller-supplied listener, answer confirmClose once after local
confirmation. Handle withdrawn requests by dismissing their prompts.
Removal invalidates any pending decision. Close the grant on logout,
lock or user switch. Reopening requires a fresh endpoint and authorization.
The host ROM supervisor must integrate the local authorization UI.

#### Closing an application window

Use matching UKW4 revisions on both sides. The login owner retains
the verified handoff connection for close decisions. Only the separate
presentation endpoint crosses Binder into SystemUI. Decisions use
16-byte little-endian UKD1 messages with a verb, a strictly increasing
question number and the window request number. The Android grant
retains the task identity. A new question gets its own number even
when it concerns the same window.

The Fedora owner shows one confirmation at a time. The default button,
Escape and a 25-second timeout keep the window open. A simultaneous
request for another window also keeps it open. Only an explicit Close
answer for the pending question releases the selected presentation.
Android withdraws a question when the task leaves or after 30 seconds.
Late answers cannot apply to a later window. Lock or connection loss
ends the window session and dismisses its prompt. This operation does
not force-stop an Android package.

Run `bash tests/session/penguin-shell.sh REPO_PROJECTS BPFMT [ANDROID_17_JAR]`
on the PC for patch application, reversal and Blueprint formatting.
Supply the SDK jar and put aapt2 on PATH to link the app manifest,
check the titles and exercise rejected activity and service declarations. Run
`bash tests/session/window-lock.sh` with JAVA_HOME for simulated registration.
Verify that the merged APK requests the subscription permission. The
window adapter rejects a disabled device unlock listener before registering.

With aapt2, zipalign and dexdump on PATH, run
`bash tests/session/penguin-apk.sh HOSTED_APK` on the full PenguinSystemUI
APK before any DEX stripping. It checks the picker and service declarations, merged permission, alignment,
ARM64 library, JNI exports and class definitions. Use
`--inputs BASE_APK SHELL_DEX ARM64_LIBRARY` for separate PC inputs.
Neither check validates the package signature or starts Android.

Use an Android 17 platform with both KeyguardManager lock listeners.
The trusted Shell process needs SUBSCRIBE_TO_KEYGUARD_LOCKED_STATE.
Register both listeners before opening application windows. A lock
notification blocks further presentation and contacts until a new
session is created. Keep the handler running until listener removal.
Do not apply this window policy to the full-screen login. Its compositor
must display the ROM's own lock screen and suppress private layers.

On the dedicated display handler call `ShellWindows.open(context, handler,
control, organizer, shellMain, policy)` with the current user's existing
ShellTaskOrganizer and its main executor. Use the resulting HostedSession
for launcher selections. Keep both threads alive through session close
and listener removal. No second organizer or task leash is needed.

For a built-in launcher use `ShellWindows.openWithPicker` with the same
arguments in the current user's SystemUI process. This requests one
private display for the list of Android applications. The activity
requires its original local Binder object and display, stays out of
Recents and cannot be launched by other apps. The list presents the
label and package name. A selection requires a focused picker task.
The Android side checks the selected activity, UID, profile and first
install time again when the new window is ready. The host receives
rendered pixels and window requests. It cannot specify a package or
user on this channel. Closing the picker leaves other windows under
the session owner's control.

The adapter assigns a fresh Binder cookie to each launch. It checks the
initial display contents and listens for task appearance, changes and
removal. Each private display supports a single visible running task with
the selected base component, user, launch cookie and same-package top
activity. The picker additionally requires its exact top activity.
A transfer to another display, competing task, missing cookie
on a visible task or identity change retires the view. Launchers using
aliases or trampolines that change the base component need separate
qualification. Input additionally requires focus.

Shell notifications are asynchronous. The ROM must independently enforce
display isolation, protected content and input authorization. Implement
`ShellWindows.Policy.allowContact(request, task, display)` on the display
handler to authorize each contact. The adapter rechecks focus, display,
cookie and the effective UID from the original launcher selection. It
uses the Android platform's UID-targeted InputManager overload with
`WAIT_FOR_RESULT` and accepts only touchscreen or stylus events on the
assigned virtual display. The trusted SystemUI process needs the existing
`INJECT_EVENTS` permission. A refused event has no unrestricted retry.
Request local confirmation before closing a task and release outstanding
gestures on removal or session end. The adapter never finishes activities.

### Android touch and stylus events

Use the matching DEX and native library from one build. Call
`Supervisor::enableContacts()` before the first session command only
when the ROM has an authorized target. The default remains off.
Contacts use the ordered per-view frame socket. The first accepted
image of each revision enables new gestures. Packets carry view,
revision, sequence and local contact data. Android assigns the target
display. The optional host callback remains available to observe
pointer events. Avoid forwarding an event twice.

* For dedicated outputs use `attach(output, displayId, target)`.
  Reserve a separate Android display for each view. Handle CONTACT
  after synchronous delivery, then publish any damage when ready.
* For application windows implement `HostedSession.ContactOwner`.
  Check the current request, task, display, foreground user and
  permission to deliver before passing an event to the ROM input path.
  Return false on loss of authority. Never fall back to another display.
* The callback borrows a MotionEvent until it returns. Queue lifetime
  changes outside it. Cancel remaining input state at withdrawal, lock
  and logout even if the channel ends before a cancel event arrives.

The bridge accepts up to 16 fingers per view and separate pen and
eraser streams. Android uses its own uptime for events. Screen changes
invalidate old coordinates. Mouse and wheel samples still use the local
callback. System input dispatch and focus policy belong to the ROM.

### Presentation without a session supervisor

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

Include the Java sources and `android/frame-jni.cpp` from this directory
in the hosted ROM's display owner. Load the JNI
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
ARM64 C++ compiler driver targeting API 35, GNU readelf and Qt 6
Gui and Test development files. The following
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

To exercise the session control and frame classes with Android 17 ART,
use the private, immutable August 2026 Uke Evolution X raw system image,
the same compiler inputs, a static QEMU user emulator, e2fsprogs, unzip,
Bubblewrap and a new private directory on an executable filesystem.
Keep the PC toolchain environment available for preparation. Run the
Wayland checks with the normal host Qt environment.

```bash
tests/session/prepare-art.sh "$SYSTEM_IMG" "$ANDROID_CXX" "$ANDROID_JAR" \
  "$D8_JAR" "$QEMU_STATIC" "$NEW_ART_DIR"
tests/session/frames-live.sh "$NEW_ART_DIR/frames-bionic.sh" "$NEW_ART_DIR/frames-art.sh"
```

The preparer checks the system image digest, extracts selected APEX
and system files, and runs the matching linkerconfig in isolation.
The test loads the original display DEX and JNI library with a separate
test DEX and poll helper. It uses the interpreter, a disposable data
directory and a private network namespace. The test peer supplies
placement events and synthetic pixels. Android framework services,
real launcher dispatch, user authentication, the task observer and
hardware are outside this test. Keep the entire directory private.
Never include these checks, test images or runtime extracts in a ROM.

For the optional Android 17 graphics check, supply a host C++20 compiler
and the API 37 SDK. Prepare a fresh directory with the other inputs.
The first command checks that the Shell source group includes both
presentation modes and compiles it with temporary platform declarations.
It does not invoke Soong.

```bash
tests/session/shell-build.sh "$ANDROID_JAR" "$D8_JAR"
tests/session/prepare-art.sh --canvas "$SYSTEM_IMG" "$ANDROID_CXX" "$ANDROID_JAR" \
  "$D8_JAR" "$QEMU_STATIC" "$NEW_GRAPHICS_DIR"
tests/session/frames-live.sh --canvas "$NEW_GRAPHICS_DIR/frames-canvas.sh"
```

This loads selected framework JARs and registers the ROM's JNI methods
in a standalone ART process. A private read-only fixture supplies the
checked CPU ABI and Android API version fields inside a disposable user
namespace. CanvasPeer draws software bitmaps and drives HostedOutputs
through the frame bridge to virtual Wayland screens. Synthetic Qt
contacts exercise Android MotionEvent delivery, redraw and pen
cancellation on unplug. TaskWindows uses the ROM's launch options and
running task objects with a simulated Shell event source. It exercises
two concurrent windows, display migration, input and teardown. The
compile-only headers stay outside both DEX files. This test has no live
Android system services, hardware compositor, SystemUI or login manager.

To exercise the grant under an ARM64 kernel with Binder, reuse that
graphics directory in a diskless QEMU guest. On the development PC set
ARM64_CC to a static-capable cross compiler and QEMU_SYSTEM_AARCH64 to
the same emulator used for the menu tests. Use a private temporary
directory with space for the uncompressed initramfs and 4 GiB guest RAM.

```bash
source <(sed -n '/^a=\/apex/,/^done$/p' tests/session/frames-canvas.sh)
"$ARM64_CC" -static -O2 -Wall -Wextra -Werror -DBOOT_CP="\"$bc\"" \
  tests/session/window-vm.c -o "$WORK/window-init"
tests/session/window-vm.sh "$NEW_GRAPHICS_DIR" "$GEN_INIT_CPIO" \
  "$WORK/window-init" "$ARM64_IMAGE"
```

This checks an Android Message with a reply Binder and a socket descriptor,
revocation across descriptor copies and one-shot decisions. The four-argument
test uses one ART process and simulated sender UIDs.

For two-process delivery use a C++20 Android ARM64 compiler with NDK
headers and the matching PenguinOS Git projects. The runner links the
prepared system libraries and registers its own JNI methods. It belongs
only in the private test VM.

```bash
tests/session/window-binder.sh "$ANDROID_BUILD_TOP/.repo/projects" \
  "$NEW_GRAPHICS_DIR" "$ANDROID_CXX" "$WORK/window-test"
tests/session/window-vm.sh "$NEW_GRAPHICS_DIR" "$GEN_INIT_CPIO" \
  "$WORK/window-init" "$ARM64_IMAGE" "$WORK/window-test"
```

The second test starts two ART processes with different UIDs on a private
Binder driver. The system worker runs in a nested PID namespace and
receives two requests from the test init on the same listener. The
first worker exits and both channels close before the second endpoint
crosses Binder. A test context object supplies the service Messenger.
Both tests run the production manager with simulated system-service
callbacks and binding, including a user switch during setup. The binding
fixture stays in the private test DEX.
The test checks Android sender identity, descriptor transfer, the session
and frame protocols, sealed pixel contents, withdrawal, delayed replies,
confirmation, timeout and Binder death. The test supplies the task
placement, compositor and host replies. Run `seat-live.sh` without
arguments to exercise the separate Qt dialog and its full timeout.
The hosted system server, SystemUI, SELinux policy and physical display
still require separate validation.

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
identity, task export, system input dispatch and explicit GPU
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
Run `bash tests/session/documents.sh` for the PC contract.

### Selected documents in the Android picker

Use a private connected AF_UNIX stream for each approved selection.
Create `DocumentChannel` in the owning Linux user process with its
socket end, an open directory FD and up to 128 selected UTF-8 leaf
names. Close the owner's original socket after construction. The
channel opens the selected files immediately. Android reads by index
and byte offset. It cannot request directory listings or open other
Linux paths. To authorize Save a Copy in that directory, also pass
the number of new files and a cumulative byte limit. Abandoned writes
count against the byte limit. An existing name remains unchanged.

Drive `watch()` and `advance(revents)` in one serialized poll loop on
a worker thread. Handle authorization changes before socket readiness.
Call `revoke()` on any loss of access, including host lock, user change,
unmount or shutdown. Once revoked, discard the channel. Previously
delivered content and files already published remain available.

Build the optional picker provider into the existing hosted
ExternalStorageProvider. Run on the development PC with the synchronized
PenguinOS frameworks/base project and a clean hosted checkout.

```sh
bash boot/session/penguin-documents.sh "$PROJECTS" "$PATCH_DIR"
(cd "$PATCH_DIR" && sha256sum -c SHA256SUMS)
git -C "$ANDROID_BUILD_TOP/frameworks/base" apply --check "$PATCH_DIR/documents.patch"
git -C "$ANDROID_BUILD_TOP/frameworks/base" apply "$PATCH_DIR/documents.patch"
```

Use an absolute patch directory. This patch is independent of the WM
Shell integration. It includes a local system-server client in
`services.core.unboosted` and a provider in ExternalStorageProvider.
No service is published. The picker starts with no shared roots.

On a system-server worker thread, use
`com.android.server.uke.HostedDocumentGrant` with the authorized
foreground user's context and matching UserHandle. Pass a lifetime
Binder from the trusted Android session process and the other socket
end as a ParcelFileDescriptor. The constructor consumes that descriptor
even on failure. It keeps a duplicate to shut down the connection if
the provider stops responding. Never use app-provided endpoints. Each connection gets
a distinct request token and new document IDs. The provider checks the
system UID, profile and lifetime. Applications use the Android picker
and scoped read URIs. The root displays as Fedora when files are present.

Call `saveCopy(leaf, source, bytes)` for a confirmed new file. Supply
a readable parcel descriptor and exact remaining length. Reading the
duplicate advances the shared offset. Keep the original descriptor
open for the operation and close it afterwards. Verify the destination
after an ambiguous disconnect before retrying.

Close the grant from a worker thread and revoke the host channel before
switching users or locking the session. The provider also withdraws its
root on screen off, user background or owner death. A new session needs
a new attachment. A disconnected client cannot resume pending writes.

Run `bash tests/session/document-channel.sh` with a host JDK and C++20.
With aapt2 and dexdump on PATH, use
`bash tests/session/penguin-documents.sh PROJECTS BPFMT ANDROID_JAR D8_JAR`
to check patch application, grant transitions, class compilation and
manifest linking. The authenticated session launcher still needs to
supply both endpoints. Encrypted media mounting, MediaStore indexing
and native dual-boot key grants require separate integration.
