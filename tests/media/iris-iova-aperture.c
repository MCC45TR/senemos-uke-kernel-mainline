/* SPDX-License-Identifier: GPL-2.0-only */
/* Exercise the actual Iris reservation callbacks against DMA-IOMMU's floor. */
#include <assert.h>
#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

typedef unsigned long dma_addr_t;
typedef uint64_t u64;
#define GFP_KERNEL 0
#define PAGE_SIZE 4096UL
#define BIT(n) (1UL << (n))
#define BITS_PER_TYPE(t) (sizeof(t) * CHAR_BIT)
#define min(a, b) ((a) < (b) ? (a) : (b))
#define max(a, b) ((a) > (b) ? (a) : (b))
#define round_down(x, alignment) ((x) & ~((alignment) - 1))
#define __ffs __builtin_ctzl
#define fls64(value) (64 - __builtin_clzll(value))
#define RESTRICTED_END 0x25800000UL
#define DEVICE_LIMIT 0xdfffffffUL

struct iommu_domain {
    bool dma;
    unsigned long pgsize_bitmap;
    struct { unsigned long aperture_start; bool force_aperture; } geometry;
};
struct device { unsigned long bus_dma_limit; struct iommu_domain *domain; };
struct dma_iova_state { unsigned long addr, __size; };
static unsigned int reserved, released, attempts, allocations;
static unsigned int fail_attempt;
static unsigned long free_end;
static void *last_allocation;

static struct iommu_domain *iommu_get_domain_for_dev(struct device *dev) { return dev->domain; }
static bool iommu_is_dma_domain(struct iommu_domain *domain) { return domain->dma; }
static void *devm_kcalloc(struct device *dev, size_t n, size_t size, int flags)
{
    (void)dev;
    (void)flags;
    allocations++;
    last_allocation = calloc(n, size);
    return last_allocation;
}

static bool dma_iova_try_alloc(struct device *dev, struct dma_iova_state *state,
                              unsigned long offset, unsigned long size)
{
    struct iommu_domain *domain = dev->domain;
    const unsigned long end = min(dev->bus_dma_limit + 1, free_end);
    (void)offset;
    if (++attempts == fail_attempt)
        return false;
    if (!domain || !domain->dma || !domain->pgsize_bitmap || end < size)
        return false;
    const unsigned long addr = round_down(end - size, size);
    if (addr < round_down(domain->geometry.aperture_start, BIT(__ffs(domain->pgsize_bitmap))))
        return false;
    state->addr = addr;
    state->__size = size;
    free_end = addr;
    reserved++;
    return true;
}

static unsigned long dma_iova_size(struct dma_iova_state *state) { return state->__size; }
static void dma_iova_free(struct device *dev, struct dma_iova_state *state)
{
    (void)dev;
    state->__size = 0;
    released++;
}

#include "iris-reservation.inc"

static void check(struct iommu_domain *domain, unsigned int failure, int result, bool reuse)
{
    struct device dev = { .bus_dma_limit = DEVICE_LIMIT, .domain = domain };
    struct dma_iova_state *state = NULL;

    fail_attempt = failure;
    free_end = DEVICE_LIMIT + 1;
    reserved = released = attempts = allocations = 0;
    const int actual = iris_reserve_iova_region(&dev, &state, 0, RESTRICTED_END);
    if (actual != result)
        fprintf(stderr, "Expected %d, got %d after %u successful reservations (reuse=%d, injection=%u)\n",
                result, actual, reserved, reuse, failure);
    assert(actual == result);
    assert(dev.bus_dma_limit == DEVICE_LIMIT);
    if (reuse) {
        assert(!state && !attempts && !allocations);
        iris_unreserve_iova_region(&dev, state);
    } else {
        assert(allocations == 1 && attempts > 0);
        if (!result) {
            assert(state && reserved > 0);
            iris_unreserve_iova_region(&dev, state);
        }
        assert(released == reserved);
    }
    free(last_allocation);
    last_allocation = NULL;
}

int main(int argc, char **argv)
{
    struct iommu_domain domain = { true, PAGE_SIZE, { RESTRICTED_END, true } };
    assert(argc == 2);
    if (argv[1][0] == 'b') {
        check(&domain, 0, -ENOMEM, false);
        puts("Original Iris reservation cannot allocate below the DMA-IOMMU floor.");
        return 0;
    }
    check(&domain, 0, 0, true);
    domain.geometry.aperture_start += PAGE_SIZE;
    check(&domain, 0, 0, true);
    domain.geometry.force_aperture = false;
    check(&domain, 0, -ENOMEM, false);
    domain.geometry.force_aperture = true;
    domain.dma = false;
    check(&domain, 0, -ENOMEM, false);
    domain.dma = true;
    domain.pgsize_bitmap = PAGE_SIZE << 16;
    check(&domain, 0, -ENOMEM, false);
    domain.pgsize_bitmap = 0;
    check(&domain, 0, -ENOMEM, false);
    check(NULL, 0, -ENOMEM, false);
    domain.geometry.aperture_start = 0;
    domain.pgsize_bitmap = PAGE_SIZE;
    check(&domain, 0, 0, false);
    check(&domain, 2, -ENOMEM, false);
    puts("Iris DMA aperture and legacy allocation/unwind cases passed.");
}
