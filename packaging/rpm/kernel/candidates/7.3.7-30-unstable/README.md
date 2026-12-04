# Linux 7.3.7-30 unstable source

The Uke development repository published signed Fedora Rawhide AArch64 packages.
[COPR build 11437390](https://copr.fedorainfracloud.org/coprs/build/11437390/).

The optional CoreSight CPU trace can be enabled with the
`uke_cpu_trace=1` CoreSight module parameter. The POCO Pad X1 route uses the on-chip ETF
and preserves the boot-time autoload policy.

The exact signed source RPM recipe, the new Source591 input and the complete
281-member manifest are recorded relative to Linux 7.3.7-29 unstable.
Reproduce Source591 from the repository root with the following command.

```sh
bash packaging/rpm/kernel/inputs/pack-uke-coresight-cpu-737.sh --published-epoch 1796423465 > uke-coresight-cpu-737.tar.xz
```
