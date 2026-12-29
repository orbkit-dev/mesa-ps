/*
 * Copyright 2026 Mikołaj Mikołajczyk
 * SPDX-License-Identifier: MIT
 *
 * Describes the PlayStation 5's GPU to RADV, as Mesa's nearest chip: the BC-250's GFX1013.
 *
 * Nothing here was read from a console, except the number of pipes, which the display's tiling shows. The rest is what
 * is publicly known of the PlayStation 5, or a real Navi 10 as src/amd/common/amdgpu_devices.c records it.
 */

#include "radv_console_platform.h"

#include "util/bitscan.h"
#include "util/macros.h"

#include <string.h>
#include <unistd.h>

static void
describe_device(uint64_t va_start, uint64_t va_end, struct drm_amdgpu_info_device *d)
{
   const uint32_t page_size = getpagesize();

   d->family = 143; /* FAMILY_NV */
   d->external_rev = 0x82; /* the first of AMDGPU_GFX1013_RANGE */

   d->num_shader_engines = 2;
   d->num_shader_arrays_per_engine = 2;
   d->num_cu_per_sh = 10;
   d->cu_active_number = 36;
   /* Guess: which four of the 40 units are off. They go in pairs. */
   for (unsigned se = 0; se < d->num_shader_engines; se++) {
      d->cu_bitmap[se][0] = BITFIELD_MASK(10);
      d->cu_bitmap[se][1] = BITFIELD_MASK(8);
   }
   d->num_rb_pipes = 16;
   d->enabled_rb_pipes_mask = 0xffff;
   d->num_tcc_blocks = 16;

   d->gpu_counter_freq = 100000;   /* kHz */
   d->max_engine_clock = 2233000;  /* kHz */
   d->max_memory_clock = 1750000;  /* kHz */

   d->vram_type = AMDGPU_VRAM_TYPE_GDDR6;
   d->vram_bit_width = 256;
   d->virtual_address_offset = va_start;
   d->virtual_address_max = va_end;
   d->virtual_address_alignment = page_size;
   d->gart_page_size = page_size;
   d->pte_fragment_size = 2 * 1024 * 1024;
   d->ids_flags = AMDGPU_IDS_FLAGS_FUSION;

   /* Navi 10's. */
   d->wave_front_size = 32;
   d->num_shader_visible_vgprs = 1024;
   d->num_hw_gfx_contexts = 8;
   d->gc_double_offchip_lds_buf = 1;
   d->ce_ram_size = 65536;
   d->gs_vgt_table_depth = 32;
   d->gs_prim_buffer_depth = 1792;
   d->max_gs_waves_per_vgt = 32;
   d->pa_sc_tile_steering_override = 0x122000;
}

void
radv_console_describe_prospero(uint64_t va_start, uint64_t va_end, struct radv_console_gpu *gpu)
{
   memset(gpu, 0, sizeof(*gpu));

   gpu->name = "PlayStation 5 (RADV PROSPERO)";
   gpu->needs_ngg_gs = true; /* it ignores VGT_GSVS_RING_SIZE in our streams, and the system has no call for it */
   describe_device(va_start, va_end, &gpu->device);

   /* Navi 10's, which also has 16 pipes. */
   gpu->tiling.gb_addr_cfg = 0x00100044;

   /* One pool, reported for every heap. */
   gpu->memory.vram.total_heap_size = va_end - va_start;
   gpu->memory.cpu_accessible_vram.total_heap_size = va_end - va_start;
   gpu->memory.gtt.total_heap_size = va_end - va_start;

   gpu->gfx.hw_ip_version_major = 10;
   gpu->gfx.hw_ip_version_minor = 1;
   gpu->gfx.available_rings = 0x1;
   gpu->gfx.ib_start_alignment = 32;
   gpu->gfx.ib_size_alignment = 32;
}
