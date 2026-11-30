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

## What follows stock and what does not

From stock HyperOS: sending the 36-02-0A ON commands in batches. The stock panel
node marks all 171 with the batch flag and waits only 120 ms after sleep out.

Not from stock: the exact waits, the skipped backlight update and the 1 ms DSI
reset hold.

## Validation

Device: Xiaomi Pad 7 (uke), panel 36-02-0A, Fedora Rawhide KDE, kernel 7.3.6-32
plus the touch and panel layers (unofficial
[COPR build 11407837](https://copr.fedorainfracloud.org/coprs/build/11407837/)),
RAM-booted on 30 November 2026. Times are measured from a `kscreen-doctor`
screen-on request and include about 200 ms before KWin commits. The two layers
were measured together, not separately.

| 10-wake means | 7.3.6-32 | Stock HyperOS | 7.3.6-32 with both layers (20 wakes) |
|---|---|---|---|
| Start of timing | `kscreen-doctor` screen-on | power-key event | `kscreen-doctor` screen-on |
| Panel | first frame at about 450 ms | `DSI_CMD_SET_ON` at 195 ms (not a first-frame time) | first frame at 305 ms (10 wakes) |
| Touch starts responding | first report 1294 ms | interrupt enabled 339 ms | first report 575 ms (543-608) |
| Touch fully ready | 1506 ms | resume finished 445 ms | 610 ms (563-710) |
| Touch firmware on wake | download and full read-back | download, no read-back | download, no read-back |

Stock was OS3.0.304.0 (kernel 6.1.138) on the same tablet, with the power key
sent through `sendevent`. The start points differ, so the stock column shows
the remaining gap only roughly. The 305 ms uses kernel-log times corrected by
a measured 243 ms clock offset. The two layers were measured together.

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
