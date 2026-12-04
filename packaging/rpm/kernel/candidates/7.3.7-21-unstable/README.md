# Linux 7.3.7-21 unstable source

[COPR build 11432374](https://copr.fedorainfracloud.org/coprs/build/11432374/)
built the Fedora Rawhide AArch64 kernel. The charging driver rechecks
the MI FC2 observation state when GLINK can enqueue a read. It publishes
USB power-supply readiness after the firmware subscription completes.
The signed Image reached Fedora login in AArch64 QEMU. POCO Pad X1
hardware qualification is pending.

This directory preserves the signed RPM spec and the source archive added
after 7.3.7-20. The signed SRPM contains the complete source set. Verify it
using the Uke COPR key and `published-source-rpm.sha256`. Extract it into
an empty directory and run
`sha256sum --check /path/to/source-members.sha256` from that directory.
