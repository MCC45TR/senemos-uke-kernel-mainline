# Faster O82 panel start (Linux 7.4)

Four changes shorten the time from panel power-up to the lit first frame:

1. `01-dsi-short-reset-hold.patch`: hold the DSI software reset for 1 ms on
   `xiaomi,uke`. Other devices keep 20 ms.
2. `02-panel-skip-repeated-blank.patch`: do not blank the backlight again when
   the last blank succeeded. A failed blank is still retried.
3. `03-panel-batch-normal-pixels.patch`: send the two normal-pixels commands of
   the 36-02-0A panel in one batch, like its ON sequence.
4. `04-panel-keep-gesture-supplies.patch`: after double-tap mode, go straight
   to the RESX reset instead of power cycling the three supplies first.

Patch 1 is Shantil Khadatkar's unchanged patch from
[PR #64](https://github.com/MCC45TR/senemos-uke-kernel-mainline/pull/64), and
patch 2 is based on that pull request. `uke-panel-wake-736` left both out to
keep the backlight retry and the controller reset. Patch 2 now keeps the retry.

Apply this layer after `input/touchscreen/nt36532-gesture-ready-7.4.0`, which
changes the same panel driver:

```sh
bash "$touch_layer/build-with-layer.sh" "$kernel_tree" "$touch_layer" \
	bash "$wake_layer/build-with-layer.sh" "$kernel_tree" "$wake_layer" <build-command>
```

## Validation

Tested on 2027-01-01 on a Xiaomi Pad 7 (uke, panel 36-02-0A) running
7.4.0-20-senemos-development with replaced `msm.ko`, `panel-xiaomi-o82.ko` and
`nt36532-uke-touch.ko`. Times run from `dsi_mgr_bridge_pre_enable()` to the end
of `o82_first_frame()`. A test build switched the changes at run time, four
wakes each in alternating order:

| Changes | Mean | Range |
| --- | --- | --- |
| None | 336 ms | 317-353 |
| 1 | 275 ms | 258-292 |
| 1, 2 and tighter power-up timers | 257 ms | 251-275 |
| 1, 2, 3 and tighter power-up timers | 238 ms | 224-245 |
| All four and tighter power-up timers | 202 ms | 194-215 |

The tighter timers alone made no measurable difference and are not included.
This series, without the switches, took 210 ms on average in 20 further wakes
(191-237 ms). The time from a `kscreen-doctor` request fell from 487 to 365 ms.
After each of the 20 wakes the touch controller was running without a fault and
gesture wake was armed at the next screen-off. The kernel log had no panel, DSI
or touch errors. Five double taps during s2idle woke the tablet with the same
changes before the handling of a failed blank was corrected.

The patched panel and touch drivers from cd6c90c gave the same result on the
7.4.0-20 kernel: 211 ms on average in 20 wakes (195-233 ms) without errors.
`uke_mobile_event()` and `qcom_uke_power_mode()` were stubbed because that kernel
does not have them. `dsi_host.c` is identical in both versions. A failed backlight blank, ESD recovery, long sleeps, panel 42-02-0B and POCO Pad
X1 were not tested. There is no OEM reference for the 1 ms reset hold.
