/*
 * Copyright 2026 Mikołaj Mikołajczyk
 * SPDX-License-Identifier: MIT
 *
 * The PlayStation 5's system calls. Commands go through AGC, Sony's graphics library.
 */

#include "radv_console_platform.h"

#include "util/log.h"

#include <prospero/libSceAgc.h>
#include <prospero/libSceAgcDriver.h>
#include <prospero/libkernel.h>

/* Any version from 0 to 10 has the same defaults, and RADV sets all state itself. */
#define AGC_VERSION 8

void
radv_console_describe_gpu(uint64_t va_start, uint64_t va_end, struct radv_console_gpu *gpu)
{
   radv_console_describe_prospero(va_start, va_end, gpu);
}

bool
radv_console_arena_create(uint64_t private_size, struct radv_console_arena *arena)
{
   uint64_t tess_factor_va;
   uint32_t tess_factor_size;

   /* The driver puts a default state in front of the first submission. This call prepares it, and without it the GPU
    * hangs there. */
   int32_t err = sceAgcInit(AGC_VERSION);
   if (err) {
      mesa_loge("radv/console: sceAgcInit: 0x%08x", (unsigned)err);
      return false;
   }

   if (!radv_console_direct_memory_create(private_size, arena))
      return false;

   err = sceAgcDriverGetTFRing(&tess_factor_va, &tess_factor_size);
   if (err)
      mesa_logw("radv/console: sceAgcDriverGetTFRing: 0x%08x", (unsigned)err);
   else
      radv_console_map_tess_factors(tess_factor_va, tess_factor_size, arena); /* The system gives an address only. */
   return true;
}

void
radv_console_set_tess_rings(uint64_t factor_va, uint32_t factor_size, uint32_t hs_offchip_param)
{
   /* When the sizes differ from RADV's, some draws lose their patches. */
   int32_t err = sceAgcDriverSetTFRing(factor_va, factor_size);
   if (err)
      mesa_loge("radv/console: sceAgcDriverSetTFRing: 0x%08x", (unsigned)err);

   err = sceAgcDriverSetHsOffchipParam(hs_offchip_param >> 16, hs_offchip_param & 0xffff);
   if (err)
      mesa_loge("radv/console: sceAgcDriverSetHsOffchipParam: 0x%08x", (unsigned)err);
}

bool
radv_console_submit(uint32_t *dwords, unsigned count, volatile uint32_t *fence, uint32_t value)
{
   const struct {
      uint64_t va;
      uint32_t dwords;
      uint32_t unknown[5];
   } stream = {.va = (uintptr_t)dwords, .dwords = count};

   /* What the CPU wrote to memory outside its caches must have arrived. */
   __builtin_ia32_sfence();

   int32_t err = sceAgcDriverSubmitDcb(&stream);
   if (err) {
      mesa_loge("radv/console: submission %u was refused: 0x%08x", value, (unsigned)err);
      return false;
   }

   /* The system may stop the GPU here. It kills a program that it wants to close and that gives it no such point. The
    * GPU also starts at once then: otherwise a submission can wait for the next vertical blank. The price is that the next
    * submission waits until this one is nearly done. */
   err = sceAgcSuspendPoint();
   if (err)
      mesa_logw("radv/console: sceAgcSuspendPoint after submission %u: 0x%08x", value, (unsigned)err);
   return true;
}

void
radv_console_idle(void)
{
   /* Each submission has its suspend point. */
}

void
radv_console_pause(void)
{
   sceKernelUsleep(50);
}
