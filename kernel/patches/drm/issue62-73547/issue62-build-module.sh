#!/usr/bin/bash
set -Eeuxo pipefail
export LC_ALL=C
trap 'printf "Issue62 module build failed at line %s: %s\n" "$LINENO" "$BASH_COMMAND" >&2' ERR
tree=$(realpath -e "$1")
out=$(realpath -m "$2")
config=$(realpath -e "$3")
symvers=$(realpath -e "$4")
patch=$(realpath -e "$5")
jobs=$6
recheck=$(realpath -e "$7")
cd "$tree"
mkdir -p "$out"
export ARCH=arm64 LLVM=1 LLVM_IAS=1
cp "$config" "$out/.config"
# Resolve every original setting with the pinned release compiler.
make --no-print-directory O="$out" LOCALVERSION=-47 olddefconfig
grep -E '^(CONFIG_|# CONFIG_)' "$config" | sort > "$out/issue62-expected.config"
grep -E '^(CONFIG_|# CONFIG_)' "$out/.config" | sort > "$out/issue62-resolved.config"
diff -u "$out/issue62-expected.config" "$out/issue62-resolved.config"
grep -Fx CONFIG_DRM_MSM=m "$out/.config"
release=$(make --no-print-directory -s O="$out" LOCALVERSION=-47 kernelrelease)
printf 'Resolved kernel release: <%s>\n' "$release"
[[ $release == 7.3.5-47 ]]
make --no-print-directory O="$out" LOCALVERSION=-47 -j"$jobs" modules_prepare
cp "$symvers" "$out/Module.symvers"
sha256sum "$config" "$symvers" "$patch" "$recheck" > "$out/issue62-inputs.sha256"
sha256sum drivers/gpu/drm/msm/msm_fb.c drivers/gpu/drm/msm/msm_gem.c > "$out/issue62-preimage.sha256"
for candidate in "$patch" "$recheck"; do
    git apply --check --whitespace=error "$candidate"
    git apply --whitespace=error "$candidate"
done
sha256sum drivers/gpu/drm/msm/msm_fb.c drivers/gpu/drm/msm/msm_gem.c > "$out/issue62-postimage.sha256"
bash "$(dirname "$recheck")/test-last-put.sh" drivers/gpu/drm/msm/msm_gem.c "$out/issue62-last-put"
# Build the actual in-tree MSM target (not an external-module path).
# Kbuild's single-module modpost reads the pinned Module.symvers.
awk -F '\t' '$3!="drivers/gpu/drm/msm/msm"' "$symvers" > "$out/issue62-kernel-symbols.symvers"
cp scripts/Makefile.modpost "$out/issue62-Makefile.modpost.original"
bash "$(dirname "$recheck")/issue62-modpost-input.sh" scripts/Makefile.modpost
make --no-print-directory O="$out" LOCALVERSION=-47 -j"$jobs" UKE_ISSUE62_SYMVERS="$out/issue62-kernel-symbols.symvers" drivers/gpu/drm/msm/msm.ko
cp "$out/issue62-Makefile.modpost.original" scripts/Makefile.modpost
diff -u <(awk -F '\t' '$3=="drivers/gpu/drm/msm/msm"' "$symvers" | sort) <(sort "$out/modules-only.symvers")
module="$out/drivers/gpu/drm/msm/msm.ko"
test -s "$module"
llvm-readelf -h "$module" | grep -E 'Machine:.*AArch64'
modinfo -F vermagic "$module"
[[ $(modinfo -F vermagic "$module") == '7.3.5-47 SMP preempt mod_unload aarch64' ]]
[[ -z $(modinfo -F signer "$module") ]]
llvm-nm -u "$module" | awk '$1=="U" {print $2}' | sort -u > "$out/issue62-imports.txt"
awk '{print $2}' "$symvers" | sort -u > "$out/issue62-exported.txt"
comm -23 "$out/issue62-imports.txt" "$out/issue62-exported.txt" > "$out/issue62-missing.txt"
test ! -s "$out/issue62-missing.txt"
sha256sum "$module" > "$out/issue62-module.sha256"
for candidate in "$recheck" "$patch"; do
    git apply --reverse --check --whitespace=error "$candidate"
    git apply --reverse --whitespace=error "$candidate"
done
sha256sum -c --strict "$out/issue62-preimage.sha256"
