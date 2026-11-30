# Uke O82 panel and DSI wake time (Linux 7.3.6)

Date: 30 November 2026.

## Problem

Panel power-up after a screen-off spends time in sleeps longer than requested
and in 344 serial DSI transfers (80 ms); both DSI links also hold reset for
20-24 ms.

## Change

1. `01-panel-power-up-sleeps.patch`: use exact waits with the existing minima
   and skip a redundant backlight update.
2. `02-panel-oem-batches.patch`: send the 36-02-0A ON sequence in the OEM
   batches by default. `batched_on=N` keeps the serial sequence.
3. `03-dsi-short-reset-hold.patch`: hold the DSI software reset for 1 ms on
   `xiaomi,uke`; other devices keep 20 ms.

The series applies without fuzz on the 7.3.6-32 source after all other layers.
It does not change the default build recipe.

## Validation

Device: Xiaomi Pad 7 (uke), panel 36-02-0A, Fedora Rawhide KDE, kernel 7.3.6-32
plus the touch and panel layers (unofficial
[COPR build 11407837](https://copr.fedorainfracloud.org/coprs/build/11407837/)),
RAM-booted on 30 November 2026. Times are measured from a `kscreen-doctor`
screen-on request and include about 200 ms before KWin commits. The two layers
were measured together, not separately.

| Kernel (10 screen wakes each, mean) | Touch ready | First report |
|---|---|---|
| 7.3.6-32 | 1506 ms | 1294 ms |
| 7.3.6-32 with the touch and panel layers | 596 ms (563-652) | 570 ms |

In a trace of an earlier build, `o82_prepare()` took 250 ms with serial
commands and 181 ms in batches. The batching was compared in 10 A/B wakes per
setting. Colours were normal by eye on the tested build.

## Limits

- One tablet with panel 36-02-0A. Other panels keep the serial sequence.
- The 1 ms reset hold has no OEM reference; it was tested only here.
- Horizontal blank lines were seen inside a Firefox video at play and pause on
  this build. A 5-minute trace that included the tearing showed 13,761 commits
  and no underruns. The cause is unknown, and it is not known whether the lines
  also occur without this series.

## Development note

The analysis, patches and tests were prepared with the AI assistant Claude Code
(Anthropic).
