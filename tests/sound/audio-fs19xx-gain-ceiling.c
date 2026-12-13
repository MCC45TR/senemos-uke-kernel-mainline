/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

struct of_node { bool protected; };
struct device { struct of_node *of_node; };
struct fs19xx_priv {
	unsigned int volume;
	unsigned int volume_limit;
	bool require_protection;
	void *regmap;
};

#ifndef QUALIFIER
#error Compile once for each qualification policy
#endif
#define IS_ENABLED(config) QUALIFIER
#define FS19XX_REG_VOLCTRL 0x16
static bool uke, ready;
static unsigned int register_value, writes;

static bool of_property_read_bool(const struct of_node *node, const char *name)
{
	assert(!strcmp(name, "foursemi,require-protection"));
	return node->protected;
}

static bool of_machine_is_compatible(const char *name)
{
	assert(!strcmp(name, "xiaomi,uke"));
	return uke;
}

static bool q6apm_fs19xx_configured(void)
{
	return ready;
}

static int regmap_write(void *regmap, unsigned int reg, unsigned int value)
{
	assert(regmap && reg == FS19XX_REG_VOLCTRL);
	++writes;
	register_value = value;
	return 0;
}

#include "gain-ceiling.inc"

int main(void)
{
	struct of_node node = { .protected = true };
	struct device dev = { .of_node = &node };
	struct fs19xx_priv codec = { .regmap = &dev };

	init_gain(&codec, &dev);
	assert(codec.volume == 223 && codec.volume_limit == 223);
	uke = true;
	node.protected = false;
	init_gain(&codec, &dev);
	assert(codec.volume == 223 && codec.volume_limit == 223);

	node.protected = true;
	init_gain(&codec, &dev);
	assert(codec.volume == 223);
	assert(codec.volume_limit == (QUALIFIER ? 243u : 223u));
	assert(!fs19xx_set_volume_reg(&codec, 223));
	assert(writes == 1 && register_value == 0xdfc0);
	assert(fs19xx_set_volume_reg(&codec, UINT_MAX) == -ERANGE);
	assert(fs19xx_set_volume_reg(&codec, 244) == -ERANGE);
	assert(fs19xx_set_volume_reg(&codec, 243) == (QUALIFIER ? -EACCES : -ERANGE));
	assert(writes == 1);

	ready = true;
	assert(fs19xx_set_volume_reg(&codec, 243) == (QUALIFIER ? 0 : -ERANGE));
	assert(writes == (QUALIFIER ? 2u : 1u));
	assert(register_value == (QUALIFIER ? 0xf3c0u : 0xdfc0u));
	puts(QUALIFIER ? "Qualified Uke: OEM 243 limit and protected register writer passed."
	               : "Default policy: effective 223 limit and refusal of 243 passed.");
}
