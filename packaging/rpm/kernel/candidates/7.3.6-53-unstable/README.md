# Uke Wi-Fi Direct for Linux 7.3.6

Apply the candidate recipe delta to the signed 7.3.6-52 unstable SRPM
from COPR build 11413890. It retains the inherited source inputs and
adds Source519 from the in-tree ath11k patch directory:

```sh
tar --sort=name --mtime=@0 --owner=0 --group=0 --numeric-owner --mode=go-w,a+rX \
    -C kernel/patches/net/wireless/ath11k-uke-wifi-direct-736 \
    -cJf uke-wifi-direct-736.tar.xz .
```

The RPM build applies the patch before compiling the kernel payload.
The driver exposes a Wi-Fi Direct client or group owner alongside one
station on the same channel on the supported Uke WCN6750 firmware.
Discovery uses the existing station interface. The existing Fedora
NetworkManager and wpa_supplicant still own discovery and group setup.

Miracast requires the station address to stay consistent from supplicant
initialization through discovery and negotiation. A deployment using a
factory address from protected persist needs to provision that address
before the supplicant opens the interface. Scan and connection MAC settings
must be checked when qualifying the deployment. The kernel patch preserves
NetworkManager's MAC privacy settings.

The original contribution was tested on a Xiaomi Pad 7. POCO Pad X1 needs
packaged cold boot, discovery, repeated group teardown and reconnect,
suspend/resume, and sustained casting qualification.
