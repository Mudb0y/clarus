/*
 * libc_kernel.c -- C's memory functions for the Linux kernel (port/linux-kernel/include/stdlib.h).
 *
 * The kernel's kvmalloc, kvcalloc, kvrealloc and kvfree, with GFP_KERNEL; or, while a pool is on
 * (clarus_kernel.h), the pool. Each block begins with a 16-byte header holding its size, so that a
 * block can be given new room from the pool, and so that kvrealloc can be given the old size on
 * kernels before 6.12, whose kvrealloc took it; what is handed out keeps the 16-byte alignment C's
 * malloc promises (kmalloc's blocks of 16 bytes or more are 16-aligned, vmalloc's page-aligned, the
 * pool's kept so).
 */
#include <linux/mm.h>
#include <linux/overflow.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/version.h>

#include "clarus_kernel.h"
#include "libc_kernel.h"

/* 16 bytes on a 32-bit kernel too, where a size_t is 4 */
typedef struct block_head {
	size_t size;
	u8 pad[16 - sizeof(size_t)];
} block_head;

static_assert(sizeof(block_head) == 16);

/* The pool's bounds stay known when it is switched off, so that a block it gave is never given to
   kvfree. */
static u8 *pool, *pool_end, *pool_next;
static bool pool_on;

void clarus_kernel_pool_begin(void *memory, size_t bytes)
{
	pool = memory;
	pool_next = PTR_ALIGN(pool, 16);
	pool_end = pool + bytes;
	pool_on = true;
}

void clarus_kernel_pool_end(void)
{
	pool_on = false;
}

static bool in_pool(const void *p)
{
	return pool != NULL && (const u8 *)p >= pool && (const u8 *)p < pool_end;
}

static block_head *pool_take(size_t n)
{
	size_t total = ALIGN(sizeof(block_head) + n, 16);
	block_head *h;

	if (n > SIZE_MAX / 2 || total > (size_t)(pool_end - pool_next))
		return NULL;
	h = (block_head *)pool_next;
	pool_next += total;
	return h;
}

void *clarus_k_malloc(size_t n)
{
	block_head *h;

	if (n > SIZE_MAX - sizeof(*h))
		return NULL;
	h = pool_on ? pool_take(n) : kvmalloc(sizeof(*h) + n, GFP_KERNEL);
	if (h == NULL)
		return NULL;
	h->size = n;
	return h + 1;
}

void *clarus_k_calloc(size_t n, size_t size)
{
	size_t total;
	void *p;

	if (check_mul_overflow(n, size, &total))
		return NULL;
	p = clarus_k_malloc(total);
	if (p != NULL)
		memset(p, 0, total);
	return p;
}

void clarus_k_free(void *p)
{
	if (p != NULL && !in_pool(p))
		kvfree((block_head *)p - 1);
}

void *clarus_k_realloc(void *p, size_t n)
{
	block_head *h;

	if (p == NULL)
		return clarus_k_malloc(n);
	if (n > SIZE_MAX - sizeof(*h))
		return NULL;
	h = (block_head *)p - 1;
	if (pool_on || in_pool(p)) {
		void *q = clarus_k_malloc(n);

		if (q != NULL) {
			memcpy(q, p, min(h->size, n));
			clarus_k_free(p);
		}
		return q;
	}
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 12, 0)
	h = kvrealloc(h, sizeof(*h) + n, GFP_KERNEL);
#else
	h = kvrealloc(h, sizeof(*h) + h->size, sizeof(*h) + n, GFP_KERNEL);
#endif
	if (h == NULL)
		return NULL;
	h->size = n;
	return h + 1;
}
