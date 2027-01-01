# Live encoder frame rate for Iris

`VIDIOC_S_PARM` stores a new encoder frame rate while streaming, but the
firmware receives the rate only at `STREAMON`. Rate control keeps dividing the
bitrate by the old rate. Video calls change the frame rate during a session, so
the output misses the requested bitrate by the same factor.

The patch sends `HFI_PROP_FRAME_RATE` when the CAPTURE rate changes on a
streaming queue. It covers HFI Gen2, which SM7675 uses. Gen1 is unchanged
because it was not tested.

## Validation

Tested on 2027-01-01 on a Xiaomi Pad 7 (uke) running
7.4.0-20-senemos-development with the same VA-API driver and a replaced
`qcom-iris.ko`. Chrome 159 encoded 1280x720 H.264 at constant bitrate and
changed the rate within one session:

| Requested | Without the patch | With the patch |
| --- | --- | --- |
| 5 Mbit/s at 30 fps | 4.34 | 4.34 |
| 5 Mbit/s at 15 fps | 2.53 | 5.06 |
| 5 Mbit/s at 60 fps | 9.97 | 6.16 |
| 3.5 Mbit/s at 30 fps | 3.50 | 3.47 |

Each value is one run of 90 or 120 pictures, measured over the last two
thirds. All 480 pictures were encoded and decoded in both runs. The module
built from commit bc76b4b with this patch also handled a 1080p WebRTC call
with 47 rate changes. HEVC rate changes, other SoCs and HFI Gen1 were not
tested.

`preimages.sha256` and `postimages.sha256` identify the source before and
after the patch. `build-with-layer.sh` applies the layer, runs the given build
command and restores the source.
