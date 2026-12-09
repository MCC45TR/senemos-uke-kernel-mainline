# Uke test module certificate

Date: 8 December 2026.

## Purpose

Kernels built with this layer also trust the public certificate
`Uke test module signing 2026` for module signatures, in addition to the
build's own signing certificate. Test modules signed with the matching private
key then load on a signature-enforcing kernel without rebuilding the kernel.

The private key is held by Shantil-K and is not part of this repository.
Only the public certificate is included.

| | |
|---|---|
| Subject | `CN = Uke test module signing 2026` |
| Key | RSA, `Digital Signature`, `CA:FALSE` |
| Valid until | 29 November 2029 |
| SHA-256 fingerprint (DER) | `62:99:27:C1:56:5A:2B:C2:71:85:CF:DD:2A:A2:F5:A3:14:95:2A:1D:1B:2B:A1:28:7F:FD:3F:10:DF:F6:DD:52` |

## Kernel variants

The Uke RPM recipe enables this certificate for kernel releases with the
`-unstable` suffix. Normal RPM builds omit it. The holder of the matching
private key can sign modules that those unstable kernels accept. Module signature
enforcement remains enabled.

## Change

`build-with-layer.sh` verifies `SHA256SUMS`, checks the certificate subject,
and requires exactly one `.incbin "certs/x509_certificate_list"` line in
`certs/system_certificates.S`. For the wrapped command it adds one
`.incbin` of `uke-test-cert.der` after that line, so the certificate joins the
built-in trusted keys. `certs/x509_certificate_list` and the build's own
signing key are unchanged. The wrapper restores the original source bytes with
a fresh timestamp so an incremental build recompiles the certificate list.
If forced termination prevents cleanup, discard the test source and outputs.

For a manual test build, use a dedicated source tree and build directory, and
invoke `build-with-layer.sh KERNEL_TREE LAYER_DIRECTORY COMMAND [ARG...]`.

## Results

Build: a Linux 7.3.7-14 test build with this certificate step succeeded
(Fedora Rawhide AArch64, COPR).

Tablet (Xiaomi Pad 7): out-of-tree test modules signed with the matching key
loaded with `CONFIG_MODULE_SIG_FORCE=y`, and the build's own modules still
loaded. POCO Pad X1 is untested.
