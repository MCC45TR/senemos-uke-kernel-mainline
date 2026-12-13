// SPDX-License-Identifier: BSD-3-Clause-Clear
static bool fail_alloc;
static int fail_vdev = -1;
static unsigned int starts[4], stops[4];
static struct wmi_pno_scan_req last;

static int ath11k_wmi_wow_config_pno(struct ath11k *ar, u32 id,
				     struct wmi_pno_scan_req *pno)
{
	assert(ar->conf_mutex && id < 4);
	if (pno->enable) {
		assert(id == pno->vdev_id);
		starts[id]++;
		last = *pno;
	} else {
		stops[id]++;
	}
	return (int)id == fail_vdev ? -EIO : 0;
}
