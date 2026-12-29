/*
 * Copyright 2026 Mikołaj Mikołajczyk
 * SPDX-License-Identifier: MIT
 *
 * The PlayStation 5. Nothing works yet: there is no GPU memory, so the driver reports that it found no device. The file
 * shows that the platform interface is all a console has to provide.
 */

#include "radv_console_platform.h"

#include "util/log.h"

bool
radv_console_arena_create(uint64_t private_size, struct radv_console_arena *arena)
{
   mesa_loge("radv/console: the PlayStation 5 is not supported yet");
   return false;
}

void
radv_console_describe_gpu(uint64_t va_start, uint64_t va_end, struct radv_console_gpu *gpu)
{
   radv_console_describe_prospero(va_start, va_end, gpu);
}

/* The rest is not reached without an arena. */

bool
radv_console_grant(uint64_t va, uint64_t size)
{
   return false;
}

void
radv_console_revoke(uint64_t va, uint64_t size)
{
}

bool
radv_console_use_uncached(uint64_t va, uint64_t size, uint64_t *phys)
{
   return false;
}

void
radv_console_put_back(uint64_t va, uint64_t size, uint64_t phys)
{
}

bool
radv_console_submit(uint32_t *dwords, unsigned count, volatile uint32_t *fence, uint32_t value)
{
   return false;
}

void
radv_console_pause(void)
{
}
