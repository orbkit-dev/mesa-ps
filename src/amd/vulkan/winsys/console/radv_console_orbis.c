/*
 * Copyright 2026 Mikołaj Mikołajczyk
 * SPDX-License-Identifier: MIT
 *
 * The PS4's system calls. What they do, and how that was found, is in build-support/orbis/FINDINGS.md.
 */

#include "radv_console_platform.h"

#include "util/log.h"
#include "util/os_time.h"
#include "util/u_atomic.h"

#include <string.h>

#include <orbis/GnmDriver.h>
#include <orbis/libkernel.h>

/* Sony's address for the tessellation factors. The GPU reads them here even after VGT_TF_MEMORY_BASE is written. */
#define TESS_FACTOR_VA        0xff0000000ull
#define TESS_FACTOR_SIZE      (2 * 1024 * 1024)
#define TESS_FACTOR_ALIGNMENT (2 * 1024 * 1024)

#define PROT_CPU_GPU_RW 0x33

void
radv_console_describe_gpu(uint64_t va_start, uint64_t va_end, struct radv_console_gpu *gpu)
{
   radv_console_describe_orbis(va_start, va_end, gpu);
}

static void
map_tess_factors(struct radv_console_arena *arena)
{
   void *at = (void *)(uintptr_t)TESS_FACTOR_VA;
   off_t phys = 0;

   int32_t err = sceKernelAllocateDirectMemory(0, sceKernelGetDirectMemorySize(), TESS_FACTOR_SIZE, TESS_FACTOR_ALIGNMENT,
                                               ORBIS_KERNEL_WB_ONION, &phys);
   if (!err) {
      err = sceKernelMapDirectMemory(&at, TESS_FACTOR_SIZE, PROT_CPU_GPU_RW, 0, phys, TESS_FACTOR_ALIGNMENT);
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
   if (!radv_console_direct_memory_create(private_size, arena))
      return false;

   map_tess_factors(arena);
   return true;
}

/* Tells the system that a frame is complete. It can stop the GPU only there, and it kills a program that it wants to
 * close and that never says so.
 *
 * The next submission then waits until the GPU is idle. So this happens when it is idle anyway, and once a second when
 * it never is. The caller holds the ring's lock. */
static void
end_frame(bool idle)
{
   static int64_t last;
   const int64_t now = os_time_get_nano();

   if (!idle && now - last < 1000000000)
      return;

   last = now;
   const int32_t err = sceGnmSubmitDone();
   if (err)
      mesa_logw("radv/console: sceGnmSubmitDone: 0x%08x", (unsigned)err);
}

bool
radv_console_submit(uint32_t *dwords, unsigned count, volatile uint32_t *fence, uint32_t value)
{
   /* One buffer per call: the queue has stopped after calls with more. */
   void *buffers[] = {dwords};
   uint32_t sizes[] = {count * 4};

   end_frame(p_atomic_read(fence) == value - 1);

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
