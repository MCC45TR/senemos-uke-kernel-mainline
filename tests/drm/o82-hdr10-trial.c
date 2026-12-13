/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "uke-o82-hdr-format.h"

#define DRM_MODE_COLORIMETRY_DEFAULT 0
#define DRM_MODE_COLORIMETRY_BT2020_RGB 9
#define HDMI_EOTF_TRADITIONAL_GAMMA_SDR 0
#define HDMI_EOTF_SMPTE_ST2084 2

struct dpu_crtc_state {
	bool o82_bt2020;
	bool o82_pq;
};

struct hdr_output_metadata {
	unsigned int metadata_type;
	struct {
		unsigned char eotf;
		unsigned char metadata_type;
	} hdmi_metadata_type1;
};

struct drm_property_blob {
	unsigned int length;
	const void *data;
};

struct drm_connector_state {
	unsigned int colorspace;
	const struct drm_property_blob *hdr_output_metadata;
};

#include "actual-wire.inc"

#define GFP_KERNEL 0
struct device_node { bool available, hdr10; };
struct device { struct device_node *of_node; };
struct platform_device { struct device dev; };
struct dpu_o82_profiles { bool loaded; };
struct dpu_o82_color_input { int unused; };
struct dpu_o82_color {
	struct dpu_o82_profiles profiles;
	int lock;
	bool hdr10;
};
struct dpu_kms {
	struct dpu_o82_color *o82_color;
	void *o82_regdma;
	struct platform_device *pdev;
};

static char *o82_color_profile;
static bool o82_hdr10_trial;
static struct device_node panel36 = { .available = true };
static struct device_node panel42;
static int load_error, select_error, input_error, warnings, frees;

static struct device_node *find_panel(const char *compatible)
{
	if (!strcmp(compatible, "xiaomi,o82-36-02-0a"))
		return &panel36;
	assert(!strcmp(compatible, "xiaomi,o82-42-02-0b"));
	return &panel42;
}

#define for_each_compatible_node(node, type, compatible) \
	for ((void)(type), (node) = find_panel(compatible); (node); (node) = NULL)
#define of_device_is_available(node) ((node)->available)
#define mutex_init(lock) (*(lock) = 0)

static bool of_property_read_bool(const struct device_node *node, const char *name)
{
	assert(!strcmp(name, "xiaomi,o82-static-hdr10"));
	return node && node->hdr10;
}

static void *devm_kzalloc(struct device *dev, size_t size, unsigned int flags)
{
	assert(dev && !flags);
	return calloc(1, size);
}

static void devm_kfree(struct device *dev, void *managed)
{
	assert(dev);
	++frees;
	free(managed);
}

static void dev_warn(struct device *dev, const char *message, int error)
{
	assert(dev && message && error < 0);
	++warnings;
}

static int dpu_o82_profiles_load(struct dpu_o82_profiles *profile, struct device *dev,
				 unsigned int panel)
{
	assert(dev && panel == 0x36);
	profile->loaded = !load_error;
	return load_error;
}

static int dpu_o82_profiles_select(struct dpu_o82_profiles *profile, const char *name)
{
	assert(profile->loaded && !strcmp(name, "standard_P3"));
	return select_error;
}

static int dpu_o82_profiles_input(const struct dpu_o82_profiles *profile,
				  unsigned int wide, unsigned int pq,
				  struct dpu_o82_color_input *input)
{
	assert(profile->loaded && wide == 1 && pq == 1 && input);
	return input_error;
}

static void dpu_o82_profiles_unload(struct dpu_o82_profiles *profile)
{
	assert(profile->loaded);
	profile->loaded = false;
}

#include "actual-init.inc"

static void check_profile_init(void)
{
	struct device_node dpu = { 0 };
	struct platform_device pdev = { .dev.of_node = &dpu };
	struct dpu_kms kms = { .o82_regdma = &pdev, .pdev = &pdev };

	assert(!dpu_o82_color_init(&kms) && !kms.o82_color);
	o82_color_profile = "standard_P3";
	load_error = -ENOENT;
	assert(dpu_o82_color_init(&kms) == -ENOENT && !kms.o82_color);
	assert(frees == 1 && !warnings);
	o82_hdr10_trial = true;
	assert(!dpu_o82_color_init(&kms) && !kms.o82_color);
	assert(frees == 2 && warnings == 1);
	load_error = 0;
	select_error = -EOPNOTSUPP;
	assert(!dpu_o82_color_init(&kms) && !kms.o82_color);
	assert(frees == 3 && warnings == 2);
	select_error = 0;
	input_error = -EINVAL;
	assert(!dpu_o82_color_init(&kms) && !kms.o82_color);
	assert(frees == 4 && warnings == 3);
	input_error = 0;
	assert(!dpu_o82_color_init(&kms) && kms.o82_color && kms.o82_color->hdr10);
	dpu_o82_profiles_unload(&kms.o82_color->profiles);
	devm_kfree(&pdev.dev, kms.o82_color);
	kms.o82_color = NULL;
	o82_hdr10_trial = false;
	o82_color_profile = NULL;
	dpu.hdr10 = true;
	assert(!dpu_o82_color_init(&kms) && kms.o82_color && kms.o82_color->hdr10);
	dpu_o82_profiles_unload(&kms.o82_color->profiles);
	devm_kfree(&pdev.dev, kms.o82_color);
	kms.o82_color = NULL;
	panel42.available = true;
	assert(dpu_o82_color_init(&kms) == -ENODEV && !kms.o82_color);
}

static void check_edid(bool hdr10)
{
	unsigned char edid[O82_HDR_EDID_SIZE];
	const unsigned char *cta = edid + 128;

	assert(o82_color_make_edid(edid, O82_COLOR_P3, hdr10));
	assert(edid[126] == 2 && cta[0] == 2 && cta[1] == 3);
	for (unsigned int block = 0; block < 3; block++) {
		unsigned int sum = 0;

		for (unsigned int offset = 0; offset < 128; offset++)
			sum += edid[128 * block + offset];
		assert(!(sum & 255));
	}
	if (hdr10) {
		assert(cta[2] == 15);
		assert(cta[4] == 0xe3 && cta[5] == 5 && cta[6] == 0x80);
		assert(cta[8] == 0xe6 && cta[9] == 6 && cta[10] == 5);
	} else {
		assert(cta[2] == 4 && !cta[4] && !cta[8]);
	}
}

int main(void)
{
	struct dpu_crtc_state crtc = { 0 };
	struct drm_connector_state conn = { 0 };
	struct hdr_output_metadata metadata = {
		.hdmi_metadata_type1.eotf = HDMI_EOTF_SMPTE_ST2084,
	};
	struct drm_property_blob blob = { sizeof(metadata), &metadata };

	assert(!o82_wire_state(&crtc, &conn, false));
	assert(!crtc.o82_bt2020 && !crtc.o82_pq);
	conn.hdr_output_metadata = &blob;
	assert(o82_wire_state(&crtc, &conn, true) == -EOPNOTSUPP);
	conn.colorspace = DRM_MODE_COLORIMETRY_BT2020_RGB;
	assert(o82_wire_state(&crtc, &conn, false) == -EOPNOTSUPP);
	assert(!o82_wire_state(&crtc, &conn, true));
	assert(crtc.o82_bt2020 && crtc.o82_pq);
	blob.length--;
	assert(o82_wire_state(&crtc, &conn, true) == -EINVAL);
	blob.length++;
	metadata.hdmi_metadata_type1.eotf = 3;
	assert(o82_wire_state(&crtc, &conn, true) == -EOPNOTSUPP);
	metadata.hdmi_metadata_type1.eotf = HDMI_EOTF_TRADITIONAL_GAMMA_SDR;
	assert(!o82_wire_state(&crtc, &conn, false));
	assert(crtc.o82_bt2020 && !crtc.o82_pq);
	metadata.metadata_type = 1;
	assert(o82_wire_state(&crtc, &conn, true) == -EOPNOTSUPP);
	check_edid(false);
	check_edid(true);
	check_profile_init();
	puts("O82 HDR10 trial: PQ admission and advertised BT.2020/SDR states passed.");
	puts("O82 HDR10 trial: missing, refused and incomplete profiles leave SDR available.");
	return 0;
}
