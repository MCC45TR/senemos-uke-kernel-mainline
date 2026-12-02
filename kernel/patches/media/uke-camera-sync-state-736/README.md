# Camera clock controller sync_state (Linux 7.3.6)

Date: 2 December 2026.

## Problem

`uke_camera_sensor_clock_get()` adds a platform device per sensor with the
firmware node of its `camera-clock-domain` subnode. No driver binds those
devices, so fw_devlink kept camcc-sm7675 waiting for them:

```
camcc-sm7675 ade0000.clock-controller: sync_state() pending due to uke-front-camera-domain.2.auto
```

`cam_cc_native_sync_state()` never ran, the probe runtime-PM reference stayed
held, and every suspend to idle failed:

```
camcc-sm7675 ade0000.clock-controller: PM: failed to suspend: error -16
```

## Change

`01-*.patch` sets the firmware node only after `platform_device_add()`, so
fw_devlink does not wait for a driver. The GenPD attachment still uses the node.

## Validation

Xiaomi Pad 7, Fedora Rawhide KDE, 7.3.6-53 with the camera layers, 2 December 2026:

| | Before | After |
|---|---|---|
| camcc after boot | `handoff-pending`, runtime active | `ready`, runtime suspended |
| `rtcwake -m freeze -s 8` | 0 of 3 (error -16) | 3 of 3 |
| Front and rear capture after each resume | - | 20 of 20 frames each |

Calling the driver's `sync_state` from a test module before the patch gave the
same result (4 of 4 suspends). Suspend is still refused while a camera is in use
and for about one second afterwards, while the consumers reach runtime suspend.
POCO Pad X1 was not tested.

## Development note

The analysis, patch and tests were prepared with the AI assistant Claude Code
(Anthropic).
