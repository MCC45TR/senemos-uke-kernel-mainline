# Uke unstable kernel module development

The `senemos-uke-linux-kernel-mainline-unstable-devel` RPM contains the
configuration, generated ARM64 headers and `Module.symvers` from the matching
kernel build. Use the full release shown by `uname -r` on the target Uke
tablet.

The kernel COPR publishes the development RPM in the Rawhide AArch64
results. The RPM is architecture-independent and can be installed on a
Fedora x86_64 workstation. Download the `-devel` RPM for the target release,
ensure the Uke development COPR key is enrolled in the workstation RPM trust
store, and install it with signature checking enabled.

```sh
sudo dnf --setopt=localpkg_gpgcheck=1 install ./senemos-uke-linux-kernel-mainline-unstable-devel-*.noarch.rpm
```

Run the following from the module directory. Set `release` to the target
tablet's release. Choose a new build directory the first time and reuse it for
later module builds against that release.

```sh
release=7.3.8-8-unstable
build_dir="$HOME/uke-kbuild-$release"
"/usr/src/kernels/$release/prepare-host" "$build_dir"
make -C "$build_dir" ARCH=arm64 LLVM=1 M="$PWD" modules
```

Use the Clang version recorded in the supplied `.config` when available.
The prepared directory also contains the upstream `scripts/sign-file`
tool. A module must be signed with a key trusted by the target kernel before
it can be loaded.
