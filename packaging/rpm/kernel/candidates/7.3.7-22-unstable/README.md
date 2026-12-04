# Linux 7.3.7-22 unstable source

[COPR build 11432697](https://copr.fedorainfracloud.org/coprs/build/11432697/)
built the Fedora Rawhide AArch64 kernel. The candidate adds IFE860
white-balance statistics capture and an opt-in IPP frame trace.
The rear camera supports calibrated relative focus steps through V4L2.
The signed Image reached the Fedora login prompt in AArch64 QEMU.
Fitted POCO Pad X1 testing verified simultaneous previews, both Bayer
statistics streams and the rear relative focus control.

This directory preserves the signed RPM spec and the source archive added
after 7.3.7-21. Verify the complete SRPM against the Uke COPR key and
`published-source-rpm.sha256`. After extracting it into an empty directory,
run `sha256sum --check /path/to/source-members.sha256` from that directory.
