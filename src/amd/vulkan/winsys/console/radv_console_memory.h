/*
 * Copyright 2026 Mikołaj Mikołajczyk
 * SPDX-License-Identifier: MIT
 *
 * Address ranges and their memory.
 *
 * On amdgpu the kernel keeps memory alive until the submissions that use it finish. A console does not, so a freed range
 * is parked first. It keeps its address, its access and its memory until the GPU has finished everything submitted. One
 * object covers a range from allocation to release, so an address cannot be handed out while anything of it is parked.
 */

#ifndef RADV_CONSOLE_MEMORY_H
#define RADV_CONSOLE_MEMORY_H

#include "util/list.h"
#include "util/simple_mtx.h"

#include "radv_console_platform.h"

#include <stdio.h>

struct radv_console_range {
   struct list_head link; /* in radv_console_memory::ranges, sorted by address */
   uint64_t va;
   uint64_t reserved; /* bytes nobody else gets, with the page that follows the accessible ones */
   uint64_t granted;  /* bytes with access */
   uint64_t uncached; /* bytes from va on uncached memory, or 0 */
   uint64_t uncached_phys;
   bool parked;
};

struct radv_console_memory {
   struct radv_console_arena arena;

   /* Held for all of the console's memory calls: nobody has shown that they may run in parallel. */
   simple_mtx_t mutex;
   struct list_head ranges;
   unsigned num_parked;

   /* True when the GPU has finished every submission handed out so far. With wait, gives it time to finish them. */
   bool (*gpu_is_idle)(void *data, bool wait);
   void *gpu_is_idle_data;
};

struct radv_console_range_request {
   uint64_t size;
   uint64_t alignment;
   uint64_t fixed_va; /* 0 for any address */
   bool addr32;       /* in the 4 GiB window of the arena's start */
   bool uncached;     /* prefer memory outside the CPU's caches */
   bool pad_page;     /* one more accessible page after the end */
};

void radv_console_memory_init(struct radv_console_memory *mem, const struct radv_console_arena *arena,
                              bool (*gpu_is_idle)(void *data, bool wait), void *data);

struct radv_console_range *radv_console_range_alloc(struct radv_console_memory *mem,
                                                    const struct radv_console_range_request *request);

void radv_console_range_free(struct radv_console_memory *mem, struct radv_console_range *range);

/* Releases the parked ranges, if the GPU is idle. */
void radv_console_memory_drain(struct radv_console_memory *mem);

/* Whether addr can be read. */
bool radv_console_memory_find(struct radv_console_memory *mem, uint64_t addr, bool *freed);

/* Bytes of address space in use, parked ranges included. */
uint64_t radv_console_memory_usage(struct radv_console_memory *mem);

void radv_console_memory_dump(struct radv_console_memory *mem, FILE *file);

#endif
