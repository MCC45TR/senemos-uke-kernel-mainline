# External display after screen-off and sleep (Linux 7.4)

Two fixes for a USB-C display that stays dark, or delays the whole desktop,
when the screens come back on:

1. `01-dp-wake-sink-before-training.patch`: set the sink to D0 each time the
   link is started. It was done only on hotplug. The tested adapter goes to
   sleep while the link is off; it then still trains, but sends no HDMI signal.
2. `02-dp-restore-idle-aux-on-resume.patch`: initialize the idle PHY and AUX
   again on system resume. AUX transfers timed out after a system sleep until
   the main link was powered on.

## Validation

Tested on 2027-01-02 on a Xiaomi Pad 7 (uke) running 7.4.0-20-senemos-development
with a replaced `msm.ko` and one USB-C to HDMI adapter (DP 1.4, two lanes HBR3,
3840x2160 at 60 Hz). A capture card recorded the HDMI output.

| Case | Before | After |
| --- | --- | --- |
| Picture after 45 s with the screens off | 0 of 4 | 2 of 2 |
| Picture after 8 and 60 s with the screens off | not compared | 2 of 2 |
| Picture after suspending with the screens off | not compared | 2 of 2 |
| Suspending with the screens on | see below | 3 of 3 |

With only patch 1, suspending with the screens on kept both screens, including
the built-in panel, off for 50 s in one traced wake. The HPD worker was
waiting for DPCD reads and the compositor for the HPD worker. The connector then
changed to disconnected. With both patches there were no blocked tasks, AUX
errors or disconnects. Patch 1 alone gave a picture in 5 of 5 wakes without a
suspend and in 3 of 3 after suspending with the screens off.

`dp_ctrl.c` is identical in the tested source and in cd6c90c; `dp_display.c`
differs only in the `uke_mobile_event()` calls. MST, DSC, other adapters,
plugging or turning the connector during sleep, and POCO Pad X1 were not tested.
