/*
 * Copyright 2026 Mikołaj Mikołajczyk
 * SPDX-License-Identifier: MIT
 *
 * Sony's direct memory, which both consoles map with the same calls. A computer has none and uses radv_console_host.c.
 */

#include "radv_console_platform.h"

#include "util/log.h"
#include "util/u_math.h"

#include <inttypes.h>
#include <string.h>
#include <unistd.h>

#ifdef __PROSPERO__
#include <prospero/libkernel.h>

#define CACHED   0xc
#define UNCACHED 0x3

/* A program can have 12 GiB. One 4 GiB window has to hold the arena, and other mappings share that window. */
#define LARGEST_ARENA_MIB 3072
#else
#include <orbis/libkernel.h>

/* Two buses reach the memory: ONION is coherent with the CPU's caches, GARLIC bypasses them. */
#define CACHED   ORBIS_KERNEL_WB_ONION
#define UNCACHED ORBIS_KERNEL_WC_GARLIC

/* A program can have 4350 MiB, and its allocator takes up to 1536 MiB of that. */
#define LARGEST_ARENA_MIB 2048
#endif

/* The CPU and the GPU both read and write. */
#define PROT_CPU_GPU_RW 0x33
#define PROT_NO_ACCESS  0x00

#define MAP_AT_ADDRESS 0x10

#define ARENA_ALIGNMENT (2 * 1024 * 1024)

static uint64_t arena_map;
static uint64_t arena_phys;

static int32_t
allocate(uint64_t size, uint32_t alignment, int32_t type, off_t *phys)
{
#ifdef __PROSPERO__
   return sceKernelAllocateMainDirectMemory(size, alignment, type, phys);
#else
   return sceKernelAllocateDirectMemory(0, sceKernelGetDirectMemorySize(), size, alignment, type, phys);
#endif
}

static bool
map_arena(uint64_t size)
{
   void *map = NULL;
   off_t phys = 0;

   int32_t err = allocate(size, ARENA_ALIGNMENT, CACHED, &phys);
   if (err)
      return false;

   err = sceKernelMapDirectMemory(&map, size, PROT_CPU_GPU_RW, 0, phys, ARENA_ALIGNMENT);
   if (err) {
      sceKernelReleaseDirectMemory(phys, size);
      return false;
   }

   arena_map = (uintptr_t)map;
   arena_phys = phys;
   return true;
}

bool
radv_console_direct_memory_create(uint64_t private_size, struct radv_console_arena *arena)
{
   /* The kernel commits the memory at once, and a request that was too large has frozen the console. */
   uint64_t size = 0;

   for (uint64_t mib = LARGEST_ARENA_MIB; mib >= 128 && !size; mib /= 2) {
      if (map_arena(mib * 1024 * 1024))
         size = mib * 1024 * 1024;
   }
   if (!size) {
      mesa_loge("radv/console: no direct memory for the GPU");
      return false;
   }

   *arena = (struct radv_console_arena){0};
   arena->page_size = getpagesize();
   arena->private_map = (void *)(uintptr_t)arena_map;
   arena->private_size = private_size;
   arena->va_start = arena_map + private_size;
   arena->va_end = arena_map + size;

   if (arena->va_start >> 32 != (arena->va_end - 1) >> 32)
      mesa_logw("radv/console: the arena crosses a 4 GiB boundary, so 32-bit buffers can use only a part of it");

   radv_console_revoke(arena->va_start, arena->va_end - arena->va_start);

   mesa_logi("radv/console: %" PRIu64 " MiB of GPU memory at 0x%" PRIx64, size / (1024 * 1024), arena->va_start);
   return true;
}

void
radv_console_map_tess_factors(uint64_t va, uint64_t size, struct radv_console_arena *arena)
{
   const uint64_t map_size = align64(size, ARENA_ALIGNMENT);
   void *at = (void *)(uintptr_t)va;
   off_t phys = 0;

   int32_t err = allocate(map_size, ARENA_ALIGNMENT, CACHED, &phys);
   if (!err) {
      err = sceKernelMapDirectMemory(&at, map_size, PROT_CPU_GPU_RW, 0, phys, ARENA_ALIGNMENT);
      if (err)
         sceKernelReleaseDirectMemory(phys, map_size);
   }
   if (err || (uintptr_t)at != va) {
      mesa_loge("radv/console: no memory at the tessellation factor address (0x%08x, got %p), so tessellation will fault",
                (unsigned)err, at);
      return;
   }

   memset(at, 0, map_size);
   arena->tess_factor_va = va;
   arena->tess_factor_size = size;
}

bool
radv_console_grant(uint64_t va, uint64_t size)
{
   const int32_t err = sceKernelMprotect((void *)(uintptr_t)va, size, PROT_CPU_GPU_RW);
   if (err)
      mesa_loge("radv/console: no access to 0x%" PRIx64 "+0x%" PRIx64 ": 0x%08x", va, size, (unsigned)err);
   return !err;
}

void
radv_console_revoke(uint64_t va, uint64_t size)
{
   const int32_t err = sceKernelMprotect((void *)(uintptr_t)va, size, PROT_NO_ACCESS);
   if (err)
      mesa_logw_once("radv/console: freed memory stays accessible at 0x%" PRIx64 ": 0x%08x", va, (unsigned)err);
}

bool
radv_console_use_uncached(uint64_t va, uint64_t size, uint64_t *out_phys)
{
   const uint32_t page_size = getpagesize();
   void *at = (void *)(uintptr_t)va;
   off_t phys = 0;

   int32_t err = allocate(size, page_size, UNCACHED, &phys);
   if (err) {
      mesa_logw_once("radv/console: no uncached memory left (0x%08x), using cached memory", (unsigned)err);
      return false;
   }

   err = sceKernelMapDirectMemory(&at, size, PROT_CPU_GPU_RW, MAP_AT_ADDRESS, phys, page_size);
   if (err || (uintptr_t)at != va) {
      mesa_loge("radv/console: uncached memory did not map at 0x%" PRIx64 ": 0x%08x", va, (unsigned)err);
      sceKernelReleaseDirectMemory(phys, size);
      return false;
   }

   *out_phys = phys;
   return true;
}

void
radv_console_put_back(uint64_t va, uint64_t size, uint64_t phys)
{
   void *at = (void *)(uintptr_t)va;
   const off_t home = arena_phys + (va - arena_map);

   const int32_t err = sceKernelMapDirectMemory(&at, size, PROT_CPU_GPU_RW, MAP_AT_ADDRESS, home, getpagesize());
   if (err) {
      /* Do not release the uncached pages: they are still mapped, and the next buffer here can use them. */
      mesa_loge("radv/console: cached memory did not return to 0x%" PRIx64 ": 0x%08x", va, (unsigned)err);
      return;
   }
   sceKernelReleaseDirectMemory(phys, size);
}
