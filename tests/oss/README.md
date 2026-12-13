# Uke kernel inventory and measurements

Run the host checks from the checkout root.

```bash
bash tests/oss/test-readiness.sh
bash tests/oss/test-twt.sh
bash tests/power/test-residency.sh
bash tests/storage/test-ufs-queue.sh
bash tests/storage/test-ufs-window.sh
```

## Inventory

Set `expected` to the exact approved kernel release from the signed
package and select `parent` for the baseline or `candidate` for the assembly
including Sources652–655. Generate the standalone script on the build PC.

```bash
bash tests/oss/readiness.sh emit candidate "$expected" > inventory.sh
```

Review the generated file and run it with Bash as root on the approved
tablet. The checks require a healthy boot with matching active and next
slots, no pending switch and no concurrent package transaction. They
inspect kernel settings and currently bound devices. The candidate
profile additionally checks module metadata, the registered Xiaomi HID
driver and the ownership and mode of the battery snapshots. It does not
load modules, query battery firmware or require a paired stylus. Keep
cryptographic package and module verification in the delivery path.

## Sleep and storage

Run `bash uke-residency.sh capture` on the tablet twice, once on each side
of an ordinary transition. Save both outputs privately. Compare them
on the PC with `bash tests/power/uke-residency.sh compare suspend before after`.
For two snapshots with no required sleep transition use `interval`.
Compare only values within one boot. Per-CPU times are in microseconds.
Firmware ticks have no implied conversion to wall time. Missing evidence
remains unavailable. An unchanged counter cannot identify a wake source.

The storage test needs a quiet device window and sufficient free space.
Place `ufs-mcq.sh`, `ufs-window.inc` and `ufs-queue-check.awk` together and run
`bash ufs-mcq.sh` as root. The test preallocates a temporary 32 MiB regular
file, checks for one stable extent, filters a private trace to its read
range, and verifies complete block coverage and controller errors. It
removes its file and tracing instance on exit. Preserve the results
privately. Schedule physical transitions and sustained load separately.

For the extended read workload and runtime power counters see the
[storage checks](../storage/README.md).

## Wi-Fi firmware counters

With an approved candidate, run `bash twt.sh capture "$iface" "$expected"`
on Uke as root before and after normal use. Save each output privately.
The script queries the existing interface with ethtool. It does not scan,
join a network, request a TWT session or record peer addresses. Compare
on the PC with `bash tests/oss/twt.sh compare before after`.

The `twt_fw_*` fields are device-wide counts since driver initialization,
shared by interfaces. Compare only one device and boot. Each firmware
operation records status zero in `_ok` and nonzero in `_other`. A nonzero
code can include already enabled or peer teardown. An enable response
does not prove a negotiated dialog. An add response does not establish
that the dialog remains active or that it saves power. Check for an
increase in malformed records before interpreting the deltas.

## Camera callbacks

After applying the runtime layer to the matching production source tree,
run `bash tests/oss/test-flicker-ffi.sh "$tree"` on the PC. The host C test
calls the Rust entry points through the native camera header. It uses
synthetic calibration and callback responses only.

## Development RPMs

Run `bash tests/oss/test-local-dnf.sh "$latest" "$fingerprint_file"`
as a regular x86-64 user with DNF5 and user namespaces available. Use
the builder's saved signing fingerprint independently of the RPM pair.
The test verifies key trust, dependency handling and a complete offline
installation under a disposable root. It compares installed bytes with
the development output. It never boots the image or changes system trust.

## CDSP capabilities

On a PC with Clang, run `bash tests/oss/test-cdsp-abi.sh "$tree"` with
an ARM64 Linux source tree. The test checks the request number and the
layout of the capability query used by `ukectl firmware cdsp-probe`. It
does not execute donor scripts or contact a device. Older drivers can
interpret the first word as a domain selector even when the layout matches.
This test cannot establish DSP availability or compute accuracy.

## EVA replies

After applying the EVA runtime layer, run
`bash tests/oss/test-eva-hfi.sh "$tree"` on the PC with GCC and the address
and undefined behavior sanitizers. The test presents synthetic session events,
acknowledgements and DME completions to the production header. It checks
wrapped messages, incomplete writes and stale transaction IDs. An unrelated
event is ignored by this parser. No firmware is loaded and a successful test
does not establish a working EVA session or motion estimation accuracy.

## External module headers

Run `bash tests/oss/test-active-devel.sh PARENT_SPEC` with the cumulative
spec after the OSS runtime layer. Use
`packaging/rpm/kernel/include-active-devel.sh PARENT_SPEC SOURCES NEW_SPEC`
with an empty destination for Source614. The resulting spec exports
the development tree while the kernel patches are active. Its RPM check
verifies eight affected headers and compiles an ARM64 external module
with those interfaces.
