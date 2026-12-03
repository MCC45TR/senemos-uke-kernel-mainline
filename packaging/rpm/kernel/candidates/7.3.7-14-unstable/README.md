# Linux 7.3.7-14 unstable source

The Fedora Rawhide AArch64 package was built as
[COPR build 11424580](https://copr.fedorainfracloud.org/coprs/build/11424580/).
This directory preserves its RPM spec, the Linux 7.3.7 source rebase and the
Uke camera, display, charging, storage and shared-boot source layers listed
in the spec. The complete source inputs are available in the signed SRPM.

Verify the SRPM against the Uke COPR key and `published-source-rpm.sha256`.
Extract it into an empty directory and run
`sha256sum --check /path/to/source-members.sha256` from that directory.
The packaged kernel was built for the unstable channel. Physical validation
of this release remains open.
