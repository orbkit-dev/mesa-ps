/*
 * Copyright 2026 Mikołaj Mikołajczyk
 * SPDX-License-Identifier: MIT
 *
 * RADV's winsys for consoles, which have no DRM kernel.
 */

#include "radv_console_winsys.h"
#include "radv_console_platform.h"

#include "tools/radv_debug.h"

#include "util/macros.h"
#include "util/os_time.h"
#include "util/simple_mtx.h"
#include "util/u_atomic.h"
#include "util/u_memory.h"

#include <stdio.h>
#include <string.h>

bool
radv_console_query_gpu_info(uint64_t va_start, uint64_t va_end, bool compiler_compat_mode, struct radeon_info *info)
{
   struct radv_console_gpu gpu;

   memset(info, 0, sizeof(*info));
   radv_console_describe_gpu(va_start, va_end, &gpu);

   /* RADV chooses features by the version of the amdgpu interface. This is the oldest one it accepts. */
   info->is_amdgpu = true;
   info->drm_major = AC_AMDGPU_DRM_MAJOR;
   info->drm_minor = AC_AMDGPU_DRM_MINOR;

   /* No other queue exists: Sony's compute queues have an interface of their own. */
   if (!ac_fill_hw_ip_info(info, &gpu.device, AMD_IP_GFX, &gpu.gfx))
      return false;
   info->ip[AMD_IP_GFX].num_instances = 1;

   info->address32_hi = va_start >> 32;

   if (!ac_derive_gpu_info(info, &gpu.device, &gpu.tiling, &gpu.memory, compiler_compat_mode))
      return false;

   snprintf(info->marketing_name, sizeof(info->marketing_name), "%s", gpu.name);
   info->compiler_info.needs_ngg_gs = gpu.needs_ngg_gs;

   /* Everything mapped stays resident, and the GPU cannot reach memory outside the arena. There are no sync files. The
    * sync type has no timelines, so the physical device installs Mesa's emulation, and they work. */
   info->has_vm_always_valid = true;
   info->has_userptr = false;
   info->has_sparse = false;
   info->has_fence_to_handle = false;
   info->has_timeline_syncobj = true;

   /* Mesa's own estimate for GFX7, and RADV's fixed limit for the video queues. */
   info->max_submitted_ibs[AMD_IP_GFX] = 192;
   for (enum amd_ip_type ip_type = AMD_IP_UVD; ip_type <= AMD_IP_VCN_ENC; ip_type++)
      info->max_submitted_ibs[ip_type] = 1;

   /* RADV clears this bit in SMEM addresses. No address here has it set. */
   if (info->compiler_info.has_smem_with_null_prt_bug)
      info->address_prt_wa_control_bit = 47;

   return true;
}

/* Direct memory is mapped once and kept, because the console has no way to give the addresses back safely. */
static struct {
   simple_mtx_t mutex;
   bool tried;
   bool valid;
   struct radv_console_memory memory;
   struct radv_console_ring ring;
   struct radv_console_usage usage;
} process = {.mutex = SIMPLE_MTX_INITIALIZER};

struct radv_console_memory *
radv_console_get_memory(void)
{
   assert(process.valid);
   return &process.memory;
}

struct radv_console_ring *
radv_console_get_ring(void)
{
   assert(process.valid);
   return &process.ring;
}

static bool
gpu_is_idle(void *data, bool wait)
{
   struct radv_console_ring *ring = data;

   return radv_console_ring_wait(ring, radv_console_ring_submitted(ring),
                                 wait ? os_time_get_absolute_timeout(1000000000ull) : 0);
}

static bool
init_process(void)
{
   simple_mtx_lock(&process.mutex);
   if (!process.tried) {
      struct radv_console_arena arena;

      process.tried = true;
      if (radv_console_arena_create(RADV_CONSOLE_RING_BYTES, &arena)) {
         radv_console_ring_init(&process.ring, arena.private_map);
         radv_console_memory_init(&process.memory, &arena, gpu_is_idle, &process.ring);
         process.valid = true;
      }
   }
   simple_mtx_unlock(&process.mutex);
   return process.valid;
}

VkResult
radv_console_winsys_query_info(const BITSET_WORD *debug_flags, struct radeon_winsys_info *info)
{
   memset(info, 0, sizeof(*info));

   if (!init_process())
      return VK_ERROR_INITIALIZATION_FAILED;

   const struct radv_console_arena *arena = &process.memory.arena;
   if (!radv_console_query_gpu_info(arena->va_start, arena->va_end,
                                    !BITSET_TEST(debug_flags, RADV_DEBUG_NO_CACHE_COMPAT), &info->base))
      return VK_ERROR_INITIALIZATION_FAILED;

   if (arena->tess_factor_va) {
      assert(info->base.tess_factor_ring_size <= arena->tess_factor_size);
      info->base.tess_factor_ring_va = arena->tess_factor_va;
   }

   if (info->base.compiler_info.needs_ngg_gs)
      info->base.ngg_streamout_state_va = (uintptr_t)process.ring.streamout_state;

   simple_mtx_lock(&process.mutex);
   if (!process.ring.gfx_level) {
      process.ring.gfx_level = info->base.gfx_level;
      if (arena->tess_factor_va)
         radv_console_set_tess_rings(arena->tess_factor_va, info->base.tess_factor_ring_size, info->base.hs_offchip_param);
   }
   simple_mtx_unlock(&process.mutex);

   /* global_priority_mask stays empty: there is one ring. */
   info->syncobj_sync_type = radv_console_sync_type;
   return VK_SUCCESS;
}

void
radv_console_winsys_query_heap_info(struct radeon_winsys_heap_info *heap_info)
{
   const uint64_t usage = radv_console_memory_usage(&process.memory);

   /* Both heaps are the same memory. */
   *heap_info = (struct radeon_winsys_heap_info){
      .allocated_vram = p_atomic_read(&process.usage.vram),
      .allocated_vram_vis = p_atomic_read(&process.usage.vram_vis),
      .allocated_gtt = p_atomic_read(&process.usage.gtt),
      .vram_usage = usage,
      .vram_vis_usage = usage,
      .gtt_usage = usage,
   };
}

static void
winsys_destroy(struct radeon_winsys *ws)
{
   FREE(ws);
}

static uint64_t
query_value(struct radeon_winsys *rws, enum radeon_value_id value)
{
   const struct radv_console_winsys *ws = radv_console_winsys(rws);

   switch (value) {
   case RADEON_ALLOCATED_VRAM:
      return p_atomic_read(&ws->usage->vram);
   case RADEON_ALLOCATED_VRAM_VIS:
      return p_atomic_read(&ws->usage->vram_vis);
   case RADEON_ALLOCATED_GTT:
      return p_atomic_read(&ws->usage->gtt);
   case RADEON_VRAM_USAGE:
   case RADEON_VRAM_VIS_USAGE:
   case RADEON_GTT_USAGE:
      return radv_console_memory_usage(ws->memory);
   default:
      /* No interface is known for the GPU's clock, its sensors or its paging. */
      return 0;
   }
}

static bool
read_registers(struct radeon_winsys *ws, unsigned reg_offset, unsigned num_registers, uint32_t *out)
{
   return false;
}

static bool
query_gpuvm_fault(struct radeon_winsys *ws, struct radv_winsys_gpuvm_fault_info *fault_info)
{
   return false;
}

static int
get_fd(struct radeon_winsys *ws)
{
   return -1;
}

static struct util_sync_provider *
get_sync_provider(struct radeon_winsys *ws)
{
   /* For DRM only. */
   return NULL;
}

static int
reserve_vmid(struct radeon_winsys *ws)
{
   return -1;
}

static void
unreserve_vmid(struct radeon_winsys *ws)
{
}

VkResult
radv_console_winsys_create(const struct radeon_info *info, struct radeon_winsys **winsys)
{
   struct radv_console_winsys *ws = CALLOC_STRUCT(radv_console_winsys);
   if (!ws)
      return VK_ERROR_OUT_OF_HOST_MEMORY;

   ws->info = *info;
   ws->memory = radv_console_get_memory();
   ws->ring = radv_console_get_ring();
   ws->usage = &process.usage;

   ws->base.destroy = winsys_destroy;
   ws->base.query_value = query_value;
   ws->base.read_registers = read_registers;
   ws->base.query_gpuvm_fault = query_gpuvm_fault;
   ws->base.get_fd = get_fd;
   ws->base.get_sync_provider = get_sync_provider;
   ws->base.copy_sync_payloads = radv_console_copy_sync_payloads;
   ws->base.reserve_vmid = reserve_vmid;
   ws->base.unreserve_vmid = unreserve_vmid;
   radv_console_bo_init_functions(ws);
   radv_console_cs_init_functions(ws);

   *winsys = &ws->base;
   return VK_SUCCESS;
}

uint64_t
radv_console_gpu_submitted(void)
{
   return radv_console_ring_submitted(radv_console_get_ring());
}

bool
radv_console_gpu_wait(uint64_t number, uint64_t timeout_ns)
{
   return radv_console_ring_wait(radv_console_get_ring(), number, os_time_get_absolute_timeout(timeout_ns));
}
