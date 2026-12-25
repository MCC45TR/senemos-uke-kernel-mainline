# Senemos Uke Kernel

Linux kernel adaptations and Fedora Rawhide AArch64 packaging for Xiaomi Pad 7
and POCO Pad X1 (`uke`, Qualcomm SM7675).

This repository contains the Uke changes and packaging for Linux. Paths under
`Documentation/`, the `COPYING` file and the build commands in the
[upstream README](../README) refer to the [full Linux source tree](https://github.com/gregkh/linux/tree/v7.4).

**Source branch** [7.4.x](https://github.com/MCC45TR/senemos-uke-kernel-mainline/tree/7.4.x)

**Development source** [7.4.0-9](../packaging/rpm/kernel/releases/7.4.0-9/README.md)

**Stable source** [7.3.9-72 on 7.3.x](https://github.com/MCC45TR/senemos-uke-kernel-mainline/tree/7.3.x)

| Path | Contents |
| --- | --- |
| [kernel/configs/](../kernel/configs/) | ARM64, board, feature and native configuration |
| [kernel/overlay/](../kernel/overlay/) | Uke sources at their Linux paths, including device trees and bindings |
| [kernel/patches/](../kernel/patches/) | Subsystem patches and ordered base and release-delta series |
| [boot/](../boot/) | Boot image and initramfs sources |
| [packaging/rpm/kernel/](../packaging/rpm/kernel/) | RPM recipe, signed parent plan and verified inputs |
| [docs/](./) | [Boot selector](architecture/boot-selector.md), [panel variants](hardware/o82-panel-variants.md) and [EL2 query](development/el2-query-actions.md) |
| [tools/](../tools/) | Build environment and release tooling |
| [tests/](../tests/) | Subsystem tests, source contracts and host fixtures |

The release uses the `senemos-uke-linux-kernel-mainline` RPM family. Match the
kernel, modules and boot payloads when updating. See the
[Uke Linux project](https://github.com/MCC45TR/uke-linux) for supported images,
recovery and hardware status.

[Architecture](architecture/source-layout.md) ·
[COPR build guide](development/building.md) ·
[Hardware and interfaces](hardware/overview.md) ·
[Release notes](../packaging/rpm/kernel/releases/7.4.0-9/README.md)

Use [GitHub Issues](https://github.com/MCC45TR/senemos-uke-kernel-mainline/issues)
for reproducible bugs and [SECURITY.md](../SECURITY.md) for security reports.

## Contributors

See [kernel contributors](https://github.com/MCC45TR/senemos-uke-kernel-mainline/graphs/contributors)
for commit history. [Codex](https://github.com/codex), OpenAI’s coding agent,
assisted with organizing kernel patches and tests by subsystem, restoring the
upstream Linux README and maintaining this guide.

## Licensing

Project scripts and documentation use the [MIT License](../LICENSE). Linux
sources and derived patches retain their original licenses and SPDX notices.
