#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
# Private build tree only. Preserve the provisioning and unified proof links.
set -euo pipefail
tree=$(realpath -e "$1")
layer=$(realpath -e "$2")
shift 2
[[ $# -gt 0 && $layer == "$tree/native-generated/uke-740/recovery" ]]
cd "$tree"
proof=$tree/native-generated/uke-unified-boot-proof
hook=packaging/rpm/kernel/with-unified-boot-proof.sh
digest=fea3a6c13f54bdae319c47c549a9560093fa3504817f4acbfd6687a88569728f
(cd "$layer"; sha256sum --strict --quiet -c SHA256SUMS)
sha256sum --strict -c "$layer/preimage.sha256"
echo "$digest  $proof/$hook" | sha256sum --strict -c -
git -C "$proof" apply --check --whitespace=error "$layer/hook.patch"
git apply --check --whitespace=error "$layer/change.patch"
work=$(mktemp -d "$proof/.recovery.XXXXXXXX")
cp -p "$proof/$hook" "$work/parent"
applied=false
restore() {
    local rc=$?
    trap - EXIT
    mv -T "$work/parent" "$proof/$hook" || rc=1
    if [[ $applied == true ]]; then
        if [[ -f $work/zero ]]; then mv -T "$work/zero" init/uke-recovery-pin.h || rc=1; fi
        git apply --reverse "$layer/change.patch" || rc=1
    fi
    echo "$digest  $proof/$hook" | sha256sum --strict -c - || rc=1
    sha256sum --strict -c "$layer/preimage.sha256" || rc=1
    rmdir "$work" || rc=1
    exit "$rc"
}
trap restore EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
git apply --whitespace=error "$layer/change.patch"
applied=true
sha256sum --strict -c "$layer/postimage.sha256"
cp -p init/uke-recovery-pin.h "$work/zero"
git -C "$proof" apply --whitespace=error "$layer/hook.patch"
bash -n "$proof/$hook"
"$@"
# Fail if the parent ever stops using this hook.
grep -Eq '^#define UKE_RECOVERY_BYTES [1-9][0-9]*U$' init/uke-recovery-pin.h
grep -v ' init/uke-recovery-pin.h$' "$layer/postimage.sha256" | sha256sum --strict -c -
