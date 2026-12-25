# Linux 7.4.0-9 for Uke

This development revision uses Linux 7.4 and the Uke Dev kernel ABI.
The 7.3.x branch retains the 7.3.9-72 Stable recipe. The 7.4 build
starts with the 7.3.9-71 composition and ports its sources to 7.4
before applying the subsequent EVA, factory record, CAMSS, FastRPC,
GEM and Recovery layers. Use the spec here for the exact order.

The source RPM input list is in `inputs.sha256`. The `layer` directory
is the corresponding O82 driver layer. The `uke-740/files` tree holds
the 918 release inputs at their overlay paths. Run these checks from
this directory to verify the files before later patches.

```sh
(cd uke-740/files && sha256sum --check --strict --quiet ../port.sha256)
for name in eva persist io gem
do
    (cd "uke-740/$name" && sha256sum --check --strict --quiet SHA256SUMS) || exit 1
done
```

The source checkout excludes upstream archives, binary packages, the
Recovery runtime and both binary header templates. Use the matching
trusted build inputs with the hashes in `uke-740/recovery/SHA256SUMS`
for a complete package build. Never replace missing inputs with zeroes.
The normal kernel package does not authorize writing a Recovery partition.

See [driver checks](../../../../../kernel/patches/uke-check-740/)
and [boot record validation](../../../../../kernel/patches/uke-xbc-740/).
