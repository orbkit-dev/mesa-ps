/*
 * Copyright 2026 Mikołaj Mikołajczyk
 * SPDX-License-Identifier: MIT
 *
 * Tests the rules for address ranges against a console that only records what it is asked. FINDINGS.md, "Lifetime",
 * says which failure each rule comes from.
 */

#include "radv_console_memory.h"

#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

#define PAGE  0x4000ull
#define PAGES 256
#define START (0x300000000ull - PAGES / 2 * PAGE) /* a 4 GiB boundary in the middle */

static bool access_ok[PAGES], uncached[PAGES];
static unsigned revokes, waits, failures;
static bool idle = true, garlic_empty;

#define CHECK(x)                                                                                                       \
   do {                                                                                                                \
      if (!(x)) {                                                                                                      \
         printf("FAILED line %d: %s\n", __LINE__, #x);                                                                 \
         failures++;                                                                                                   \
      }                                                                                                                \
   } while (0)

static void
set(bool *what, uint64_t va, uint64_t size, bool value)
{
   if (va < START || va % PAGE || size % PAGE || va + size > START + PAGES * PAGE) {
      printf("FAILED: call outside the arena or not on a page, 0x%" PRIx64 "+0x%" PRIx64 "\n", va, size);
      failures++;
      return;
   }
   for (uint64_t i = (va - START) / PAGE; i < (va + size - START) / PAGE; i++)
      what[i] = value;
}

bool
radv_console_grant(uint64_t va, uint64_t size)
{
   set(access_ok, va, size, true);
   return true;
}

void
radv_console_revoke(uint64_t va, uint64_t size)
{
   revokes++;
   set(access_ok, va, size, false);
}

bool
radv_console_use_uncached(uint64_t va, uint64_t size, uint64_t *phys)
{
   if (garlic_empty)
      return false;
   *phys = va ^ 0xabc000;
   set(uncached, va, size, true);
   return true;
}

void
radv_console_put_back(uint64_t va, uint64_t size, uint64_t phys)
{
   CHECK(phys == (va ^ 0xabc000));
   set(uncached, va, size, false);
   set(access_ok, va, size, true); /* as the real call does */
}

static bool
is_idle(void *data, bool wait)
{
   waits += wait;
   return *(bool *)data;
}

static unsigned
count(const bool *what)
{
   unsigned n = 0;
   for (unsigned i = 0; i < PAGES; i++)
      n += what[i];
   return n;
}

static bool
page(const bool *what, uint64_t va)
{
   return what[(va - START) / PAGE];
}

int
main(void)
{
   const struct radv_console_arena arena = {.va_start = START, .va_end = START + PAGES * PAGE, .page_size = PAGE};
   struct radv_console_memory mem;
   radv_console_memory_init(&mem, &arena, is_idle, &idle);

#define ALLOC(...) radv_console_range_alloc(&mem, &(struct radv_console_range_request){__VA_ARGS__})

   /* Whole pages, and a page without access after each range. */
   struct radv_console_range *a = ALLOC(.size = PAGE + 1);
   struct radv_console_range *b = ALLOC(.size = 1, .pad_page = true, .uncached = true);
   CHECK(a && a->va == START && b && b->va == START + 3 * PAGE);
   CHECK(count(access_ok) == 4 && !page(access_ok, START + 2 * PAGE));
   CHECK(page(access_ok, b->va + PAGE) && !page(access_ok, b->va + 2 * PAGE));
   CHECK(count(uncached) == 1 && page(uncached, b->va));

   /* While the GPU is busy a freed range keeps its access, its memory and its address. */
   idle = false;
   const uint64_t old_b = b->va;
   radv_console_range_free(&mem, b);
   CHECK(page(access_ok, old_b) && page(uncached, old_b) && revokes == 0);
   CHECK(!ALLOC(.size = PAGE, .fixed_va = old_b));
   struct radv_console_range *c = ALLOC(.size = PAGE);
   CHECK(c && c->va == START + 6 * PAGE);

   /* Neighbours go in one call, and the uncached memory goes back first: putting it back gives access. */
   radv_console_range_free(&mem, a);
   radv_console_memory_drain(&mem);
   CHECK(revokes == 0);
   idle = true;
   radv_console_memory_drain(&mem);
   CHECK(revokes == 1 && count(uncached) == 0 && count(access_ok) == 1 && page(access_ok, c->va));
   radv_console_memory_drain(&mem);
   CHECK(revokes == 1);

   /* A released address can be asked for by value, and an occupied one cannot. */
   b = ALLOC(.size = PAGE, .fixed_va = old_b);
   CHECK(b && b->va == old_b);
   CHECK(!ALLOC(.size = PAGE, .fixed_va = old_b));
   CHECK(!ALLOC(.size = PAGE, .fixed_va = old_b + 1));
   CHECK(!ALLOC(.size = PAGE, .fixed_va = START - PAGE));

   /* Alignment is of the address, not of the offset in the arena. */
   a = ALLOC(.size = PAGE, .alignment = 0x100000);
   CHECK(a && a->va % 0x100000 == 0);

   /* Allocations that cannot fit fail and change nothing. */
   const uint64_t usage = radv_console_memory_usage(&mem);
   CHECK(!ALLOC(.size = PAGES * PAGE));
   CHECK(!ALLOC(.size = 0));
   CHECK(!ALLOC(.size = UINT64_MAX));
   CHECK(radv_console_memory_usage(&mem) == usage);

   /* A full arena releases what the GPU has finished with, and allocates again. */
   radv_console_range_free(&mem, a);
   radv_console_range_free(&mem, b);
   radv_console_range_free(&mem, c);
   CHECK(radv_console_memory_usage(&mem) == 0 && count(access_ok) == 0);
   a = ALLOC(.size = (PAGES - 1) * PAGE);
   idle = false;
   waits = 0;
   radv_console_range_free(&mem, a);
   CHECK(!waits); /* a free never waits */
   CHECK(!ALLOC(.size = PAGE));
   CHECK(waits == 1);
   idle = true;
   a = ALLOC(.size = PAGE);
   CHECK(a && a->va == START && count(access_ok) == 1);
   radv_console_range_free(&mem, a);

   /* Without uncached memory a range keeps what it has. */
   garlic_empty = true;
   a = ALLOC(.size = PAGE, .uncached = true);
   CHECK(a && !a->uncached && count(uncached) == 0 && page(access_ok, a->va));
   radv_console_range_free(&mem, a);
   garlic_empty = false;

   /* 32-bit addresses stay in the first 4 GiB window, and others may cross into the next. */
   a = ALLOC(.size = (PAGES / 2 - 4) * PAGE, .addr32 = true);
   CHECK(a && a->va == START);
   CHECK(!ALLOC(.size = 4 * PAGE, .addr32 = true));
   b = ALLOC(.size = 4 * PAGE);
   CHECK(b && b->va >> 32 != (b->va + b->granted - 1) >> 32);
   radv_console_range_free(&mem, a);
   radv_console_range_free(&mem, b);

   /* Random use: live ranges never overlap, live ranges have access, and everything comes back at the end. */
   memset(access_ok, 0, sizeof(access_ok));
   radv_console_memory_init(&mem, &arena, is_idle, &idle);
   struct radv_console_range *live[24] = {0};
   srand(1);
   for (unsigned step = 0; step < 200000; step++) {
      const unsigned i = rand() % 24;
      idle = rand() % 4 == 0;
      if (live[i]) {
         radv_console_range_free(&mem, live[i]);
         live[i] = NULL;
      } else {
         live[i] = ALLOC(.size = 1 + rand() % (6 * PAGE), .alignment = PAGE << (rand() % 4), .uncached = rand() % 2,
                         .pad_page = rand() % 2);
      }
      uint64_t end = 0;
      list_for_each_entry (struct radv_console_range, range, &mem.ranges, link) {
         CHECK(range->va >= end);
         end = range->va + range->reserved;
         for (uint64_t va = range->va; va < range->va + range->granted; va += PAGE)
            CHECK(page(access_ok, va) && page(uncached, va) == (va < range->va + range->uncached));
         CHECK(!page(access_ok, range->va + range->granted));
      }
      if (failures > 20)
         break;
   }
   idle = true;
   for (unsigned i = 0; i < 24; i++) {
      if (live[i])
         radv_console_range_free(&mem, live[i]);
   }
   radv_console_memory_drain(&mem);
   CHECK(list_is_empty(&mem.ranges) && mem.num_parked == 0 && count(access_ok) == 0 && count(uncached) == 0);

   printf("console memory: %s\n", failures ? "FAILED" : "every check passed");
   return failures != 0;
}
