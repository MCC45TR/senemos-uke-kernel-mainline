// SPDX-License-Identifier: GPL-2.0-only
#define MIB (1024UL * 1024UL)

int main(void)
{
	struct vfsmount mount = { 1 };
	struct drm_device uke = { &mount }, plain = { NULL };
	const u32 modes[] = { MSM_BO_WC, MSM_BO_CACHED, MSM_BO_UNCACHED,
			      MSM_BO_CACHED_COHERENT, 0 };
	struct vfsmount *old;

	assert(uke_gem_large_folios && uke_gem_wc_folios);
	old = msm_gem_backing_mount(&uke, 80 * MIB, MSM_BO_WC);
	assert(old == &mount);
	assert(msm_gem_backing_mount(&uke, 112 * MIB, MSM_BO_WC) == old);
	assert(!msm_gem_backing_mount(&uke, 112 * MIB + 1, MSM_BO_WC));
	assert(!msm_gem_backing_mount(&uke, 112 * MIB - 1, MSM_BO_WC));
	assert(!msm_gem_backing_mount(&uke, 114 * MIB, MSM_BO_WC));
	assert(msm_gem_backing_mount(&uke, 56 * MIB, MSM_BO_WC) == old);
	assert(!msm_gem_backing_mount(&uke, 56 * MIB - 1, MSM_BO_WC));
	assert(!msm_gem_backing_mount(&uke, 56 * MIB + 1, MSM_BO_WC));
	assert(!msm_gem_backing_mount(&uke, SIZE_MAX, MSM_BO_WC));
	assert(!msm_gem_backing_mount(&uke, 56 * MIB, MSM_BO_WC | (1U << 31)));
	for (int state = 0; state < 4; state++) {
		uke_gem_large_folios = !!(state & 1);
		uke_gem_wc_folios = !!(state & 2);
		for (size_t i = 0; i < sizeof(modes) / sizeof(*modes); i++) {
			for (u32 f = 0; f < 8; f++) {
				u32 flags = modes[i] | f;

				for (size_t n = 0; n <= 128 * MIB; n += 4096) {
					bool legacy = n >= 2 * MIB && n <= 32 * MIB &&
						      !(flags & MSM_BO_NO_SHARE);
					bool wc = state == 3 && flags == MSM_BO_WC &&
						  n >= 34 * MIB && n <= 112 * MIB &&
						  n % (2 * MIB) == 0;
					bool on = (legacy && (state & 1)) || wc;

					assert(msm_gem_backing_mount(&uke, n, flags) ==
					       (on ? &mount : NULL));
					assert(!msm_gem_backing_mount(&plain, n, flags));
				}
			}
		}
	}
	uke_gem_wc_folios = false;
	assert(!msm_gem_backing_mount(&uke, 112 * MIB, MSM_BO_WC));
	assert(!msm_gem_backing_mount(&uke, 80 * MIB, MSM_BO_WC));
	assert(msm_gem_backing_mount(&uke, 32 * MIB, MSM_BO_WC) == old);
	return 0;
}
