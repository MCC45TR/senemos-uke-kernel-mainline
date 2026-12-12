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
The candidate caller owns allocation, synchronous submission and erasure.
It reserves one attempt per APM object before publication.

A relocatable link checks the candidate against the Q6APM member list with
an unresolved test transport. The module checks require the reader and
reject the encoder and test transport. Live submission requires an
authenticated DSP lifetime, prior trim, physical channel binding and
independent verification of the applied references and protection behavior.
