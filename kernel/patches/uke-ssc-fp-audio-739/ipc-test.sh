#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
# Exercise the IPCLite reader on private memory. Never map real device memory.
set -euo pipefail
driver=$1/drivers/media/platform/qcom/sm7675-eva-platform.c
tmp=$(mktemp -d)
trap 'rm -f "$tmp"/{ipc.c,ipc.o,ipc}; rmdir "$tmp"' EXIT
{
cat <<'C'
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
typedef uint32_t u32;
#define BIT(n) (1U << (n))
#define __iomem
static u32 mem[1024 * 1024 / 4];
static u32 before[sizeof(mem) / 4];
static int reads;
static void copy_metadata(void *dst, const void *src, size_t len)
{
	size_t off = (const unsigned char *)src - (const unsigned char *)mem;

	assert(off + len <= sizeof(mem));
	assert((off == 0 && len == 48) || (off == 48 && len == 16) ||
	       (off == 264 && len == 20) || (off == 288 && len == 8) ||
	       (off == 4096 && len == 12) ||
	       (off >= 296 && off < 464 && (off - 296) % 24 == 0 && len == 20) ||
	       (off >= 135168 && off < 364544 && (off - 135168) % 32768 == 0 && len == 32));
	reads++;
	memcpy(dst, src, len);
}
#define memcpy_fromio copy_metadata
static u32 readl(const void *p)
{
	assert(p == &mem[65]);
	return mem[65];
}
C
sed -n '/^#define EVA_IPC_BASE /,/^static bool eva_ipc_topology(/{ /^static bool eva_ipc_topology(/!p; }' "$driver"
cat <<'C'
static void example(void)
{
	static const u32 toc[] = {~3U,1,1,0,3,0,0,0,0,0,0,0,256,264,288,296};
	static const u32 info[] = {255,225,4096,131072,3,254,254,0,7,24};
	static const u32 hosts[][2] = {{0,0},{0,5},{0,6},{0,7},{5,6},{5,7},{6,7}};

	memcpy(mem, toc, sizeof(toc));
	memcpy(mem + 64, info, sizeof(info));
	mem[1024] = 255;
	mem[1025] = 4096;
	mem[1026] = 126976;
	for (int n = 0; n < 7; n++) {
		u32 addr = 0x21000 + 0x8000 * n;
		u32 entry[] = {addr,32768,3,hosts[n][0],hosts[n][1],0};
		u32 part[] = {!n,1024,3072,4096,8192,n ? 12288 : 4096,8192,n ? 1 : 2};

		memcpy(mem + 74 + 6 * n, entry, sizeof(entry));
		memcpy(mem + addr / 4, part, sizeof(part));
	}
}
int main(void)
{
	struct eva_ipc_sample s;

	assert(eva_ipc_snapshot(mem, &s) == -ENODATA && reads == 1);
	example();
	memcpy(before, mem, sizeof(mem));
	assert(!eva_ipc_snapshot(mem, &s));
	assert(s.channel[0][7] == 2 && s.channel[2][7] == 1);
	assert(!memcmp(before, mem, sizeof(mem)));
	for (int i = 0; i < 16; i++) {
		mem[i] ^= 4;
		assert(eva_ipc_snapshot(mem, &s) < 0);
		mem[i] ^= 4;
	}
	for (int i = 0; i < 7; i++) {
		for (int j = 0; j < 13; j++) {
			int idx = j < 5 ? 74 + i * 6 + j : 33792 + 8192 * i + j - 5;
			mem[idx] ^= 0x80000000U;
			reads = 0;
			assert(eva_ipc_snapshot(mem, &s) == -EPROTO);
			assert(reads == (j < 5 ? 11 : 13 + i));
			mem[idx] ^= 0x80000000U;
		}
	}
	assert(!eva_ipc_snapshot(mem, &s));
	assert(!memcmp(before, mem, sizeof(mem)));
	puts("IPCLite: absent, v1.0, 107 corrupt records, fixed read boundaries passed");
}
C
} >"$tmp/ipc.c"
for cc in gcc clang; do
    "$cc" -Wall -Wextra -Werror -O2 -fsanitize=undefined -fno-sanitize-recover=all \
        -c "$tmp/ipc.c" -o "$tmp/ipc.o"
    gcc -fsanitize=undefined "$tmp/ipc.o" -o "$tmp/ipc"
    "$tmp/ipc"
done
