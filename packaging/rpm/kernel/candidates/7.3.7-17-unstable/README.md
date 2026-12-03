# Linux 7.3.7-17 unstable source

[COPR build 11428017](https://copr.fedorainfracloud.org/coprs/build/11428017/)
built the Fedora Rawhide AArch64 kernel. This directory preserves the signed
RPM spec and the source input added after 7.3.7-16. The remainder
of the input set is in the complete signed SRPM. The package includes the
SM7675 RAW10 native ISP unity default, which preserves highlight range.

Verify the SRPM using the Uke COPR key and `published-source-rpm.sha256`.
Extract it into an empty directory and run
`sha256sum --check /path/to/source-members.sha256` from that directory.
Physical qualification of this release is pending.
