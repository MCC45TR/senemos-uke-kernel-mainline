# Linux 7.3.7-20 unstable source

[COPR build 11431852](https://copr.fedorainfracloud.org/coprs/build/11431852/)
built the Fedora Rawhide AArch64 kernel. The Cliffs build uses the firmware
DFS rates for the QUP serial engines, checks the active level and rejects
incomplete clock tables. The charging driver checks pack temperature
before a manual ceiling increase and reserves an independent read allowance
for settings writes. The linked Image booted to the Fedora login prompt
in AArch64 QEMU. POCO Pad X1 hardware qualification is pending.

This directory preserves the signed RPM spec and the three changed source
inputs relative to 7.3.7-19. The signed SRPM contains the complete source set.
Verify it using the Uke COPR key and `published-source-rpm.sha256`. Extract it
into an empty directory and run `sha256sum --check /path/to/source-members.sha256`
from that directory.
