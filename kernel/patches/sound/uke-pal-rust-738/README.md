# Uke FS19xx playback calibration

The read-only ALSA control `FS19xx PAL Input Format` checks four staged
position masks and four 24-byte host records. A privileged read returns
`Compatible` or `Incompatible` for valid runtime states. The control returns
`Unavailable` without CAP_SYS_RAWIO, during staging, on removal or after a
fault. The Rust check borrows the records under the provisioning mutex and
returns a boolean. It has no PCM callback, DSP transport or userspace service.
The result cannot qualify speaker gain or confirm DSP calibration.

Use `packaging/rpm/kernel/include-pal-rust.sh PARENT_SPEC SOURCES NEW_SPEC`
to add the source to a cumulative 7.3.8 recipe. The build tests the control
and a separate 36-byte encoder using synthetic records. The encoder writes
the parameter and its four alignment bytes directly into the test packet.
Before reserving the only attempt it checks the family, model class,
coefficient, divisor and initial resistance range on all four lanes.
The isolated encoder also checks the four-channel class registration
order and the five initial parameter block headers. These checks cover
the authenticated staged preset only. A later readback that differs
from the initial one cannot authorize another attempt.
The candidate caller owns allocation, synchronous submission and erasure.
It reserves one attempt per APM object before publication.

A relocatable link checks the candidate against the Q6APM member list with
an unresolved test transport. The module checks require the reader and
reject the encoder and test transport. Live submission requires an
authenticated DSP lifetime, prior trim, physical channel binding and
independent verification of the applied references and protection behavior.

## Comparing the last coil estimates

During protected playback, a privileged read of the existing
`FS19xx DSP Coil Temperature Q12` control updates two aggregate results
in `FS19xx Last Coil Match` in this order.

1. The first compares all four resistance estimates with the staged
   references and with the authenticated preset in the same order.
2. The second compares all four temperatures with the stock integer
   equation evaluated on each estimate for each set of references.
   An unsupported coefficient or arithmetic range disables this result.

Each result is `Staged only`, `Preset only`, `Both` or `Neither`.
Reading the comparison sends no DSP request. Both items report
`Unavailable` without a valid sample, sufficient privileges and a live
protected graph. Failed reads and protection faults invalidate the result.

Estimates can change with model history and different references can
produce identical temperatures. The results cannot identify the first
calibration command, establish trim or authorize a volume increase.

## Reading the current model references

During protected playback, a read of `FS19xx DSP R25 Match` with
CAP_SYS_RAWIO requests one fixed RX parameter. The Rust reader compares
the four reference words in the reply directly with the staged and preset
values in channel order. It reports one category for the complete set,
using the same names as the coil comparison. It exposes no raw references.
An incomplete reply, a timeout or a change of protection generation gives
`Unavailable`. There is no periodic request or PCM hook.

This query checks reference values only. It cannot establish physical
speaker routing, verify the applied trim or qualify a gain change.

The privileged `FS19xx Factory R25 Separation` reports whether any
staged word equals its corresponding preset word, or any two staged
words coincide. Distinct targets cannot establish physical wiring.
When idle and provisioned, setting `FS19xx Probe Next Prepare` to one
requests one fixed reference GET after graph preparation and successful
protected mute. Zero cancels a pending request. During that playback,
`FS19xx Prepared R25 Match` reports the pre-START result. Compare with
`FS19xx DSP R25 Match` for a fresh running observation. The controls
do not export samples or reference words, change calibration or admit
a higher gain. A missing or stale result is unavailable.
