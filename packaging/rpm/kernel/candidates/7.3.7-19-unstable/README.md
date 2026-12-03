# Linux 7.3.7-19 unstable source

[COPR build 11431681](https://copr.fedorainfracloud.org/coprs/build/11431681/)
built the Fedora Rawhide AArch64 kernel. This directory preserves the signed
RPM spec and two updated source inputs relative to 7.3.7-18. The signed
SRPM contains the complete source set. The fitted read-only front camera
EEPROM now requests the OEM power-on wait. OV08D10 exposes the documented
manual gain increments for the fitted sensor.
Verify the SRPM using the Uke COPR key and `published-source-rpm.sha256`.
Extract it into an empty directory and run
`sha256sum --check /path/to/source-members.sha256` from that directory.
Physical qualification of this release is pending.
