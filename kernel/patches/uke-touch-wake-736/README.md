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

The saved baseline was reused on 9 of those 10 wakes. Earlier traces and the
rejected approaches are in the patch descriptions.

## Limits

- One tablet, one panel. No other panel or touch module was tested.
- Waking with a finger already on the screen was not part of these 10 wakes.
  It should fall back to calibration but needs a physical test.
- Wakes were not started with the power key.
- Three `Touch matrix packet rejected: -74` messages appeared in that session,
  after the first minute of uptime. It is not known whether they also occur
  without the series.
- The `wake_drift` attribute is diagnostic and can be dropped.

## Development note

The analysis, patches and tests were prepared with the AI assistant Claude Code
(Anthropic).
