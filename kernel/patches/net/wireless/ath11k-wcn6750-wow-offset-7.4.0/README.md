# WoWLAN pattern offset on WCN6750

WCN6750 firmware matches wake patterns against the received frame without
its 2 byte frame control field. ath11k computes offsets from the start of the
802.11 header, so every pattern is compared 2 bytes too late and the intended
traffic does not wake the device.

The patch subtracts the size of the frame control field on WCN6750 when native
Wi-Fi decapsulation is used. Other chips are unchanged. The offset was found
by testing, not from firmware documentation. Firmware that matches from the
start of the header would need this change removed.

## Validation

Tested on 2027-01-01 on a Xiaomi Pad 7 (uke) running
7.4.0-20-senemos-development, with one pattern armed at a time during
system suspend:

| Pattern | Result |
| --- | --- |
| Device MAC address at Ethernet offset 0 | Ping answered in 298 ms |
| TCP port 22 at Ethernet offset 36 | SSH connected in 779 and 651 ms, ping ignored |
| MAC address shifted for the unpatched driver | No wake, as expected |

Both MAC address patterns were then armed together for a longer run. The tablet
was reachable for 70 minutes. During the last of 231 suspends in that boot the
WPSS firmware stopped with a watchdog error ("CSS sleep failure due to requester id 0xd
holding UMAC lock"). Automatic recovery then failed repeatedly and a restart
was needed. The cause is unknown. Earlier boots with the unpatched driver had
no such crash in 89 suspends, which is too few to compare.

One access point was used. Other networks and IPv6 were not tested.

`preimages.sha256` and `postimages.sha256` identify the source before and
after the patch. `build-with-layer.sh` applies the layer, runs the given build
command and restores the source.
