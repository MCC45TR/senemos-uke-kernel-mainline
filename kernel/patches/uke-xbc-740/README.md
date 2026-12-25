# SM7675 Android boot records on Linux 7.4

Use `stage.sh PARENT/uke-740 NEW/uke-740 OLD_ABI NEW_ABI` on the build PC. It verifies
the original tree, prepares a separate tree, and checks that the init
change composes with the selected Recovery patch in both directions.
It updates the affected source, verification manifests and both ABI checks.
Use consecutive ABI names such as `7.4.0-8-unstable` and `7.4.0-9-unstable`.

Use `check.sh PATCHED_LINUX ORIGINAL_LINUX` with the compiler environment
from the Senemos launcher. It extracts the helper, uses the kernel XBC
parser, and runs the same synthetic records on both trees with GCC and
Clang. The second argument is optional when checking only the new tree.

The extra case requires a single NUL terminator after the one-digit
keymaster scalar, three padding bytes and the eight ordered AVB fields.
It does not infer a board identity. The input checksum and upstream
parser still apply. No raw boot values are logged on rejection.

Before starting a full build, run
`check-abi.sh SPEC NEW/uke-740 WORKER/kernel/packaging/rpm/kernel/deploy-control`.
The production worker is separate from the source archive. Its signed tree
and installed inventory checks must pin the same release as the spec,
build wrapper and touch verifier.
