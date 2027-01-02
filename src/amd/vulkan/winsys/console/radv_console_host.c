/*
 * Copyright 2026 Mikołaj Mikołajczyk
 * SPDX-License-Identifier: MIT
 *
 * Stands in for a console's system calls when the driver is built for a computer, to test it without a console.
 */

#include "radv_console_platform.h"

#include "util/log.h"
#include "util/u_atomic.h"
#include "util/u_math.h"

#include <errno.h>
#include <inttypes.h>
#include <sched.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

void
radv_console_describe_gpu(uint64_t va_start, uint64_t va_end, struct radv_console_gpu *gpu)
{
   const char *name = getenv("RADV_CONSOLE_GPU");

   if (name && !strcmp(name, "prospero"))
      radv_console_describe_prospero(va_start, va_end, gpu);
   else
      radv_console_describe_orbis(va_start, va_end, gpu);
}

bool
radv_console_arena_create(uint64_t private_size, struct radv_console_arena *arena)
{
   /* Fixed addresses, so that command streams can be compared. Only granted ranges have memory. As on the consoles, a
    * shader can reach the private part with a 32-bit address. The tests need too little memory to get near it.
    */
   const uint64_t private_va = (1ull << 32) - align64(private_size, 2ull * 1024 * 1024);

   if (!radv_console_grant(private_va, private_size))
      return false;

   *arena = (struct radv_console_arena){0};
   arena->va_start = 2ull * 1024 * 1024;
   arena->va_end = 16ull * 1024 * 1024 * 1024;
   arena->page_size = getpagesize();
   arena->private_map = (void *)(uintptr_t)private_va;
   arena->private_size = private_size;
   return true;
}

bool
radv_console_grant(uint64_t va, uint64_t size)
{
   void *map = mmap((void *)(uintptr_t)va, size, PROT_READ | PROT_WRITE,
                    MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED_NOREPLACE, -1, 0);
   if (map == MAP_FAILED) {
      mesa_loge("radv/console: cannot map 0x%" PRIx64 "+0x%" PRIx64 ": %s", va, size, strerror(errno));
      return false;
   }
   return true;
}

void
radv_console_revoke(uint64_t va, uint64_t size)
{
   munmap((void *)(uintptr_t)va, size);
}

/* A computer has one bus. */
bool
radv_console_use_uncached(uint64_t va, uint64_t size, uint64_t *phys)
{
   return false;
}

void
radv_console_put_back(uint64_t va, uint64_t size, uint64_t phys)
{
}

void
radv_console_set_tess_rings(uint64_t factor_va, uint32_t factor_size, uint32_t hs_offchip_param)
{
}

bool
radv_console_submit(uint32_t *dwords, unsigned count, volatile uint32_t *fence, uint32_t value)
{
   p_atomic_set(fence, value);
   return true;
}

void
radv_console_idle(void)
{
}

void
radv_console_pause(void)
{
   sched_yield();
}
