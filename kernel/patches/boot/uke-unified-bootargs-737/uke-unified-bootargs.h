/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef UKE_UNIFIED_BOOTARGS_H
#define UKE_UNIFIED_BOOTARGS_H

#define UKE_UNIFIED_BOOTARGS "rdinit=/init senemos.boot=unified-v1"

struct uke_boot_word {
	const char *data;
	size_t length;
};

static struct uke_boot_word UKE_INIT
uke_boot_next_word(const char *text, size_t length, size_t *cursor)
{
	size_t start;

	while (*cursor < length && uke_cmdline_space(text[*cursor]))
		++*cursor;
	start = *cursor;
	while (*cursor < length && !uke_cmdline_space(text[*cursor]))
		++*cursor;
	return (struct uke_boot_word) { text + start, *cursor - start };
}

static int UKE_INIT uke_boot_prefix(struct uke_boot_word word, const char *prefix)
{
	size_t length = strlen(prefix);

	return word.length >= length && !memcmp(word.data, prefix, length);
}

static int UKE_INIT uke_boot_equals(struct uke_boot_word word, const char *value)
{
	return word.length == strlen(value) && !memcmp(word.data, value, word.length);
}

static int UKE_INIT uke_boot_value(struct uke_boot_word word, size_t maximum)
{
	size_t pos;

	if (!word.length || word.length > maximum)
		return 0;
	for (pos = 0; pos < word.length; ++pos) {
		char c = word.data[pos];

		if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
		    (c >= '0' && c <= '9') || c == '-' || c == '_' ||
		    c == '.' || c == '/' || c == ',' || c == ':')
			continue;
		return 0;
	}
	return 1;
}

static int UKE_INIT uke_boot_hex(char c)
{
	return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
		(c >= 'A' && c <= 'F');
}

static int UKE_INIT uke_boot_partuuid(struct uke_boot_word word)
{
	size_t pos;

	if (word.length != 36)
		return 0;
	for (pos = 0; pos < word.length; ++pos) {
		char c = word.data[pos];

		if (pos == 8 || pos == 13 || pos == 18 || pos == 23) {
			if (c != '-')
				return 0;
		} else if (!uke_boot_hex(c)) {
			return 0;
		}
	}
	return 1;
}

static int UKE_INIT uke_boot_avb_size(struct uke_boot_word word)
{
	size_t pos;

	if (word.data[0] == '0')
		return 0;
	for (pos = 0; pos < word.length; ++pos) {
		if (word.data[pos] < '0' || word.data[pos] > '9')
			return 0;
	}
	return 1;
}

static int UKE_INIT uke_boot_avb_digest(struct uke_boot_word word)
{
	size_t pos;

	if (word.length != 64 && word.length != 128)
		return 0;
	for (pos = 0; pos < word.length; ++pos) {
		if (!uke_boot_hex(word.data[pos]))
			return 0;
	}
	return 1;
}

static int UKE_INIT uke_bootargs_is_unified(const char *cmdline, size_t length)
{
	const size_t prefix = sizeof(UKE_UNIFIED_BOOTARGS) - 1;

	return length >= prefix && !memcmp(cmdline, UKE_UNIFIED_BOOTARGS, prefix) &&
		(length == prefix || uke_cmdline_space(cmdline[prefix]));
}

/* Keep properties in external bootconfig intact. Copy only the admitted
 * properties that ABL supplied as ordinary boot arguments.
 */
static int UKE_INIT uke_unified_bootargs(char *cmdline, size_t length,
					 size_t capacity, const char *handoff,
					 size_t bytes)
{
	enum { identifier, slot, verified, vbmeta, binary, partuuid,
	       avb_algorithm, avb_size, avb_digest, verity, affirmative };
	static const struct {
		const char *key;
		size_t max;
		int type;
	} fields[] = {
		{ "androidboot.slot_suffix=", 2, slot },
		{ "androidboot.bootdevice=", 127, identifier },
		{ "androidboot.boot_devices=", 255, identifier },
		{ "androidboot.boot_part_uuid=", 36, partuuid },
		{ "androidboot.hardware=", 63, identifier },
		{ "androidboot.mode=", 63, identifier },
		{ "androidboot.verifiedbootstate=", 6, verified },
		{ "androidboot.flash.locked=", 1, binary },
		{ "androidboot.veritymode=", 9, verity },
		{ "androidboot.veritymode.managed=", 3, affirmative },
		{ "androidboot.vbmeta.device_state=", 8, vbmeta },
		{ "androidboot.vbmeta.hash_alg=", 6, avb_algorithm },
		{ "androidboot.vbmeta.size=", 19, avb_size },
		{ "androidboot.vbmeta.digest=", 128, avb_digest },
		{ "androidboot.vbmeta.invalidate_on_error=", 3, affirmative },
		{ "androidboot.force_normal_boot=", 1, binary },
	};
	struct uke_boot_word admitted[sizeof(fields) / sizeof(fields[0])] = { { NULL, 0 } };
	size_t pos = sizeof(UKE_UNIFIED_BOOTARGS) - 1, total = 0, i;
	size_t declared_digest_length = 0, actual_digest_length = 0;
	int have_slot = 0;

	while (pos < length) {
		struct uke_boot_word word = uke_boot_next_word(cmdline, length, &pos);

		if (uke_boot_prefix(word, "androidboot.") ||
		    uke_boot_prefix(word, "senemos.boot=") ||
		    uke_boot_prefix(word, "senemos.root=") ||
		    uke_boot_prefix(word, "senemos.super=") ||
		    uke_boot_prefix(word, "senemos.role=") ||
		    uke_boot_prefix(word, "rdinit=") ||
		    uke_boot_prefix(word, "root=") ||
		    uke_boot_prefix(word, "rootfstype=") ||
		    uke_boot_prefix(word, "rootflags=") ||
		    uke_boot_prefix(word, "resume=") ||
		    uke_boot_prefix(word, "resume_offset="))
			return -1;
	}
	pos = 0;
	while (bytes && pos < bytes - 1) {
		struct uke_boot_word word = uke_boot_next_word(handoff, bytes - 1, &pos);

		for (i = 0; i < sizeof(fields) / sizeof(fields[0]); ++i) {
			struct uke_boot_word value;
			size_t key_length;

			if (!uke_boot_prefix(word, fields[i].key))
				continue;
			key_length = strlen(fields[i].key);
			value = (struct uke_boot_word) { word.data + key_length,
							 word.length - key_length };
			if (admitted[i].data || !uke_boot_value(value, fields[i].max))
				return -1;
			if (fields[i].type == slot) {
				if (!uke_boot_equals(value, "_a") && !uke_boot_equals(value, "_b"))
					return -1;
				have_slot = 1;
			}
			if (fields[i].type == verified && !uke_boot_equals(value, "green") &&
			    !uke_boot_equals(value, "orange") && !uke_boot_equals(value, "yellow") &&
			    !uke_boot_equals(value, "red"))
				return -1;
			if (fields[i].type == vbmeta && !uke_boot_equals(value, "locked") &&
			    !uke_boot_equals(value, "unlocked"))
				return -1;
			if (fields[i].type == verity && !uke_boot_equals(value, "enforcing") &&
			    !uke_boot_equals(value, "eio") && !uke_boot_equals(value, "logging") &&
			    !uke_boot_equals(value, "disabled"))
				return -1;
			if (fields[i].type == affirmative && !uke_boot_equals(value, "yes"))
				return -1;
			if (fields[i].type == partuuid && !uke_boot_partuuid(value))
				return -1;
			if (fields[i].type == avb_algorithm) {
				if (uke_boot_equals(value, "sha256"))
					declared_digest_length = 64;
				else if (uke_boot_equals(value, "sha512"))
					declared_digest_length = 128;
				else
					return -1;
			}
			if (fields[i].type == avb_size && !uke_boot_avb_size(value))
				return -1;
			if (fields[i].type == avb_digest) {
				if (!uke_boot_avb_digest(value))
					return -1;
				actual_digest_length = value.length;
			}
			if (fields[i].type == binary && !uke_boot_equals(value, "0") &&
			    !uke_boot_equals(value, "1"))
				return -1;
			admitted[i] = word;
			total += word.length + 1;
			break;
		}
	}
	/* A companion field can arrive in the unchanged bootconfig. */
	if (declared_digest_length && actual_digest_length &&
	    declared_digest_length != actual_digest_length)
		return -1;
	if (!have_slot || capacity - length <= total)
		return -1;

	for (i = 0; i < sizeof(admitted) / sizeof(admitted[0]); ++i) {
		if (!admitted[i].data)
			continue;
		cmdline[length++] = ' ';
		memcpy(cmdline + length, admitted[i].data, admitted[i].length);
		length += admitted[i].length;
	}
	cmdline[length] = 0;
	return 0;
}
#endif
