/*
 * Copyright 2026 Mikołaj Mikołajczyk
 * SPDX-License-Identifier: MIT
 *
 * The PS4's system calls. What they do, and how that was found, is in build-support/orbis/FINDINGS.md.
 */

#include "radv_console_platform.h"

#include "util/log.h"
#include "util/macros.h"

#include <inttypes.h>
#include <string.h>
#include <unistd.h>

#include <orbis/GnmDriver.h>
#include <orbis/libkernel.h>

/* The CPU and the GPU both read and write. */
#define PROT_CPU_GPU_RW 0x33
#define PROT_NO_ACCESS  0x00

#define MAP_AT_ADDRESS 0x10

/* Two buses reach the memory: ONION is coherent with the CPU's caches, GARLIC bypasses them. */

/* Sony's address for the tessellation factors. The GPU reads them here even after VGT_TF_MEMORY_BASE is written. */
#define TESS_FACTOR_VA   0xff0000000ull
#define TESS_FACTOR_SIZE (2 * 1024 * 1024)

#define ARENA_ALIGNMENT (2 * 1024 * 1024)

static uint64_t arena_map;
static uint64_t arena_phys;

void
radv_console_describe_gpu(uint64_t va_start, uint64_t va_end, struct radv_console_gpu *gpu)
{
   radv_console_describe_orbis(va_start, va_end, gpu);
}

static bool
map_arena(uint64_t size)
{
   const size_t total = sceKernelGetDirectMemorySize();
   void *map = NULL;
   off_t phys = 0;

   int32_t err = sceKernelAllocateDirectMemory(0, total, size, ARENA_ALIGNMENT, ORBIS_KERNEL_WB_ONION, &phys);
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

static void
map_tess_factors(struct radv_console_arena *arena)
{
   void *at = (void *)(uintptr_t)TESS_FACTOR_VA;
   off_t phys = 0;

   int32_t err = sceKernelAllocateDirectMemory(0, sceKernelGetDirectMemorySize(), TESS_FACTOR_SIZE, ARENA_ALIGNMENT,
                                               ORBIS_KERNEL_WB_ONION, &phys);
   if (!err) {
      err = sceKernelMapDirectMemory(&at, TESS_FACTOR_SIZE, PROT_CPU_GPU_RW, 0, phys, ARENA_ALIGNMENT);
      if (err)
         sceKernelReleaseDirectMemory(phys, TESS_FACTOR_SIZE);
   }
   if (err || (uintptr_t)at != TESS_FACTOR_VA) {
      mesa_loge("radv/console: no memory at the tessellation factor address (0x%08x, got %p), so tessellation will fault",
                (unsigned)err, at);
      return;
   }

   memset(at, 0, TESS_FACTOR_SIZE);
   arena->tess_factor_va = TESS_FACTOR_VA;
   arena->tess_factor_size = TESS_FACTOR_SIZE;
}

bool
radv_console_arena_create(uint64_t private_size, struct radv_console_arena *arena)
{
   /* The kernel commits the memory at once, and a request that was too large has frozen the console. */
   static const uint64_t sizes_mib[] = {1024, 512, 256, 128};
   uint64_t size = 0;

   for (unsigned i = 0; i < ARRAY_SIZE(sizes_mib) && !size; i++) {
      if (map_arena(sizes_mib[i] * 1024 * 1024))
         size = sizes_mib[i] * 1024 * 1024;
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
   map_tess_factors(arena);

   mesa_logi("radv/console: %" PRIu64 " MiB of GPU memory at 0x%" PRIx64, size / (1024 * 1024), arena->va_start);
   return true;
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

   int32_t err =
      sceKernelAllocateDirectMemory(0, sceKernelGetDirectMemorySize(), size, page_size, ORBIS_KERNEL_WC_GARLIC, &phys);
   if (err) {
      mesa_logw_once("radv/console: no GARLIC memory left (0x%08x), using ONION", (unsigned)err);
      return false;
   }

   err = sceKernelMapDirectMemory(&at, size, PROT_CPU_GPU_RW, MAP_AT_ADDRESS, phys, page_size);
   if (err || (uintptr_t)at != va) {
      mesa_loge("radv/console: GARLIC memory did not map at 0x%" PRIx64 ": 0x%08x", va, (unsigned)err);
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
      /* Do not release the GARLIC pages: they are still mapped, and the next buffer here can use them. */
      mesa_loge("radv/console: ONION memory did not return to 0x%" PRIx64 ": 0x%08x", va, (unsigned)err);
      return;
   }
   sceKernelReleaseDirectMemory(phys, size);
}

bool
radv_console_submit(uint32_t *dwords, unsigned count, volatile uint32_t *fence, uint32_t value)
{
   /* One buffer per call: the queue has stopped after calls with more. */
   void *buffers[] = {dwords};
   uint32_t sizes[] = {count * 4};

   /* What the CPU wrote to memory outside its caches must have arrived. */
   __builtin_ia32_sfence();
   sceGnmFlushGarlic();

   const int32_t err = sceGnmSubmitCommandBuffers(1, buffers, sizes, NULL, NULL);
   if (err)
      mesa_loge("radv/console: submission %u was refused: 0x%08x", value, (unsigned)err);
   return !err;
}

void
radv_console_pause(void)
{
   /* nanosleep() does not return here. */
   sceKernelUsleep(50);
}
