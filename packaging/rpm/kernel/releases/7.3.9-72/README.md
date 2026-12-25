# Linux 7.3.9-72 for Uke

The [kernel](https://copr.fedorainfracloud.org/coprs/build/11590242/)
and [deployment verifier](https://copr.fedorainfracloud.org/coprs/build/11590335/)
are the matched Stable builds for Fedora Rawhide AArch64. Both use the
existing Dev package names. The spec pins LLVM 23.1.8.

This directory contains the published recipe and the cumulative Uke
driver layer. The EVA update prepares IPCLite on a cold start and waits
for acknowledgement before handing control to CVP. The layer retains
the USB, audio, sensor, camera, display, firmware and power changes.

Use the signed source RPM for the full build inputs, including upstream
archives, public verification keys and the upstream stable patch. Check
its signature against the trusted Stable key and its digest against
`SRPM.sha256`. Run `sha256sum -c /path/to/inputs.sha256` in the directory
containing the extracted source files and spec. The deployment verifier
has its own input list. Keep boot, module and deployment packages at
the same release.
