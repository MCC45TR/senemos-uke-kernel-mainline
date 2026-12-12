# ARM64 development builds on an x86-64 PC

Run the helper as a regular user on Linux with a prepared Uke Linux
7.3.8 source tree. Edit the prepared tree directly or pass the path to an
updated tree. Supply a matching ARM64 configuration and an existing
private parent directory on the same disk as the desired results.

```sh
JOBS=32 tools/build/pc-arm64.sh /path/to/linux /path/to/config /path/to/state
```

Use native x86-64 LLVM tools with the AArch64 target, Rust with library
sources, bindgen, libclang, and the normal host Kbuild dependencies.
Set `PATH`, `LIBCLANG_PATH` and `RUST_LIB_SRC` for the host toolchain
before starting. The default parallelism is the available CPU count
capped at 32. The helper uses out-of-tree Kbuild with a separate
`7.3.8-uke-local` ABI. It clears the initramfs path from the copied
configuration. It does not assemble boot images, submit RPMs or access
the tablet.

Each parent has a single locked `.senemos-arm64` directory. Reserve
32 GiB free before starting. The main compile stops if free space
drops to 24 GiB. Interrupted scratch is discarded on the next run.
Keep edits and other data outside this directory. A successful build
replaces `latest` with the Image, Uke DTB, stripped modules archive,
configuration, symbol maps, public signing certificate and SHA256SUMS.
A compile failure leaves the previous result available. The generated
private module key is discarded with the scratch files.

Run `tools/build/test-pc-arm64.sh /path/to/state` to exercise locking,
failed builds and replacement with a small synthetic tree.
