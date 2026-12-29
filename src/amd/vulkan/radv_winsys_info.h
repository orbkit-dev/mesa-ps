/*
 * Copyright © 2016 Red Hat.
 * Copyright © 2016 Bas Nieuwenhuizen
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef RADV_WINSYS_INFO_H
#define RADV_WINSYS_INFO_H

#include "ac_gpu_info.h"

#include "vk_sync.h"

/* What a winsys tells the physical device before it is created. */
struct radeon_winsys_info {
   struct radeon_info base;
   struct vk_sync_type syncobj_sync_type;
   uint32_t global_priority_mask;
};

struct radeon_winsys_heap_info {
   uint64_t allocated_vram;
   uint64_t vram_usage;
   uint64_t allocated_vram_vis;
   uint64_t vram_vis_usage;
   uint64_t allocated_gtt;
   uint64_t gtt_usage;
};

#endif /* RADV_WINSYS_INFO_H */
