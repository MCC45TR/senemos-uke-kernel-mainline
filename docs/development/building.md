# Build the Uke kernel

The 7.3.x branch targets Fedora Rawhide AArch64. COPR builds through
`.copr/Makefile` and [the kernel RPM recipe](../../packaging/rpm/kernel/).
The worker verifies and unpacks the signed parent, checks the cumulative
delta and derives the Linux version from the upstream archive.

Build the host helpers with `make host-tools`. They require `rustc` and only
use the Rust standard library. Run the source layout check from the repository
root.

```sh
make validate
```

Run `make verify-sources` with Rust, Bash, curl, GnuPG, jq, Git, RPM and cpio to
verify the signed parent, source layout and expanded RPM ABI metadata.
`UKE_COPR_PARENT_SRPM` can point to an existing copy of the parent SRPM.
The same checksum and signature checks apply to a local copy.

COPR workers use `make -f .copr/Makefile srpm outdir=...`. The worker rejects
an RPM revision that already has a successful published build. Advance the
signed parent and release plan when preparing a new revision.

The [7.3.5-46-era checkout](https://github.com/MCC45TR/senemos-uke-kernel-mainline/tree/a7680f9fe776502c104d412ecbb94688e21a8431)
preserves the earlier preparation tools, profiles and fixtures at their
original paths. The [KVM branch](https://github.com/MCC45TR/senemos-uke-kernel-mainline/tree/7.3.5-kvm)
owns the experimental EL2 producer.

The isolated KVM branch retains its existing EL2 recipes, including the
query artifact based on Linux 7.3.1-21-kvm. Release archives are available
under [archive tags](https://github.com/MCC45TR/senemos-uke-kernel-mainline/tags).

The experimental fragments under `kernel/configs/development/` are opt-in.
Use `build/host/performance-config` to check a resolved configuration
before qualifying an experimental build. The published RPM profile uses
its signed configuration.

## Standalone Fedora rescue

The compact rescue candidate's
[normal-dependencies.spec.patch](../../packaging/rpm/kernel/candidates/rescue-compact-737/normal-dependencies.spec.patch)
places installed-system policy dependencies in the existing kernel
metapackage. Normal Linux installations select the metapackage.
Singleboot also requires it at the exact version. The rescue composer
selects the signed core RPM, its firmware and the native runtime.

Verify the signed kernel inputs with the recovery release's independently
pinned RPM hashes and project OpenPGP fingerprint. Take
`KERNEL_SOURCE_COMMIT` from the signed normal core's `source-commit` record.
The separate shared-boot overlay has its own source identity.

```sh
boot/image/verify-fedora-rescue-kernel-rpms.sh \
    CORE_RPM SOURCE_RPM RPM_TRUST_DB SIGNER_FINGERPRINT CORE_SHA256 \
    SOURCE_SHA256 KERNEL_SOURCE_COMMIT VERIFIED_KERNEL_INPUTS
```

The standalone rescue producer uses the native Fedora rescue entry tree
from the Builder and its pinned `SHA256SUMS` digest. The runtime inventory
lists SHA-256 values and canonical paths relative to the Fedora runtime
root. Supply `lpdump`, util-linux `switch_root`, the loading interpreter and
shared libraries from verified Fedora payloads for the producer's ARM64
target.

```sh
boot/image/build-fedora-rescue-payload.sh \
    KERNEL_TREE DEDICATED_BUILD_OUTPUT VERIFIED_KERNEL_INPUTS KERNEL_INPUTS_SHA256 \
    ENTRY_TREE ENTRY_SHA256 FEDORA_RUNTIME_ROOT RUNTIME_INVENTORY RUNTIME_SHA256 \
    SOURCE_DATE_EPOCH JOBS APPLIED_SOURCE_SHA256 NEW_OUTPUT
```

Record `APPLIED_SOURCE_SHA256` in the trusted COPR producer with
`bash boot/image/hash-applied-linux-tree.sh KERNEL_TREE` after all overlays
from the verified source RPM are applied. Use the digest from that
producer receipt for the rescue build and pin the verified input tree's
`kernel-inputs.json` digest. Supply an empty, dedicated build output
directory to prepare the signed config, kernel release and native CPIO
generator in the build worker.

At the end of the RPM recipe's source overlay chain, the shared boot
wrapper can run a dedicated rescue producer with the final Android
device-mapper and PID 1 patches applied.

```sh
bash packaging/rpm/kernel/with-unified-boot-proof.sh \
    NATIVE_PAYLOAD_BUILDER KERNEL_TREE --with-applied-source COMMAND [ARGS...]
```

The wrapper calls the executable as `COMMAND KERNEL_TREE [ARGS...]` and
reverses its patches when the command exits. Run it in the active RPM
source overlay chain using the verified boot capsule. Keep the command's
temporary files and build outputs outside `KERNEL_TREE` and leave the
applied source files intact. The command can record the source digest and
invoke the rescue payload producer within the same call.

The standalone RPM worker can derive its build command from the verified
normal source RPM. Pass `--with-source-build-inputs` to the RPM input
verifier to stage the verified source members and spec under
`VERIFIED_KERNEL_INPUTS/source-build`. This option can be used together
with `--with-removable-module-inputs`. Use `source-build` as the RPM top
directory for native preparation and expand the retained spec with the
same AArch64 RPM macros. The renderer keeps the source overlay chain and
replaces its final shared boot invocation.

```sh
packaging/rpm/kernel/render-standalone-rescue-build.sh \
    EXPANDED_SIGNED_KERNEL_SPEC NEW_BUILD_SCRIPT
```

Run the generated script inside the native RPM build environment, from
the prepared Linux source directory. Pass the trusted rescue source
capsule, then the producer executable and its arguments. The capsule
contains the rescue source entry, the shared boot wrapper and the three
patches in their repository paths. The entry compares all three patches
with the normal capsule before invoking the producer.

The producer refuses changed config or a different kernel release. A prior
prepared output directory with the same signed inputs is also accepted.
If initial preparation is interrupted, use a new empty build directory.
The output contains the raw Image, its System.map and embedded config, and
the input and Image digests for the signing producer.

The individual composition and link commands are also available.

```sh
bash boot/initramfs/dracut/unified/build-fedora-rescue-cpio.sh \
    ENTRY_TREE ENTRY_SHA256 FEDORA_RUNTIME_ROOT RUNTIME_INVENTORY RUNTIME_SHA256 \
    KERNEL_TREE MODULE_ROOT MODULE_INVENTORY CERTIFICATE RELEASE KERNEL_SOURCE \
    GEN_INIT_CPIO NEW_CPIO_GZIP SOURCE_DATE_EPOCH

boot/image/link-fedora-rescue-image.sh \
    KERNEL_TREE DEDICATED_BUILD_OUTPUT NEW_CPIO_GZIP CPIO_SHA256 JOBS NEW_IMAGE \
    --signed-module-certificate CERTIFICATE_DER CERTIFICATE_SHA256
```

The ARM64 link job uses a dedicated prepared output directory with the exact
kernel release and configuration from the supplied modules. A later job can
link just the Image using the independently pinned DER certificate from the
same signed kernel RPM. A producer using its existing signing inputs can
omit the certificate option. The script reads the archive and certificate
back from the Image and compares its embedded config before publication.
Its embedded archive starts `/init`.
Use the approved boot wrapper, signing and package producer for the target
recovery route before delivery.

For a Fedora root on USB, verify the kernel RPM inputs with the optional
`--with-removable-module-inputs` flag. Build the enrolled entry with
`build-fedora-rescue-entry.sh --fedora-usb-rescue` from the Builder.
Pass `--fedora-usb-rescue` as the final argument to
`build-fedora-rescue-payload.sh` or its individual CPIO composition script.
The composer requires the matching transport entry and includes the
verified USB host module closure. The payload producer records
`fedora-standalone-usb-rescue-v1` in `rescue-image.json`.
For this profile the producer supplies `fedora-usb-rescue.boot.img`
as a kernel-only Uke boot v4 container for the signing step, using
the codec from the verified core RPM. It reads
the Image and the embedded archive back from the container and includes
the container digest in the receipt and `SHA256SUMS`. The configured
recovery signing and fitted entry checks still apply.
Pass the same final flag to a separate USB rescue link invocation.
That link enables immediate framebuffer console binding for the
operator prompt.

Before signing or copying the USB carrier, check the pair on the host
with the trusted Builder enrollment verifier:

```sh
boot/image/verify-fedora-usb-rescue-bundle.sh \
    RESCUE_OUTPUT RECEIPT_SHA256 RAW_USB_CARRIER ENROLLMENT_VERIFIER \
    SIGNER_SPKI_SHA256 COHORT_ID
```

Take the receipt digest from the authenticated kernel producer and
the signer and cohort pins from the approved enrollment. The verifier
reads the enrollment from the actual boot container, checks its signature
and hashes the full raw carrier. Its report identifies the checked files
for the recovery handoff.
