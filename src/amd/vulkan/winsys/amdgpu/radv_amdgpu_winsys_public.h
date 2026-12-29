/*
 * Copyright © 2016 Red Hat.
 * Copyright © 2016 Bas Nieuwenhuizen
 *
 * based on amdgpu winsys.
 * Copyright © 2011 Marek Olšák <maraeo@gmail.com>
 * Copyright © 2015 Advanced Micro Devices, Inc.
 *
 * SPDX-License-Identifier: MIT
 */

#ifndef RADV_AMDGPU_WINSYS_PUBLIC_H
#define RADV_AMDGPU_WINSYS_PUBLIC_H

#include "ac_gpu_info.h"
#include "ac_linux_drm.h"

#include "util/bitset.h"
#include "radv_winsys_info.h"

VkResult radv_amdgpu_winsys_create(int fd, const struct radeon_info *info, const BITSET_WORD *debug_flags,
                                   uint64_t perftest_flags, bool is_virtio, struct radeon_winsys **winsys);

VkResult radv_amdgpu_winsys_query_info(int fd, const BITSET_WORD *debug_flags, bool is_virtio,
                                       struct radeon_winsys_info *info);

int radv_amdgpu_winsys_query_heap_info(ac_drm_device *dev, struct radeon_winsys_heap_info *heap_info);

#endif /* RADV_AMDGPU_WINSYS_PUBLIC_H */
