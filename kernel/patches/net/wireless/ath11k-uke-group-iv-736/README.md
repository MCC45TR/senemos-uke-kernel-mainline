# WCN6750 group frame security header (Linux 7.3.6)

Some WCN6750 firmware leaves the copied CCMP or GCMP header all zero for
decrypted group data. The header is needed for group key selection and
packet number validation in mac80211.

This layer rebuilds the all-zero copy for the native-Wi-Fi and Ethernet
decapsulation paths using valid MPDU metadata. It preserves the Key ID
bits from the full octet and clears per-packet receive state so group
packets continue through mac80211's replay checks. The metadata operation
is available only on WCN6750.

Use the exact Linux 7.3.6 inputs after the Uke WLAN PPDU layer from the
7.3.6-53 source package. Run
`build-with-layer.sh KERNEL_TREE LAYER_DIRECTORY COMMAND [ARG...]`
to apply and verify the changes for one command. The wrapper restores
the source at exit.

The QCA6750 field definition documents the full Key ID octet in the
MPDU start descriptor. [MiCode QCA6750 source](https://github.com/MiCode/vendor_qcom_opensource_wlan/blob/2825b01e22ac3e16345c12e6c85549188e2e765e/fw-api/hw/qca6750/v1/rx_mpdu_start.h#L1257-L1273)

The revised layer has host-side source validation. Physical group key
rotation, GCMP and POCO Pad X1 validation remain open.
