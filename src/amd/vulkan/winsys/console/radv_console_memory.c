/*
 * Copyright 2026 Mikołaj Mikołajczyk
 * SPDX-License-Identifier: MIT
 */

#include "radv_console_memory.h"

#include "util/log.h"
#include "util/macros.h"
#include "util/u_math.h"

#include <inttypes.h>
#include <stdlib.h>

void
radv_console_memory_init(struct radv_console_memory *mem, const struct radv_console_arena *arena,
                         bool (*gpu_is_idle)(void *data, bool wait), void *data)
{
   mem->arena = *arena;
   simple_mtx_init(&mem->mutex, mtx_plain);
   list_inithead(&mem->ranges);
   mem->num_parked = 0;
   mem->gpu_is_idle = gpu_is_idle;
   mem->gpu_is_idle_data = data;
}

static void
drain_locked(struct radv_console_memory *mem, bool wait)
{
   uint64_t run_start = 0, run_end = 0;

   /* Everything submitted must have finished, not only what was submitted before the free: a write from the submission
    * after it has hit a freed range. */
   if (!mem->num_parked || !mem->gpu_is_idle(mem->gpu_is_idle_data, wait))
      return;

   list_for_each_entry_safe (struct radv_console_range, range, &mem->ranges, link) {
      if (!range->parked)
         continue;

      /* Before the access goes, because this gives access. */
      if (range->uncached)
         radv_console_put_back(range->va, range->uncached, range->uncached_phys);

      /* One call for neighbours. Only the unused page after each range is between them, and it has no access. */
      if (run_end == range->va) {
         run_end = range->va + range->reserved;
      } else {
         if (run_end)
            radv_console_revoke(run_start, run_end - run_start);
         run_start = range->va;
         run_end = range->va + range->reserved;
      }

      list_del(&range->link);
      free(range);
   }

   if (run_end)
      radv_console_revoke(run_start, run_end - run_start);
   mem->num_parked = 0;
}

/* Finds the lowest free address. Returns the list entry that the new range goes before, or NULL when nothing fits. */
static struct list_head *
find_address(struct radv_console_memory *mem, uint64_t reserved, uint64_t alignment,
             const struct radv_console_range_request *request, uint64_t *out_va)
{
   const uint64_t window_end = ((mem->arena.va_start >> 32) + 1) << 32;
   const uint64_t limit = request->addr32 ? MIN2(window_end, mem->arena.va_end) : mem->arena.va_end;
   uint64_t va = request->fixed_va ? request->fixed_va : align64(mem->arena.va_start, alignment);
   struct list_head *next = &mem->ranges;

   if (va < mem->arena.va_start || va % mem->arena.page_size)
      return NULL;

   list_for_each_entry (struct radv_console_range, range, &mem->ranges, link) {
      if (range->va + range->reserved <= va)
         continue;
      if (va + reserved <= range->va) {
         next = &range->link;
         break;
      }
      if (request->fixed_va)
         return NULL;
      va = align64(range->va + range->reserved, alignment);
   }

   if (va >= limit || reserved > limit - va)
      return NULL;

   *out_va = va;
   return next;
}

struct radv_console_range *
radv_console_range_alloc(struct radv_console_memory *mem, const struct radv_console_range_request *request)
{
   const uint64_t page_size = mem->arena.page_size;
   const uint64_t alignment = MAX2(request->alignment, page_size);

   if (!request->size || request->size > mem->arena.va_end - mem->arena.va_start)
      return NULL;

   struct radv_console_range *range = calloc(1, sizeof(*range));
   if (!range)
      return NULL;

   const uint64_t size = align64(request->size, page_size);
   range->granted = size + (request->pad_page ? page_size : 0);
   /* The page after the end has no access, so an overrun faults instead of reaching the next buffer. */
   range->reserved = range->granted + page_size;

   simple_mtx_lock(&mem->mutex);

   struct list_head *next = find_address(mem, range->reserved, alignment, request, &range->va);
   if (!next) {
      /* Slow, but what the GPU still uses may be all that is missing. */
      drain_locked(mem, true);
      next = find_address(mem, range->reserved, alignment, request, &range->va);
   }
   if (!next || !radv_console_grant(range->va, range->granted)) {
      simple_mtx_unlock(&mem->mutex);
      free(range);
      return NULL;
   }
   list_addtail(&range->link, next);

   if (request->uncached && radv_console_use_uncached(range->va, size, &range->uncached_phys))
      range->uncached = size;

   simple_mtx_unlock(&mem->mutex);
   return range;
}

void
radv_console_range_free(struct radv_console_memory *mem, struct radv_console_range *range)
{
   simple_mtx_lock(&mem->mutex);
   range->parked = true;
   mem->num_parked++;
   drain_locked(mem, false);
   simple_mtx_unlock(&mem->mutex);
}

void
radv_console_memory_drain(struct radv_console_memory *mem)
{
   simple_mtx_lock(&mem->mutex);
   drain_locked(mem, false);
   simple_mtx_unlock(&mem->mutex);
}

bool
radv_console_memory_find(struct radv_console_memory *mem, uint64_t addr, bool *freed)
{
   bool found = false;

   simple_mtx_lock(&mem->mutex);
   list_for_each_entry (struct radv_console_range, range, &mem->ranges, link) {
      if (addr >= range->va && addr - range->va < range->granted) {
         *freed = range->parked;
         found = true;
         break;
      }
   }
   simple_mtx_unlock(&mem->mutex);
   return found;
}

uint64_t
radv_console_memory_usage(struct radv_console_memory *mem)
{
   uint64_t usage = 0;

   simple_mtx_lock(&mem->mutex);
   list_for_each_entry (struct radv_console_range, range, &mem->ranges, link)
      usage += range->reserved;
   simple_mtx_unlock(&mem->mutex);
   return usage;
}

void
radv_console_memory_dump(struct radv_console_memory *mem, FILE *file)
{
   simple_mtx_lock(&mem->mutex);
   list_for_each_entry (struct radv_console_range, range, &mem->ranges, link) {
      fprintf(file, "  VA=%.16" PRIx64 "-%.16" PRIx64 "%s%s\n", range->va, range->va + range->granted,
              range->uncached ? ", uncached" : "", range->parked ? ", freed" : "");
   }
   simple_mtx_unlock(&mem->mutex);
}
