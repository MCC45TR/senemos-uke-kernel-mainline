# Double tap after a quick screen-off (Linux 7.4)

Every screen wake reloads the NT36532 firmware. When the panel was disabled
before that finished, the start was cancelled, gesture entry returned `-EAGAIN`
("THP gesture entry failed: -11; power retention refused") and double tap to
wake did not work until the next screen wake.

The panel driver now sends `UKE_O82_TOUCH_FINISH` when gesture retention can
follow. The touch driver waits there for a firmware start in progress. The
backlight goes off first, so the wait is not visible. Removal, ESD recovery and
an early blank do not wait.

## Validation

Tested on 2027-01-01 on a Xiaomi Pad 7 (uke, panel 36-02-0A) running
7.4.0-20-senemos-development with replaced `nt36532-uke-touch.ko`,
`panel-xiaomi-o82.ko` and `msm.ko`. The screen was turned off 0 to 2.5 s after
the backlight came on (0 to 1.5 s with the patch). `gesture_wake_armed` was read
after each screen-off.

| Driver | Armed |
| --- | --- |
| 7.4.0-20 | 3 of 8 |
| 7.4.0-20 with this patch and `uke-panel-wake-740` | 8 of 8 |
| cd6c90c panel and touch drivers with both layers | 8 of 8 |

With the patch the backlight was off 0.38 to 0.44 s after each request. The DPMS
change took up to 1.3 s when the firmware was still starting and about 0.8 s
otherwise. Five double taps during s2idle each turned the screen on. That test
ran before the retention check was moved behind the ESD disarm.

The unpatched touch driver from cd6c90c, built for 7.4.0-20, was armed in 3 of 7
screen-offs. All cd6c90c drivers ran on the 7.4.0-20 kernel, with
`uke_mobile_event()` and `qcom_uke_power_mode()` stubbed because that kernel does
not have them. ESD recovery, removal and POCO Pad X1 were not tested.

`preimages.sha256` and `postimages.sha256` identify the source before and after
the patch. `build-with-layer.sh` applies the layer, runs the given build
command and restores the source.
