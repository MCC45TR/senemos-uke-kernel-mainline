/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#define UKE_INIT
#include "uke-root-selector.h"

#define HEX32 "0123456789abcdef0123456789abcdef"
#define HEX64 HEX32 HEX32
#define HEX128 HEX64 HEX64

static void rejects(const char *original, size_t capacity, const char *handoff, size_t bytes)
{
	char line[768];
	size_t size = strlen(original) + 1;

	assert(size <= sizeof(line) && capacity <= sizeof(line));
	memcpy(line, original, size);
	assert(uke_select_root(line, capacity, handoff, bytes) == -1);
	assert(!memcmp(line, original, size));
}

int main(void)
{
	const char live[] = "androidboot.mode=charger "
		"senemos.root=userdata root=PARTLABEL=userdata "
		"androidboot.verifiedbootstate=orange androidboot.vbmeta.device_state=unlocked "
		"androidboot.flash.locked=0 androidboot.veritymode=enforcing "
		"androidboot.veritymode.managed=yes androidboot.vbmeta.invalidate_on_error=yes "
		"androidboot.slot_suffix=_a androidboot.bootdevice=1d84000.ufshc "
		"androidboot.boot_devices=soc/1d84000.ufshc androidboot.hardware=qcom "
		"androidboot.boot_part_uuid=01234567-89ab-cdef-0123-456789abcdef "
		"androidboot.vbmeta.digest=" HEX64 " androidboot.vbmeta.size=10688 "
		"androidboot.vbmeta.hash_alg=sha256 "
		"androidboot.force_normal_boot=1 androidboot.unknown=unknown";
	char line[768] = UKE_UNIFIED_BOOTARGS " regulator_ignore_unused console=ttyAMA0";
	const char expected[] = UKE_UNIFIED_BOOTARGS " regulator_ignore_unused console=ttyAMA0 "
		"androidboot.slot_suffix=_a androidboot.bootdevice=1d84000.ufshc "
		"androidboot.boot_devices=soc/1d84000.ufshc "
		"androidboot.boot_part_uuid=01234567-89ab-cdef-0123-456789abcdef "
		"androidboot.hardware=qcom "
		"androidboot.mode=charger androidboot.verifiedbootstate=orange "
		"androidboot.flash.locked=0 androidboot.veritymode=enforcing androidboot.veritymode.managed=yes "
		"androidboot.vbmeta.device_state=unlocked androidboot.vbmeta.hash_alg=sha256 "
		"androidboot.vbmeta.size=10688 androidboot.vbmeta.digest=" HEX64 " "
		"androidboot.vbmeta.invalidate_on_error=yes androidboot.force_normal_boot=1";
	const char sha512[] = "androidboot.slot_suffix=_b androidboot.vbmeta.hash_alg=sha512 "
		"androidboot.vbmeta.digest=" HEX128;
	const char partial[] = "androidboot.slot_suffix=_b androidboot.vbmeta.size=10688";
	const char legacy[] = "rdinit=/usr/lib/systemd/systemd root=PARTLABEL=linux "
		"rootfstype=ext4,f2fs,xfs,btrfs panic=0";
	const char legacy_userdata[] = "senemos.root=userdata androidboot.slot_suffix=_b msm.o82_vrr_test_min_hz=30";
	const char *verity_modes[] = { "enforcing", "eio", "logging", "disabled" };
	const char *bad_handoff[] = {
		"", "androidboot.slot_suffix=_x", "androidboot.slot_suffix=_a androidboot.slot_suffix=_a",
		"androidboot.slot_suffix=_b androidboot.mode=bad;value",
		"androidboot.slot_suffix=_a androidboot.verifiedbootstate=unknown",
		"androidboot.slot_suffix=_a androidboot.flash.locked=2",
		"androidboot.slot_suffix=_a androidboot.flash.locked=1 androidboot.flash.locked=0",
		"androidboot.slot_suffix=_a androidboot.veritymode=permissive",
		"androidboot.slot_suffix=_a androidboot.veritymode=eio androidboot.veritymode=enforcing",
		"androidboot.slot_suffix=_a androidboot.veritymode.managed=no",
		"androidboot.slot_suffix=_a androidboot.vbmeta.invalidate_on_error=0",
		"androidboot.slot_suffix=_b androidboot.vbmeta.device_state=other",
		"androidboot.slot_suffix=_b androidboot.force_normal_boot=2",
		"androidboot.slot_suffix=_a androidboot.hardware=",
		"androidboot.slot_suffix=_a androidboot.hardware=aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",
		"androidboot.slot_suffix=_a androidboot.bootdevice=foo androidboot.bootdevice=bar",
		"androidboot.slot_suffix=_a androidboot.boot_part_uuid=01234567.89ab-cdef-0123-456789abcdef",
		"androidboot.slot_suffix=_a androidboot.boot_part_uuid=01234567-89ab-cdef-0123-456789abcdeg",
		"androidboot.slot_suffix=_a androidboot.vbmeta.hash_alg=sha384",
		"androidboot.slot_suffix=_a androidboot.vbmeta.size=0",
		"androidboot.slot_suffix=_a androidboot.vbmeta.size=+10688",
		"androidboot.slot_suffix=_a androidboot.vbmeta.size=18446744073709551616",
		"androidboot.slot_suffix=_a androidboot.vbmeta.digest=" HEX32,
		"androidboot.slot_suffix=_a androidboot.vbmeta.digest=" HEX32 "z123456789abcdef0123456789abcdef",
		"androidboot.slot_suffix=_a androidboot.vbmeta.hash_alg=sha256 androidboot.vbmeta.digest=" HEX128,
		"androidboot.slot_suffix=_a androidboot.vbmeta.size=10688 androidboot.vbmeta.size=10688",
	};
	const char *bad_built_in[] = {
		UKE_UNIFIED_BOOTARGS " root=PARTLABEL=linux",
		UKE_UNIFIED_BOOTARGS " rootfstype=ext4",
		UKE_UNIFIED_BOOTARGS " rootflags=rw",
		UKE_UNIFIED_BOOTARGS " rdinit=/init",
		UKE_UNIFIED_BOOTARGS " senemos.boot=unified-v1",
		UKE_UNIFIED_BOOTARGS " senemos.super=seed4-v1",
		UKE_UNIFIED_BOOTARGS " senemos.role=rescue",
		UKE_UNIFIED_BOOTARGS " resume=UUID=x",
		UKE_UNIFIED_BOOTARGS " androidboot.slot_suffix=_a",
	};
	size_t i;

	assert(!uke_select_root(line, sizeof(line), live, sizeof(live)));
	assert(!strcmp(line, expected));
	strcpy(line, UKE_UNIFIED_BOOTARGS);
	assert(!uke_select_root(line, sizeof(line), "androidboot.slot_suffix=_b",
				sizeof("androidboot.slot_suffix=_b")));
	assert(!strcmp(line, UKE_UNIFIED_BOOTARGS " androidboot.slot_suffix=_b"));
	strcpy(line, UKE_UNIFIED_BOOTARGS);
	assert(!uke_select_root(line, sizeof(line), sha512, sizeof(sha512)));
	assert(!strcmp(line + sizeof(UKE_UNIFIED_BOOTARGS), sha512));
	strcpy(line, UKE_UNIFIED_BOOTARGS);
	assert(!uke_select_root(line, sizeof(line), partial, sizeof(partial)));
	assert(!strcmp(line + sizeof(UKE_UNIFIED_BOOTARGS), partial));
	for (i = 0; i < sizeof(verity_modes) / sizeof(verity_modes[0]); ++i) {
		char verity[128];
		int bytes = snprintf(verity, sizeof(verity),
				     "androidboot.slot_suffix=_b androidboot.flash.locked=1 androidboot.veritymode=%s",
				     verity_modes[i]);

		assert(bytes > 0 && (size_t)bytes < sizeof(verity));
		strcpy(line, UKE_UNIFIED_BOOTARGS);
		assert(!uke_select_root(line, sizeof(line), verity, bytes + 1));
		assert(!strcmp(line + sizeof(UKE_UNIFIED_BOOTARGS), verity));
	}
	for (i = 0; i < sizeof(bad_handoff) / sizeof(bad_handoff[0]); ++i)
		rejects(UKE_UNIFIED_BOOTARGS, sizeof(line), bad_handoff[i], strlen(bad_handoff[i]) + 1);
	for (i = 0; i < sizeof(bad_built_in) / sizeof(bad_built_in[0]); ++i)
		rejects(bad_built_in[i], sizeof(line), live, sizeof(live));
	rejects(UKE_UNIFIED_BOOTARGS, sizeof(UKE_UNIFIED_BOOTARGS " androidboot.slot_suffix=_a") - 1,
		"androidboot.slot_suffix=_a", sizeof("androidboot.slot_suffix=_a"));
	rejects(UKE_UNIFIED_BOOTARGS, sizeof(line), "androidboot.slot_suffix=_a\0extra",
		sizeof("androidboot.slot_suffix=_a\0extra"));
	rejects(UKE_UNIFIED_BOOTARGS, sizeof(line), live, sizeof(live) - 1);
	rejects(UKE_UNIFIED_BOOTARGS, sizeof(line), live, 8193);

	strcpy(line, legacy);
	assert(!uke_select_root(line, sizeof(line), "", 1));
	assert(!strcmp(line, "rdinit=/usr/lib/systemd/systemd root=PARTLABEL=linux rootfstype=ext4 panic=0"));
	strcpy(line, legacy);
	assert(uke_select_root(line, sizeof(line), legacy_userdata, sizeof(legacy_userdata)) == 1);
	assert(strstr(line, "root=PARTLABEL=userdata rootfstype=ext4,f2fs,xfs,btrfs panic=10"));
	assert(strstr(line, "androidboot.slot_suffix=_b msm.o82_vrr_test_min_hz=30"));
	puts("ARM64 unified and legacy bootarg contracts passed.");
}
