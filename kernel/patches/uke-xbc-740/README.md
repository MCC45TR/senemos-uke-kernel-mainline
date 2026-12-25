# SM7675 Android boot records on Linux 7.4

Use `stage.sh PARENT/uke-740 NEW/uke-740` on the build PC. It verifies
the original tree, prepares a separate tree, and checks that the init
change composes with the selected Recovery patch in both directions.
It updates only the affected source and verification manifests.

Use `check.sh PATCHED_LINUX ORIGINAL_LINUX` with the compiler environment
from the Senemos launcher. It extracts the helper, uses the kernel XBC
parser, and runs the same synthetic records on both trees with GCC and
Clang. The second argument is optional when checking only the new tree.

The extra case requires a single NUL terminator after the one-digit
keymaster scalar, three padding bytes and the eight ordered AVB fields.
It does not infer a board identity. The input checksum and upstream
parser still apply. No raw boot values are logged on rejection.
