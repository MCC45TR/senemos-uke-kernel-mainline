#!/usr/bin/bash
set -Eeuo pipefail
file=$1
test "$(grep -Fxc 'missing-input := vmlinux.o' "$file")" = 1
sed -i '/^missing-input := vmlinux.o$/c\ifdef UKE_ISSUE62_SYMVERS\nmodpost-args += -i $(UKE_ISSUE62_SYMVERS)\nmodpost-deps += $(UKE_ISSUE62_SYMVERS)\nelse\nmissing-input := vmlinux.o\nendif' "$file"
