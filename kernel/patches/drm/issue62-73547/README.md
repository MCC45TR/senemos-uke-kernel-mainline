# MSM 7.3.5-47 framebuffer test module

Issue #62 requests an exact-ABI replacement MSM module for the released
Senemos AArch64 7.3.5-47 kernel. Use the signed release SRPM, its full source
preparation, and the config and Module.symvers from the matching signed core
RPM. Apply the reported framebuffer patch and the shared GEM last-put
ownership recheck in issue62-runtime. Build the in-tree MSM target. The
build-only modpost helper supplies the released kernel symbol table without
requiring a new vmlinux; it excludes only MSM's own exports, which are
compared with the original after linking. Restore the original Kbuild file.

The build worker produces an unsigned diagnostic module. Signing with the
trusted Uke Livepatch Module Signing 2026 certificate is performed separately
on the maintainer's host after source, ELF and ABI checks. The signing key
is never a source or COPR input. Physical testing is separate from a
successful build or signature verification.

Reference issue: https://github.com/MCC45TR/senemos-uke-kernel-mainline/issues/62
