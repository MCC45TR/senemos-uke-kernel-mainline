# OV13B10 crop rectangles (Linux 7.3.6)

Date: 2 December 2026.

## Problem

The OV13B10 driver has no `get_selection` pad operation. libcamera 0.8.0
(Fedora Rawhide) logs these errors whenever the rear camera is configured and
defaults the pixel array properties:

```
ERROR V4L2 v4l2_subdevice.cpp:1192 'ov13b10 9-0010': Unable to get rectangle 0 on pad 0/0: Inappropriate ioctl for device
WARN CameraSensor camera_sensor_legacy.cpp:442 'ov13b10 9-0010': The sensor kernel driver needs to be fixed
```

## Change

`01-*.patch` adds `get_selection` with the native size, the crop bounds and the
crop of each mode, taken from the window start (0x3800-0x3807) and offset
(0x3810-0x3813) registers of the mode tables.

## Validation

Xiaomi Pad 7, Fedora Rawhide KDE, 7.3.6-53 with the camera layers, 2 December 2026:
the errors are gone and 20 of 20 frames were captured at 4160x3120. The
rectangles were derived from the register tables; they were not checked
optically. POCO Pad X1 was not tested.

## Development note

The analysis, patch and tests were prepared with the AI assistant Claude Code
(Anthropic).
