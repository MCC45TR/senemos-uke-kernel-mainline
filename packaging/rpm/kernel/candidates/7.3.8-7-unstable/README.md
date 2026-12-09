# Linux 7.3.8-7 unstable source

The Uke development project published signed Fedora Rawhide AArch64
packages in [COPR build 11459206](https://copr.fedorainfracloud.org/coprs/build/11459206/).
The recipe uses the signed 7.3.8-6 source from
[COPR build 11448826](https://copr.fedorainfracloud.org/coprs/build/11448826/)
as its parent.

Source613 adds the Uke test module certificate when the kernel release ends
in `-unstable`. The build checks the linked certificate list and enforces
module signatures.
