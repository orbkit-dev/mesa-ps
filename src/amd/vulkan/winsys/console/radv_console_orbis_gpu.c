/*
 * Copyright 2026 Mikołaj Mikołajczyk
 * SPDX-License-Identifier: MIT
 *
 * The PS4. Every number here is explained, with how sure it is, in build-support/orbis/FINDINGS.md.
 */

#include "radv_console_platform.h"

#include "orbis_tile_tables.h"

#include "util/macros.h"

#include <string.h>
#include <unistd.h>

static void
describe_device(uint64_t va_start, uint64_t va_end, struct drm_amdgpu_info_device *d)
{
   const uint32_t page_size = getpagesize();

   /* The PCI id selects Liverpool. The family and revision are Bonaire's, for addrlib. */
   d->device_id = 0x9920; /* guess: the id is not known, and only the lookup uses it */
   d->family = 120;       /* FAMILY_CI */
   d->external_rev = 21;
   d->chip_rev = 1;
   d->ids_flags = AMDGPU_IDS_FLAGS_FUSION;

   d->num_shader_engines = 2;
   d->num_shader_arrays_per_engine = 1;
   d->num_cu_per_sh = 9;
   d->cu_active_number = 18;
   for (unsigned se = 0; se < d->num_shader_engines; se++)
      d->cu_bitmap[se][0] = BITFIELD_MASK(d->num_cu_per_sh);
   d->num_rb_pipes = 8;
   d->enabled_rb_pipes_mask = 0xff;
   d->num_tcc_blocks = 8; /* guess: the Linux port uses 4 */

   d->gpu_counter_freq = 100000;   /* kHz */
   d->max_engine_clock = 800000;   /* kHz */
   d->max_memory_clock = 2750000;  /* kHz, guess */

   d->vram_type = AMDGPU_VRAM_TYPE_GDDR5;
   d->vram_bit_width = 256;
   d->virtual_address_offset = va_start;
   d->virtual_address_max = va_end;
   d->virtual_address_alignment = page_size;
   d->gart_page_size = page_size;
   d->pte_fragment_size = 2 * 1024 * 1024;

   d->wave_front_size = 64;
   d->num_shader_visible_vgprs = 256;
   d->num_hw_gfx_contexts = 8;
   d->gc_double_offchip_lds_buf = 1;

   /* Guesses, from Bonaire. */
   d->ce_ram_size = 32768;
   d->gs_vgt_table_depth = 32;
   d->gs_prim_buffer_depth = 1792;
   d->max_gs_waves_per_vgt = 16;
}

static void
describe_tiling(struct amdgpu_gpu_info *t)
{
   /* The memory row size here must match the tile tables. NUM_SHADER_ENGINES says one engine while the device has two:
    * tiling works that way. */
   t->gb_addr_cfg = 3u << 0 |  /* NUM_PIPES: 8 */
                    0u << 4 |  /* PIPE_INTERLEAVE_SIZE: 256 bytes */
                    0u << 8 |  /* BANK_INTERLEAVE_SIZE: 1 */
                    0u << 12 | /* NUM_SHADER_ENGINES: 1 */
                    2u << 16 | /* SHADER_ENGINE_TILE_SIZE */
                    1u << 28;  /* ROW_SIZE: 2 KiB */
   t->mc_arb_ramcfg = 2u;      /* NOOFBANK: 16 banks */

   STATIC_ASSERT(sizeof(t->gb_tile_mode) == sizeof(orbis_gb_tile_mode_2kb));
   STATIC_ASSERT(sizeof(t->gb_macro_tile_mode) == sizeof(orbis_gb_macro_tile_mode_2kb));
   memcpy(t->gb_tile_mode, orbis_gb_tile_mode_2kb, sizeof(t->gb_tile_mode));
   memcpy(t->gb_macro_tile_mode, orbis_gb_macro_tile_mode_2kb, sizeof(t->gb_macro_tile_mode));
}

void
radv_console_describe_orbis(uint64_t va_start, uint64_t va_end, struct radv_console_gpu *gpu)
{
   memset(gpu, 0, sizeof(*gpu));

   gpu->name = "PlayStation 4 Liverpool (RADV ORBIS)";
   describe_device(va_start, va_end, &gpu->device);
   describe_tiling(&gpu->tiling);

   /* One pool, reported for every heap. */
   gpu->memory.vram.total_heap_size = va_end - va_start;
   gpu->memory.cpu_accessible_vram.total_heap_size = va_end - va_start;
   gpu->memory.gtt.total_heap_size = va_end - va_start;

   gpu->gfx.hw_ip_version_major = 7;
   gpu->gfx.hw_ip_version_minor = 2;
   gpu->gfx.available_rings = 0x1;
   gpu->gfx.ib_start_alignment = 32;
   gpu->gfx.ib_size_alignment = 32;
}
