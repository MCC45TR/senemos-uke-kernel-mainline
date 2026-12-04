# Linux 7.3.7-23 unstable source

[COPR build 11433376](https://copr.fedorainfracloud.org/coprs/build/11433376/)
published signed Fedora Rawhide AArch64 packages. The change corrects
the channel order of both IFE860 white-balance statistics banks. Consumers
continue to receive red, blue, green-on-red, green-on-blue and luma in
the documented order. The tablet acceptance check is pending.

This directory preserves the signed RPM spec and the source archive added
after 7.3.7-22. Verify the complete SRPM against the Uke COPR key and
`published-source-rpm.sha256`. After extracting the SRPM into an empty
directory, run `sha256sum --check /path/to/source-members.sha256` from
that directory.
