# Uke DPU DSPP reservation follow-up (Linux 7.3.6)

Date: 29 November 2026.

## Problem

`dpu_crtc_get_topology()` requests DSPPs only while CTM or GAMMA_LUT is set.
On a CRTC without DSPPs, `dpu_crtc_check_mode_changed()` therefore turns the
first non-identity CTM or GAMMA_LUT into a full modeset:

- without `DRM_MODE_ATOMIC_ALLOW_MODESET` the commit fails with `-EINVAL`;
- with it, the DSI pipeline is torn down and the O82 panel is powered off and
  on again, so the screen goes blank.

Every modeset without colour state leaves the CRTC without DSPPs, so the next
colour enable hits this.

On 7.3.6-2 the same full modeset showed up as a two-second blank after about
one wake in four (8 of 33 panel enables), when KWin applied colour state.
7.3.6-32 skips identity gamma tables, which removes that particular trigger,
but any non-identity CTM or GAMMA_LUT still needs a modeset.

## Change

`01-dpu-keep-dspps-attached.patch` requests DSPPs on every resource
assignment and retries without them if the mixers that have DSPPs are taken.
A CRTC that has DSPPs attached only reprograms PCC and GC. Unused DSPPs stay
in bypass, as programmed on the modeset.

The series applies without fuzz at the point where `build-payload.sh` runs in
the 7.3.6-32 recipe, after all other layers. It touches
`drivers/gpu/drm/msm/disp/dpu1/dpu_crtc.c` only and does not change the
default build recipe.

## Validation

Device: Xiaomi Pad 7 (uke), Fedora Rawhide KDE singleboot, kernel 7.3.6-32
with this patch and the UFS MCQ series (unofficial
[COPR build 11404382](https://copr.fedorainfracloud.org/coprs/build/11404382/)).
That build also had a test-only module parameter to switch the new reservation
off at runtime; it is not part of this layer.

A small libdrm client (desktop stopped) switched the DSI pipeline off and on,
then set and cleared a non-identity CTM and a non-identity 1024-entry
GAMMA_LUT. Panel power cycles were counted from the O82 PHY cold-start log
line.

| | Without the change | With the change |
|---|---|---|
| DSPPs after the modeset | none (LM_0, LM_1) | DSPP_0, DSPP_1 |
| 12 set/clear commits, no ALLOW_MODESET | 6 accepted, every set rejected with `-EINVAL` | 12 accepted, 4 to 8 ms each |
| First CTM set with ALLOW_MODESET | 769 ms, full modeset, panel power cycle | 3.8 ms, no modeset |
| Panel power cycles in that run | 3 | 1 (the initial modeset) |

After the change, nine power-key wakes under KWin powered the panel on once
each.

## Limits

- On SM7675 only LM_0 to LM_2 have a DSPP. The panel now uses LM_0 and LM_1,
  so a second display gets LM_2, or the LM_2/LM_3 pair without two DSPPs. A
  two-mixer external mode therefore cannot use colour management while the
  panel holds its DSPPs. This was already the case whenever the panel used
  colour management.
- External DisplayPort was not tested.
- The upstream discussion is in Beat M. Liechti's "drm/msm: fix CTL/LM swap
  on color management changes" (v2, freedreno, November 2026), which this
  layer is compatible with.

## Development note

The analysis, patch and tests were prepared with the AI assistant Claude Code
(Anthropic) and reviewed by the submitter.
