# O82 runtime VRR floor

Apply `floor.patch` to the prepared 7.3.8 tree after the Uke panel and OSS
runtime layers. Check the inputs against `before.sha256`, then run
`check.sh /path/to/patched-tree` before building.

When the internal display is active in a supported mode, read
`/sys/class/misc/uke-keyboard-panel/vrr_floor` for two decimal values in Hz.
The first is the effective floor. The second is the largest admissible
request in this mode. A privileged write supplies the expected floor and
the requested floor, separated by a space. A conflicting request fails
with EAGAIN. Desktop VRR policy and the saved boot value stay unchanged.
The live setting belongs to the CRTC. A slower mode uses the boot setting
if it cannot accommodate the requested floor. A display reset may briefly
interrupt scanout when VRR is active. Use Uke Control to change the setting.
