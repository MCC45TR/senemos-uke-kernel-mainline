# Fedora Rawhide AArch64 kernel RPM

`release-plan.json` identifies the signed parent. `inputs/SHA256SUMS` pins
the release inputs. The worker applies `inputs/parent.patch`, compares the
result with the checked-in spec and preserves the published archive names
and RPM identities.

The 7.3.5-46 recipe uses 7.3.5-45 from COPR build 11372229 and supplies three
additional source archives. See the [build guide](../../../docs/development/building.md)
for source verification and COPR entry points.

## Linux 7.3.8 cumulative driver layers

For the unsplit parent spec ending at Source651, use a fresh private
staging directory with a verified copy of the parent inputs. In the
following example `here` points to this directory in the checkout,
`parent` is the input spec and `sources` is the staging SOURCES directory.
The outputs must be new. Run the transforms in order.

```bash
bash "$here/include-wlan-pno.sh" "$parent" "$sources" wlan.spec
bash "$here/include-fastrpc-controllers.sh" wlan.spec "$sources" controllers.spec
bash "$here/include-compressed-geometry.sh" controllers.spec "$sources" audio.spec
bash "$here/include-oss-runtime.sh" audio.spec "$sources" group.spec
```

This stages Sources652–655. Keep the boot recipe and its paired lock
together. Apply the [deployment controls](deploy-control/README.md) last
after composing the cumulative spec and setting the package revision.
A later parent that already carries these inputs needs no second insertion.

The kernel exposes the [Focus Pen pressure interface](../../../kernel/patches/platform/uke-oss-runtime-738/pen-abi.txt)
and [charge telemetry](../../../kernel/patches/platform/uke-oss-runtime-738/charge-abi.txt).
See [device checks](../../../tests/oss/README.md) for the inventory and
separate hardware tests.
