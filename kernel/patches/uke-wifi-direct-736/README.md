# Wi-Fi Direct on WCN6750 for Linux 7.3.6

This optional layer enables Wi-Fi Direct client and group owner on Xiaomi Pad 7 and POCO Pad X1. Miracast needs it. The default RPM recipe is not changed. Tested on Xiaomi Pad 7 only; POCO Pad X1 has not been tested.

| Patch | Change |
|---|---|
| `01-ath11k-vdev-addresses.patch` | Give each interface its own address when P2P is supported. |
| `02-ath11k-random-address.patch` | Use a random base address when firmware and device tree provide none. |
| `03-ath11k-wcn6750-p2p.patch` | Advertise P2P client and group owner. The P2P device type is left out: firmware WLAN.MSL.3.0-00642 crashes when a third interface of a station type is created. |

Apply the layer around a build after the cumulative sources have been prepared:

```sh
bash "$assets/build-with-layer.sh" "$kernel_tree" "$assets" <build-command> [args ...]
```

Here `assets` is the directory containing this README. The wrapper checks the exact input source and restores it when the wrapped command exits.

## User space

Without a P2P device wpa_supplicant runs Wi-Fi Direct on `wlan0` and keeps the first address of `wlan0` as its Wi-Fi Direct address. That address must not change afterwards: set the factory address before wpa_supplicant starts, and disable random scan addresses in NetworkManager (`wifi.scan-rand-mac-address=no`). Otherwise the firmware rejects the Wi-Fi Direct frames.
