/*
 * Copyright 2026 Mikołaj Mikołajczyk
 * SPDX-License-Identifier: MIT
 *
 * Buffers. The CPU and the GPU share one address space, so a buffer has one address and is always mapped.
 */

#include "radv_console_winsys.h"

#include "util/log.h"
#include "util/u_atomic.h"
#include "util/u_math.h"
#include "util/u_memory.h"

#include <inttypes.h>
#include <string.h>

struct radv_console_bo {
   struct radeon_winsys_bo base;
   struct radv_console_range *range;
   struct radeon_bo_metadata metadata;
};

static struct radv_console_bo *
radv_console_bo(struct radeon_winsys_bo *bo)
{
   return (struct radv_console_bo *)bo;
}

static void
count_bo(struct radv_console_winsys *ws, const struct radeon_winsys_bo *bo, int sign)
{
   const int64_t size = sign * (int64_t)align64(bo->size, ws->info.gart_page_size);

   if (bo->initial_domain & RADEON_DOMAIN_VRAM)
      p_atomic_add(bo->vram_no_cpu_access ? &ws->usage->vram : &ws->usage->vram_vis, size);
   if (bo->initial_domain & RADEON_DOMAIN_GTT)
      p_atomic_add(&ws->usage->gtt, size);
}

/* A program that does not check for this often shows only a black screen. */
static void
report_no_memory(struct radv_console_winsys *ws, uint64_t size, bool addr32)
{
   static unsigned reports;

   /* Each line blocks on the console, and some programs allocate until it fails on purpose. */
   if (p_atomic_inc_return(&reports) > 8)
      return;

   const struct radv_console_arena *arena = &ws->memory->arena;
   mesa_loge("radv/console: no room for a buffer of %" PRIu64 " KiB%s: %" PRIu64 " of %" PRIu64 " MiB are in use",
             DIV_ROUND_UP(size, 1024), addr32 ? " with a 32-bit address" : "",
             radv_console_memory_usage(ws->memory) / (1024 * 1024),
             (arena->va_end - arena->va_start) / (1024 * 1024));
}

static VkResult
bo_create(struct radeon_winsys *rws, uint64_t size, unsigned alignment, enum radeon_bo_domain domain,
          enum radeon_bo_flag flags, unsigned priority, uint64_t replay_address, struct radeon_winsys_bo **out_bo)
{
   struct radv_console_winsys *ws = radv_console_winsys(rws);

   *out_bo = NULL;

   /* Sparse buffers need page tables of our own, and has_sparse is false. */
   if (flags & RADEON_FLAG_VIRTUAL)
      return VK_ERROR_FEATURE_NOT_PRESENT;

   struct radv_console_bo *bo = CALLOC_STRUCT(radv_console_bo);
   if (!bo)
      return VK_ERROR_OUT_OF_HOST_MEMORY;

   /* vkUpdateDescriptorSets copies descriptors out of their pool, and the CPU reads uncached memory very slowly. */
   const enum radeon_bo_flag pool_flags = RADEON_FLAG_READ_ONLY | RADEON_FLAG_32BIT;
   const bool is_descriptor_pool = priority == RADV_BO_PRIORITY_DESCRIPTOR && (flags & pool_flags) == pool_flags;

   const struct radv_console_range_request request = {
      .size = size,
      .alignment = size >= ws->info.pte_fragment_size ? MAX2(alignment, ws->info.pte_fragment_size) : alignment,
      .fixed_va = replay_address,
      .addr32 = flags & RADEON_FLAG_32BIT,
      .uncached = (domain & RADEON_DOMAIN_VRAM) && !is_descriptor_pool,
      .pad_page = flags & RADEON_FLAG_VM_PAD_1PAGE,
   };
   bo->range = radv_console_range_alloc(ws->memory, &request);
   if (!bo->range) {
      if (!replay_address)
         report_no_memory(ws, size, request.addr32);
      FREE(bo);
      return replay_address ? VK_ERROR_INVALID_OPAQUE_CAPTURE_ADDRESS : VK_ERROR_OUT_OF_DEVICE_MEMORY;
   }

   bo->base.va = bo->range->va;
   bo->base.size = size;
   bo->base.initial_domain = domain;
   bo->base.vram_no_cpu_access = (domain & RADEON_DOMAIN_VRAM) && (flags & RADEON_FLAG_NO_CPU_ACCESS);
   bo->base.is_local = true; /* nothing has to be made resident */
   bo->base.obj_id = (uintptr_t)bo;

   /* RADV expects zeroes, because amdgpu hands out only cleared memory. This may be memory the process used before. */
   memset((void *)(uintptr_t)bo->base.va, 0, size);

   count_bo(ws, &bo->base, 1);
   *out_bo = &bo->base;
   return VK_SUCCESS;
}

static void
bo_destroy(struct radeon_winsys *rws, struct radeon_winsys_bo *rbo)
{
   struct radv_console_winsys *ws = radv_console_winsys(rws);
   struct radv_console_bo *bo = radv_console_bo(rbo);

   count_bo(ws, rbo, -1);
   radv_console_range_free(ws->memory, bo->range);
   FREE(bo);
}

static void *
bo_map(struct radeon_winsys *rws, struct radeon_winsys_bo *bo, bool use_fixed_addr, void *fixed_addr)
{
   void *map = (void *)(uintptr_t)bo->va;

   return use_fixed_addr && fixed_addr != map ? NULL : map;
}

static void
bo_unmap(struct radeon_winsys *rws, struct radeon_winsys_bo *bo, bool replace)
{
   /* The GPU uses the same mapping. */
}

static VkResult
bo_from_ptr(struct radeon_winsys *rws, void *pointer, uint64_t size, unsigned priority,
            struct radeon_winsys_bo **out_bo)
{
   /* The GPU cannot reach memory outside the arena. */
   *out_bo = NULL;
   return VK_ERROR_INVALID_EXTERNAL_HANDLE;
}

static VkResult
bo_from_fd(struct radeon_winsys *rws, int fd, unsigned priority, struct radeon_winsys_bo **out_bo,
           uint64_t *alloc_size)
{
   *out_bo = NULL;
   return VK_ERROR_INVALID_EXTERNAL_HANDLE;
}

static bool
bo_get_fd(struct radeon_winsys *rws, struct radeon_winsys_bo *bo, int *fd)
{
   return false;
}

static bool
bo_get_flags_from_fd(struct radeon_winsys *rws, int fd, enum radeon_bo_domain *domains, enum radeon_bo_flag *flags)
{
   return false;
}

static void
bo_set_metadata(struct radeon_winsys *rws, struct radeon_winsys_bo *bo, struct radeon_bo_metadata *md)
{
   radv_console_bo(bo)->metadata = *md;
}

static void
bo_get_metadata(struct radeon_winsys *rws, struct radeon_winsys_bo *bo, struct radeon_bo_metadata *md)
{
   *md = radv_console_bo(bo)->metadata;
}

static VkResult
bo_virtual_bind(struct radeon_winsys *rws, struct radeon_winsys_bo *parent, uint64_t offset, uint64_t size,
                struct radeon_winsys_bo *bo, uint64_t bo_offset)
{
   return VK_ERROR_FEATURE_NOT_PRESENT;
}

static VkResult
bo_make_resident(struct radeon_winsys *rws, struct radeon_winsys_bo *bo, bool resident)
{
   return VK_SUCCESS;
}

static void
dump_bo_ranges(struct radeon_winsys *rws, FILE *file)
{
   radv_console_memory_dump(radv_console_winsys(rws)->memory, file);
}

static void
dump_bo_log(struct radeon_winsys *rws, FILE *file)
{
   /* No history is kept. The ranges above include the ones that were freed and not yet released. */
}

void
radv_console_bo_init_functions(struct radv_console_winsys *ws)
{
   ws->base.buffer_create = bo_create;
   ws->base.buffer_destroy = bo_destroy;
   ws->base.buffer_map = bo_map;
   ws->base.buffer_unmap = bo_unmap;
   ws->base.buffer_from_ptr = bo_from_ptr;
   ws->base.buffer_from_fd = bo_from_fd;
   ws->base.buffer_get_fd = bo_get_fd;
   ws->base.buffer_get_flags_from_fd = bo_get_flags_from_fd;
   ws->base.buffer_set_metadata = bo_set_metadata;
   ws->base.buffer_get_metadata = bo_get_metadata;
   ws->base.buffer_virtual_bind = bo_virtual_bind;
   ws->base.buffer_make_resident = bo_make_resident;
   ws->base.dump_bo_ranges = dump_bo_ranges;
   ws->base.dump_bo_log = dump_bo_log;
}
