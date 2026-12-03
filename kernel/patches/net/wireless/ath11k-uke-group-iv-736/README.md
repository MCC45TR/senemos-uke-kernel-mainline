# WCN6750 group frame security header (Linux 7.3.6)

Date: 3 December 2026.

## Problem

On the Xiaomi Pad 7 (WCN6750, firmware WLAN.MSL.3.0-00642) every broadcast and
multicast data frame was dropped. The hardware decrypts these frames and the
payload is correct, but the CCMP/GCMP header in the rx_hdr TLV is zero.
mac80211 keeps that header for group frames, reads key index 0 from it, finds
no group key with that index and drops the frame (`RX_DROP_U_UNPROTECTED`).

Effect: the tablet does not see ARP requests or mDNS. Other hosts reach it
only after the tablet has sent something to them first; its own connections,
including the internet, work.

## Change

`01-*.patch` adds an optional `rx_desc_get_crypto_info` hardware op (WCN6750
uses the QCN9074 descriptor layout) that reads the packet number and key
index from the MPDU start TLV. For decrypted group frames whose CCMP/GCMP
header lacks the Ext IV bit, which is always set in a real header, the header
is rebuilt from those values. Unicast frames, frames with a valid header and
other cipher types are not touched. mac80211's replay check then works on the
hardware's own packet number.

## Validation

Xiaomi Pad 7, Fedora Rawhide KDE, 7.3.6-53 with this patch (unofficial COPR
test builds):

| | Before | After |
|---|---|---|
| Broadcast/multicast frames received, 15 s (COPR 11411716) | 0 | 31 |
| Multicast ping from another host | no reply | answered |
| UDP broadcasts from a laptop on the same AP, 3 Dec 2026 | - | 20 of 20 |

Not tested: a group key rekey by the access point, GCMP networks, other
firmware versions, POCO Pad X1.

## Development note

The analysis, patch and tests were prepared with the AI assistant Claude Code
(Anthropic).
