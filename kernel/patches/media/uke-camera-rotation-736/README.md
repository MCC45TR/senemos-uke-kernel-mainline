# Uke camera mounting rotation (Linux 7.3.6)

Date: 2 December 2026.

## Problem

`uke-camera-stream-dt.h` gives the rear OV13B10 a rotation of 90 and the front
OV08D10 a rotation of 270. Those are the OEM values, and they refer to the
portrait orientation of Android. Linux on Uke uses the landscape orientation of
the panel, in which both sensors are upside down. Applications that follow
the `rotation` property (libcamera reports it as `properties::Rotation`)
showed both pictures turned by 90 degrees.

## Change

`01-*.patch` sets the rotation of both sensors to 180. Orientation, lanes and
link frequencies are unchanged.

## Validation

Xiaomi Pad 7, Fedora Rawhide KDE, 7.3.6-53 with the camera layers (unofficial
COPR test build, image only), RAM boot and then boot_a, 2 December 2026:

| | Before | After |
|---|---|---|
| Device tree `rotation` | rear 90, front 270 | 180, 180 |
| V4L2 `camera_sensor_rotation` | 270 (front) | 180 |
| libcamera `Rotation` | 90 / 270 | 180 / 180 |
| Plasma Camera 26.11.90, landscape | both pictures turned by 90 degrees | both upright, no application setting |
| Capture | 20 of 20 frames each | 20 of 20 frames each |

The 180 degree value was first confirmed in landscape by rotating the picture in
Plasma Camera, with the old kernel. Portrait follows from the compositor's screen
rotation. POCO Pad X1 was not tested.

## Development note

The analysis, patch and tests were prepared with the AI assistant Claude Code
(Anthropic).
