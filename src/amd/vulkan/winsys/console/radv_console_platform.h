/*
 * Copyright 2026 Mikołaj Mikołajczyk
 * SPDX-License-Identifier: MIT
 *
 * What one console must provide to the console winsys. The build compiles one implementation.
 */

#ifndef RADV_CONSOLE_PLATFORM_H
#define RADV_CONSOLE_PLATFORM_H

#include "ac_gpu_info.h"
#include "ac_linux_drm.h"

#include <stdbool.h>
#include <stdint.h>

/* A console's description of its GPU: only what cannot be derived. ac_derive_gpu_info() works out the rest.
 *
 * The three kernel structures are plain data here. Upstream's ac_fill_*() helpers take them, so any other type would
 * have to be translated into them.
 */
struct radv_console_gpu {
   const char *name;
   struct drm_amdgpu_info_device device;
   struct amdgpu_gpu_info tiling;
   struct drm_amdgpu_memory_info memory;
   struct drm_amdgpu_info_hw_ip gfx;
   bool needs_ngg_gs;
};

/* The GPU sees memory in [va_start, va_end). All 32-bit addresses must fall in one 4 GiB window, so the range must not
 * cross one. */
void radv_console_describe_gpu(uint64_t va_start, uint64_t va_end, struct radv_console_gpu *gpu);

/* What the consoles' implementations of it call. They need no console, so a computer has all of them. */
void radv_console_describe_orbis(uint64_t va_start, uint64_t va_end, struct radv_console_gpu *gpu);
void radv_console_describe_prospero(uint64_t va_start, uint64_t va_end, struct radv_console_gpu *gpu);

/* All memory the GPU can address without further work, mapped once per process and never given back.
 *
 * Addresses in [va_start, va_end) are handed out for buffers. They are reserved, but nothing may touch one before
 * radv_console_grant(). The private part is for the winsys itself and is accessible at once.
 */
struct radv_console_arena {
   uint64_t va_start;
   uint64_t va_end;
   uint32_t page_size;
   void *private_map;
   uint64_t private_size;

   /* Where the tessellation factors must be, or 0 when the driver may choose. The PS4 reads them from this address,
    * whatever the register says, and the PS5's system names the same one. */
   uint64_t tess_factor_va;
   uint64_t tess_factor_size;
};

bool radv_console_arena_create(uint64_t private_size, struct radv_console_arena *arena);

/* The part of it that both consoles share, in radv_console_direct_memory.c. That file also has the four functions below. */
bool radv_console_direct_memory_create(uint64_t private_size, struct radv_console_arena *arena);
/* Puts memory at the address where the system wants the tessellation factors, and notes it in the arena. */
void radv_console_map_tess_factors(uint64_t va, uint64_t size, struct radv_console_arena *arena);

/* Tells the system how RADV uses the tessellation rings, where the GPU ignores the registers in our streams. factor_size
 * is in bytes, and hs_offchip_param is the value of VGT_HS_OFFCHIP_PARAM. */
void radv_console_set_tess_rings(uint64_t factor_va, uint32_t factor_size, uint32_t hs_offchip_param);

/* Give the CPU and the GPU access to a range, or take it away. Both cover whole pages. A range without access keeps its
 * address, so nothing else in the process can move in. */
bool radv_console_grant(uint64_t va, uint64_t size);
void radv_console_revoke(uint64_t va, uint64_t size);

/* Put a granted range on memory that bypasses the CPU's caches. Returns false when there is none, and then the range
 * keeps the memory it has. radv_console_put_back() undoes it and leaves the range accessible. */
bool radv_console_use_uncached(uint64_t va, uint64_t size, uint64_t *phys);
void radv_console_put_back(uint64_t va, uint64_t size, uint64_t phys);

/* Hand commands to the GPU. They write value to fence when they finish. A computer runs nothing, so there this call
 * writes it. */
bool radv_console_submit(uint32_t *dwords, unsigned count, volatile uint32_t *fence, uint32_t value);

/* The GPU has finished everything that it was given. The caller holds the ring's lock. */
void radv_console_idle(void);

/* Give the processor to somebody else for a moment, in a loop that waits for the GPU. */
void radv_console_pause(void);

#endif
