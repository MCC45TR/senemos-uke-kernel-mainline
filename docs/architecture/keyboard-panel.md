# POCO Pad X1 keyboard display

The experimental Senemos MSM interface reserves the built-in DSI output for
the Uke keyboard. KWin remains DRM master and drives an active DisplayPort
desktop. This requires the O82 panel, a compositor with DRM leasing, Uke
Control 3.73.0 or later and Uke Plasma Keyboard 6.10.0 or later.

Run `ukectl display keyboard-panel auto` as the Plasma user to opt in on the
next eligible static keyboard entry. Start with both screens enabled, an
unlocked local session, no physical typing keyboard and the tablet flat.
`ukectl display keyboard-panel off` cancels dedicated output use.
`ukectl display keyboard-panel status --json` reports the preference and
kernel role separately. An unavailable interface or an off preference
leaves the existing desktop mode available.

## Control descriptor

Only the Control broker opens `/dev/uke-keyboard-panel` (0600, exclusive).
Each command is a single binary write without a newline. The broker
authenticates the keyboard and session, watches their lifetimes and holds
the verified touchscreen exclusively before requesting withdrawal.

| Write | Preconditions and effect |
| --- | --- |
| ASCII W followed by a four-byte little-endian provider PID | Pin the provider identity. Withdraw the connected, attached DSI from the desktop while DP is active. |
| ASCII L | After KWin removes the output, advertise DSI as non-desktop. EAGAIN means a CRTC remains attached. ENOLINK means DP was lost. |
| ASCII R | Withdraw the offered connector for return to the desktop. |
| Last close | Restore desktop classification and notify DRM clients. Closing directly from the offered state also initiates withdrawal. |

The read-only `/sys/class/misc/uke-keyboard-panel/role` reports `desktop`,
`withdrawn`, `offered`, `scanout` or `returning`. Scanout requires active
DSI and DP while the connector is offered. The keyboard needs a separate
DRM lease from KWin to drive DSI. The broker starts forwarding new contacts
only after confirming scanout.

## Output check

Run `tests/platform/uke-keyboard-panel.sh desktop` before entry and after returning
with DP still connected. Compare both JSON results for layout and mode
restoration. Run the same check with `scanout` during dedicated operation.
It verifies KScreen and Wayland output visibility with a stable kernel role
at both ends of the check. Test physical input and the displayed image
separately.
