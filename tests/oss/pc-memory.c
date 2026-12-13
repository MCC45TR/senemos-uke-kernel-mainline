// SPDX-License-Identifier: GPL-2.0-only
/* Run after the private guest has checked its disk identity and geometry. */
#define _GNU_SOURCE
#include <fcntl.h>
#include <linux/dma-buf.h>
#include <linux/dma-heap.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include "pc-guest.h"

static void sync_buffer(int fd, uint64_t flags)
{
	struct dma_buf_sync op = { .flags = flags };

	VERIFY(ioctl(fd, DMA_BUF_IOCTL_SYNC, &op) == 0);
}

static void test_heap(void)
{
	static const int pages[] = { 1, 2, 15, 16, 17, 255, 256, 257 };
	int heap;

	load_module("/modules/system_heap.ko");
	heap = open("/dev/dma_heap/system", O_RDWR | O_CLOEXEC);
	VERIFY(heap >= 0);
	for (size_t i = 0; i < sizeof(pages) / sizeof(pages[0]); i++) {
		size_t len = pages[i] * 4096;
		struct dma_heap_allocation_data req = { .len = len, .fd_flags = O_RDWR | O_CLOEXEC };
		uint8_t *a, *b;
		int other;

		VERIFY(ioctl(heap, DMA_HEAP_IOCTL_ALLOC, &req) == 0);
		VERIFY(lseek(req.fd, 0, SEEK_END) == (off_t)len);
		other = dup(req.fd);
		VERIFY(other >= 0);
		a = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_SHARED, req.fd, 0);
		VERIFY(a != MAP_FAILED);
		sync_buffer(req.fd, DMA_BUF_SYNC_START | DMA_BUF_SYNC_WRITE);
		for (size_t n = 0; n < len; n++)
			a[n] = (uint8_t)(n * 31 + (n >> 12) + i);
		sync_buffer(req.fd, DMA_BUF_SYNC_END | DMA_BUF_SYNC_WRITE);
		VERIFY(close(req.fd) == 0);
		b = mmap(NULL, len, PROT_READ, MAP_SHARED, other, 0);
		VERIFY(b != MAP_FAILED);
		VERIFY(munmap(a, len) == 0);
		sync_buffer(other, DMA_BUF_SYNC_START | DMA_BUF_SYNC_READ);
		for (size_t n = 0; n < len; n++)
			VERIFY(b[n] == (uint8_t)(n * 31 + (n >> 12) + i));
		sync_buffer(other, DMA_BUF_SYNC_END | DMA_BUF_SYNC_READ);
		VERIFY(close(other) == 0);
		VERIFY(munmap(b, len) == 0);
	}
	VERIFY(close(heap) == 0);
	dprintf(1, "UKE_HEAP_OK system 8 sizes dup mmap sync release\n");
}

static void set_attr(const char *path, const char *value)
{
	int fd = open(path, O_WRONLY | O_CLOEXEC);

	VERIFY(fd >= 0);
	VERIFY(write(fd, value, strlen(value)) == (ssize_t)strlen(value));
	VERIFY(close(fd) == 0);
}

static void require_empty(void)
{
	FILE *size = fopen("/sys/block/zram0/disksize", "r");
	unsigned long bytes;

	VERIFY(size && fscanf(size, "%lu", &bytes) == 1 && bytes == 0);
	VERIFY(fclose(size) == 0);
}

static void test_zram(void)
{
	static const char *const modes[] = {
		"lzo-rle", "lzo", "lz4", "lz4hc", "zstd", "deflate", "842"
	};
	static uint8_t original[64 * 4096] __attribute__((aligned(4096)));
	static uint8_t result[sizeof(original)] __attribute__((aligned(4096)));

	load_module("/modules/842_compress.ko");
	load_module("/modules/842_decompress.ko");
	load_module("/modules/lz4hc_compress.ko");
	load_module("/modules/zram.ko");
	for (size_t i = 0; i < sizeof(modes) / sizeof(modes[0]); i++) {
		unsigned long plain, compressed;
		FILE *stats;
		int fd;

		require_empty();
		set_attr("/sys/block/zram0/comp_algorithm", modes[i]);
		set_attr("/sys/block/zram0/disksize", "1048576");
		fd = open("/dev/zram0", O_RDWR | O_EXCL | O_DIRECT);
		VERIFY(fd >= 0);
		for (size_t n = 0; n < sizeof(original); n++)
			original[n] = (uint8_t)(((n / 32) % 4) + (n >> 12) + i);
		VERIFY(pwrite(fd, original, sizeof(original), 0) == sizeof(original));
		stats = fopen("/sys/block/zram0/mm_stat", "r");
		VERIFY(stats && fscanf(stats, "%lu %lu", &plain, &compressed) == 2);
		VERIFY(fclose(stats) == 0);
		VERIFY(plain == sizeof(original) && compressed && compressed < plain);
		VERIFY(pread(fd, result, sizeof(result), 0) == sizeof(result));
		VERIFY(!memcmp(original, result, sizeof(result)));
		VERIFY(close(fd) == 0);
		set_attr("/sys/block/zram0/reset", "1");
		require_empty();
	}
	dprintf(1, "UKE_ZRAM_OK 7 algorithms 448 pages write compress read reset\n");
}

void test_memory(void)
{
	test_heap();
	test_zram();
}
