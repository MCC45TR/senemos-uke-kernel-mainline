/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef UKE_PC_GUEST_H
#define UKE_PC_GUEST_H

#include <errno.h>

#if !defined(__aarch64__)
#error This test is for the private ARM64 VM only
#endif

_Noreturn void guest_fail(const char *file, int line, const char *expr, int saved);
void load_module(const char *name);
void test_memory(void);
void test_peripherals(void);

#define VERIFY(cond) do { \
	if (!(cond)) \
		guest_fail(__FILE_NAME__, __LINE__, #cond, errno); \
} while (0)

#endif
