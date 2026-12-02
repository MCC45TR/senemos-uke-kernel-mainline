# OV08D10 analogue gain limit (Linux 7.3.6)

Date: 2 December 2026.

## Problem

In dark scenes auto exposure runs the front OV08D10 at its highest analogue
gain. From gain register value 0xf8 (15.5x) on, the sensor adds column noise
that shows as horizontal lines in an upright picture.

RAW frames with the lens covered, shortest exposure, local column-to-column
standard deviation (10-bit counts, black level 64):

| Analogue gain | Deviation |
|---|---|
| 8x | 0.06 |
| 12x to 15x | 0.18 to 0.27 |
| 15.4x (`0xf7`) | 0.27 |
| 15.5x (`0xf8`) and above | 1.5 |

The OEM sensor library (`com.qti.sensor.o82_aac_ov08d10_front_i.so`) computes
its register limit as 15.5 times its maximum gain factor and stays below 0xf8.

## Change

`01-*.patch` lowers `OV08D10_ANAL_GAIN_MAX` from 2047 to 1920 (register 0xf0, 15x).

## Validation

Xiaomi Pad 7, Fedora Rawhide KDE, 7.3.6-53 with the camera layers, 2 December 2026:
the control reports `max=1920`. Before the kernel change the gain was clamped at run
time and the preview was checked by eye in Plasma Camera with the lens covered: at
15.5x and above the lines were obvious, at 15x they were barely visible, and 8x was
tried as well. POCO Pad X1 was not tested.

## Development note

The analysis, patch and tests were prepared with the AI assistant Claude Code
(Anthropic).
