# Fitted VFE860 packed Bayer stride

The full SM7675 VFE supports packed RAW10 line-based output when a client
requests a pitch larger than the native packed width. The V4L2 format keeps
that pitch aligned to a 16-byte boundary and reports the corresponding buffer
size. The writer uses the active width in 128-bit words and pitch in bytes.

The fitted VFE860 uses the OEM VFE880 bus resource table. Both current Uke
sensors use a full VFE. The layer retains the inherited frame writer for the
native pitch, other Bayer layouts and unsupported receivers.
