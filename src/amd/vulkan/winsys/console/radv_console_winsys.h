/*
 * Copyright 2026 Mikołaj Mikołajczyk
 * SPDX-License-Identifier: MIT
 */

#ifndef RADV_CONSOLE_WINSYS_H
#define RADV_CONSOLE_WINSYS_H

#include "ac_gpu_info.h"

#include "radv_console_memory.h"
#include "radv_console_ring.h"
#include "radv_radeon_winsys.h"
#include "radv_winsys_info.h"
#include "util/bitset.h"
#include "vk_sync.h"

/* Bytes, for the memory budget. */
struct radv_console_usage {
   uint64_t vram;     /* what the CPU cannot map */
   uint64_t vram_vis; /* what it can */
   uint64_t gtt;
};

struct radv_console_winsys {
   struct radeon_winsys base;
   struct radeon_info info;

   /* The process has one of each, for all of its devices. */
   struct radv_console_memory *memory;
   struct radv_console_ring *ring;

   struct radv_console_usage *usage;
};

static inline struct radv_console_winsys *
radv_console_winsys(struct radeon_winsys *ws)
{
   return (struct radv_console_winsys *)ws;
}

/* Valid once a physical device exists. */
struct radv_console_memory *radv_console_get_memory(void);
struct radv_console_ring *radv_console_get_ring(void);

VkResult radv_console_winsys_query_info(const BITSET_WORD *debug_flags, struct radeon_winsys_info *info);
void radv_console_winsys_query_heap_info(struct radeon_winsys_heap_info *heap_info);
VkResult radv_console_winsys_create(const struct radeon_info *info, struct radeon_winsys **winsys);

/* For the swapchain in src/vulkan/wsi, which declares them itself: the number of the last submission, and a wait for one. */
uint64_t radv_console_gpu_submitted(void);
bool radv_console_gpu_wait(uint64_t number, uint64_t timeout_ns);

/* Fills radeon_info for a console whose GPU sees memory in [va_start, va_end). */
bool radv_console_query_gpu_info(uint64_t va_start, uint64_t va_end, bool compiler_compat_mode,
                                 struct radeon_info *info);

void radv_console_bo_init_functions(struct radv_console_winsys *ws);
void radv_console_cs_init_functions(struct radv_console_winsys *ws);

extern const struct vk_sync_type radv_console_sync_type;

/* Waits until everything that signals the syncs is submitted. Returns the number of the last such submission. */
uint64_t radv_console_sync_wait_submitted(uint32_t wait_count, const struct vk_sync_wait *waits);
/* The syncs become signalled when the GPU finishes the submission with this number. */
void radv_console_sync_signal_at(uint32_t signal_count, const struct vk_sync_signal *signals, uint64_t number);
VkResult radv_console_copy_sync_payloads(struct vk_device *device, uint32_t wait_count,
                                         const struct vk_sync_wait *waits, uint32_t signal_count,
                                         const struct vk_sync_signal *signals);

#endif
