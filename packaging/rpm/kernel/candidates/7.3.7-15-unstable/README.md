# Linux 7.3.7-15 unstable source

[COPR build 11427537](https://copr.fedorainfracloud.org/coprs/build/11427537/)
built the Fedora Rawhide AArch64 kernel. This directory preserves the signed
RPM spec and the four source inputs that changed from 7.3.7-14. The remainder
of the input set is in the complete signed SRPM. The package includes the
SM7675 pixel-path clock correction and the rear torch changes.

Verify the SRPM using the Uke COPR key and `published-source-rpm.sha256`.
Extract it into an empty directory and run
`sha256sum --check /path/to/source-members.sha256` from that directory.
Physical qualification of this release is pending.
