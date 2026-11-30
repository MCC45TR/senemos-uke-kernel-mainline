# Uke NT36532 touch wake time (Linux 7.3.6)

Date: 30 November 2026.

## Problem

After a screen-off the touchscreen becomes usable long after the panel. Every
wake repeated the boot diagnostics and a 32-frame calibration: the saved
baseline was rejected every time, because 84-153 scattered nodes of 2400 are
off by 50-90 counts after a firmware reload.

## Change

1. `01-touch-fast-resume.patch`: keep the download read-back and mode queries
   for the first boot and after a fault; enable the IRQ once the firmware runs.
2. `02-touch-baseline-reuse.patch`: reuse the saved baseline with a row and
   column fit and per-node replacement of isolated outliers; otherwise
   calibrate over 8 frames. Delay the charger filter, use an unbound workqueue
   and exact waits. Reuse statistics are added to `input_stats`, and the
   root-only attribute `wake_drift` exposes the last drift map.

The series applies without fuzz on the 7.3.6-32 source after all other layers.
It does not change the default build recipe.

## What follows stock and what does not

From stock HyperOS (logs of the stock driver on this tablet): no read-back of
the firmware after a wake, the interrupt enabled as soon as the firmware runs,
and the slow extended commands sent afterwards. Stock also starts touch after
the display commit, as 7.3.6-32 already does. The stock driver has checksum
checks that this series does not reproduce; it relies on the reset-state and
metadata checks.

Not from stock: the baseline reuse, the unbound workqueue, the exact waits and
the 8-frame calibration.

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

The saved baseline was reused on 9 of the first 10 wakes; it was not counted
in the second 10. Earlier traces and the
rejected approaches are in the patch descriptions.

## Limits

- One tablet, one panel. No other panel or touch module was tested.
- Waking with a finger already on the screen was not part of these 10 wakes.
  It should fall back to calibration but needs a physical test.
- Wakes were not started with the power key.
- `Touch matrix packet rejected: -74` still appears. It is not new: the 7.3.6-32
  log has it as well, and stock logs a similar CRC message after a wake.
- **Open problem, do not merge yet:** touch stopped reporting until the next
  screen wake. This was reported as recurring and captured once, on the build
  above at 18:07 on 30 November. Frames still arrived at about 147 per second
  with no I/O errors, all 2400 nodes read 42 to 96 counts above the baseline
  and no contact was reported. The signal was at its usual level (about 10000)
  and the stored baseline was low (about 9932). With more than
  `NVT_UKE_CONTACTS` peaks, `nvt_uke_matrix_process()` returns before the
  baseline tracking, so it does not recover. That early return is also in
  7.3.6-32. What moved the level is not known, and neither is whether 7.3.6-32
  shows the problem. The baseline reuse in this series is not ruled out.
  Not reproduced by a charger unplug and replug, 1-100% brightness, or 60/144 Hz
  switching; applying the charger filter moved the level by only a few counts in
  three wakes.
- The `wake_drift` attribute is diagnostic and can be dropped.

## Development note

The analysis, patches and tests were prepared with the AI assistant Claude Code
(Anthropic).
