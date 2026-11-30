#!/usr/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -Eeuo pipefail
export LC_ALL=C
tree=$(realpath -e "$1")
out=$(realpath -m "$2")
shift 2
assets=$(realpath -e "$(dirname -- "$0")")
patches=("$assets"/0001-msm-retain-uke-scanout-vmas.patch "$assets"/0002-msm-recheck-kms-vma-owner.patch)
[[ $# -gt 0 && $tree != "$out" ]]
cd "$tree"
(cd "$assets"; sha256sum -c --strict SHA256SUMS)
sha256sum -c --strict "$assets/pre-fb.sha256"
for patch in "${patches[@]}"; do git apply --check --whitespace=error "$patch"; done
backup=$(mktemp -d)
paths=(drivers/gpu/drm/msm/msm_gem.c drivers/gpu/drm/msm/msm_fb.c drivers/gpu/drm/msm/msm_drv.h drivers/gpu/drm/msm/disp/dpu1/dpu_plane.c)
for path in "${paths[@]}"; do
    [[ -f $path && ! -L $path ]]
    install -D -p -m "$(stat -c %a -- "$path")" -- "$path" "$backup/$path"
done
sha256sum "${paths[@]}" > "$backup/pre.sha256"
restore_sources() {
    local status=$? path
    trap - EXIT
    for path in "${paths[@]}"; do
        cp -p -- "$backup/$path" "$path" || status=44
    done
    if sha256sum -c --strict "$backup/pre.sha256"; then
        find "$backup" -depth -delete
    else
        status=44
        printf 'Parent source backup retained: %s\n' "$backup" >&2
    fi
    exit "$status"
}
trap restore_sources EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
for patch in "${patches[@]}"; do git apply --whitespace=error "$patch"; done
sha256sum -c --strict "$assets/post-fb.sha256"
receipt=$out/uke-msm-fb-lifetime
mkdir -p "$receipt"
cp "$backup/pre.sha256" "$receipt/pre.sha256"
sha256sum "${paths[@]}" > "$receipt/post.sha256"
bash "$assets/test-retention.sh" drivers/gpu/drm/msm/msm_fb.c drivers/gpu/drm/msm/disp/dpu1/dpu_encoder.c "$backup/fixture" | tee "$receipt/validation.txt"
bash "$assets/test-last-put.sh" drivers/gpu/drm/msm/msm_gem.c "$backup/last-put" | tee -a "$receipt/validation.txt"
"$@"
sha256sum -c --strict "$receipt/post.sha256"
objects=(drivers/gpu/drm/msm/msm_fb.o drivers/gpu/drm/msm/disp/dpu1/dpu_plane.o drivers/gpu/drm/msm/msm_gem.o)
for object in "${objects[@]}"; do
    llvm-readelf -h "$out/$object" | grep -E 'Machine:.*AArch64'
done
llvm-nm "$out/${objects[0]}" | grep -E ' [tT] msm_framebuffer_prepare_scanout$'
llvm-nm --undefined-only "$out/${objects[1]}" | grep -E ' U msm_framebuffer_prepare_scanout$'
(cd "$out"; sha256sum "${objects[@]}") > "$receipt/objects.sha256"
