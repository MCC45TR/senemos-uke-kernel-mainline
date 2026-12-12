# Uke FS19xx playback calibration encoder

This kernel source layer provides a build-only Q6APM integration check.
It adds no device interface or userspace component. The shipped Q6APM
object list and speaker gain policy stay unchanged.

The Rust entry point borrows four host positions and four 24-byte records
while the existing provisioning mutex is held. It writes directly into
the in-band parameter body, with 36 payload bytes and four alignment bytes.
The caller owns the packet allocation, synchronous submission and erasure.
The encoder reserves one attempt per APM object before publication.
A new graph, a new host transaction or a timeout cannot renew that attempt.

Use `packaging/rpm/kernel/include-pal-rust.sh PARENT_SPEC SOURCES NEW_SPEC`
to add the source to a cumulative 7.3.8 recipe. The build runs the synthetic
packet tests and compiles two isolated Kbuild objects. A relocatable link
uses the Q6APM member list and an unresolved test transport. The package
check rejects either candidate symbol in the production module.

Live integration requires an authenticated DSP lifetime, prior trim,
physical channel binding and independent verification of the applied
references and protection behavior. An APM object alone establishes none
of these properties. The layer exposes no runtime switch.
