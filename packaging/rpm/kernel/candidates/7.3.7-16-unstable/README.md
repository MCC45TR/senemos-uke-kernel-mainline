# Linux 7.3.7-16 unstable source

[COPR build 11427793](https://copr.fedorainfracloud.org/coprs/build/11427793/)
built the Fedora Rawhide AArch64 kernel. This directory preserves the signed
RPM spec and the two source inputs added after 7.3.7-15. The remainder
of the input set is in the complete signed SRPM. The package includes the
SM7675 main-output NV12 crop programming and the wired charging
checkpoint observations.

Verify the SRPM using the Uke COPR key and `published-source-rpm.sha256`.
Extract it into an empty directory and run
`sha256sum --check /path/to/source-members.sha256` from that directory.
Physical qualification of this release is pending.
