/*
 * Copyright 2026 Mikołaj Mikołajczyk
 * SPDX-License-Identifier: MIT
 *
 * Command streams. A submission is copied into staging memory anyway, so a stream is a list of blocks in ordinary memory.
 * Nothing chains: a chain does not return, and a fence behind it is never reached.
 */

#include "radv_console_winsys.h"

#include "ac_cmdbuf_cp.h"
#include "ac_debug.h"

#include "util/hash_table.h"
#include "util/log.h"
#include "util/os_time.h"
#include "util/u_dynarray.h"
#include "util/u_math.h"
#include "util/u_memory.h"

#include <string.h>

#define FIRST_BLOCK_DWORDS 4096

struct radv_console_cs_block {
   uint32_t *buf;
   unsigned cdw;
   unsigned max_dw;
};

struct radv_console_cs {
   struct ac_cmdbuf base; /* describes the block that is being written */
   struct radv_console_winsys *ws;
   enum amd_ip_type ip_type;
   VkResult status;
   bool finalized;
   struct util_dynarray blocks; /* the finished ones, in order */
   struct hash_table *annotations;
   uint32_t *last_cp_dma_header; /* in the current block, or NULL */
};

struct radv_console_ctx {
   struct radv_console_winsys *ws;
   uint64_t last_submission;
};

static struct radv_console_cs *
radv_console_cs(struct ac_cmdbuf *cs)
{
   return (struct radv_console_cs *)cs;
}

static bool
start_block(struct radv_console_cs *cs, unsigned max_dw)
{
   uint32_t *buf = malloc(max_dw * 4ull);
   if (!buf)
      return false;

   cs->base.buf = buf;
   cs->base.cdw = 0;
   cs->base.max_dw = max_dw;
   cs->base.reserved_dw = 0;
   cs->last_cp_dma_header = NULL;
   return true;
}

static void
finish_block(struct radv_console_cs *cs)
{
   const struct radv_console_cs_block block = {
      .buf = cs->base.buf,
      .cdw = cs->base.cdw,
      .max_dw = cs->base.max_dw,
   };
   util_dynarray_append(&cs->blocks, block);
}

static void
free_annotation(struct hash_entry *entry)
{
   free(entry->data);
}

static struct ac_cmdbuf *
cs_create(struct radeon_winsys *rws, enum amd_ip_type ip_type, bool is_secondary)
{
   struct radv_console_cs *cs = CALLOC_STRUCT(radv_console_cs);
   if (!cs)
      return NULL;

   cs->ws = radv_console_winsys(rws);
   cs->ip_type = ip_type;
   cs->blocks = UTIL_DYNARRAY_INIT;
   if (!start_block(cs, FIRST_BLOCK_DWORDS)) {
      FREE(cs);
      return NULL;
   }
   return &cs->base;
}

static void
cs_destroy(struct ac_cmdbuf *rcs)
{
   struct radv_console_cs *cs = radv_console_cs(rcs);

   util_dynarray_foreach (&cs->blocks, struct radv_console_cs_block, block)
      free(block->buf);
   if (!cs->finalized)
      free(cs->base.buf);
   util_dynarray_fini(&cs->blocks);
   _mesa_hash_table_destroy(cs->annotations, free_annotation);
   FREE(cs);
}

static void
cs_reset(struct ac_cmdbuf *rcs)
{
   struct radv_console_cs *cs = radv_console_cs(rcs);

   /* The current block is the largest one, so keep it. */
   if (cs->finalized)
      (void)util_dynarray_pop(&cs->blocks, struct radv_console_cs_block);
   util_dynarray_foreach (&cs->blocks, struct radv_console_cs_block, block)
      free(block->buf);
   util_dynarray_clear(&cs->blocks);

   cs->base.cdw = 0;
   cs->base.reserved_dw = 0;
   cs->last_cp_dma_header = NULL;
   cs->status = VK_SUCCESS;
   cs->finalized = false;
   _mesa_hash_table_destroy(cs->annotations, free_annotation);
   cs->annotations = NULL;
}

static void
cs_grow(struct ac_cmdbuf *rcs, size_t min_size)
{
   struct radv_console_cs *cs = radv_console_cs(rcs);

   /* RADV keeps pointers into the stream, so a block never moves. */
   if (cs->status == VK_SUCCESS) {
      const struct radv_console_cs_block full = {
         .buf = cs->base.buf,
         .cdw = cs->base.cdw,
         .max_dw = cs->base.max_dw,
      };
      if (start_block(cs, MAX2(min_size, full.max_dw * 2ull))) {
         util_dynarray_append(&cs->blocks, full);
         return;
      }
      cs->status = VK_ERROR_OUT_OF_HOST_MEMORY;
   }

   /* The commands that follow are lost. RADV reports the status when recording ends. */
   cs->base.cdw = 0;
   cs->last_cp_dma_header = NULL;
}

static void
cs_set_last_cp_dma_header(struct ac_cmdbuf *cs, uint32_t *header)
{
   radv_console_cs(cs)->last_cp_dma_header = header;
}

static uint32_t *
cs_get_last_cp_dma_header(struct ac_cmdbuf *cs)
{
   return radv_console_cs(cs)->last_cp_dma_header;
}

static VkResult
cs_finalize(struct ac_cmdbuf *rcs)
{
   struct radv_console_cs *cs = radv_console_cs(rcs);

   assert(!cs->finalized);
   assert(cs->base.cdw <= cs->base.max_dw);
   finish_block(cs);
   cs->finalized = true;
   return cs->status;
}

static void
cs_pad(struct ac_cmdbuf *cs, unsigned leave_dw_space)
{
   const struct radv_console_cs *ccs = radv_console_cs(cs);
   const unsigned mask = ccs->ws->info.ip[ccs->ip_type].ib_pad_dw_mask;
   const unsigned used = cs->cdw + leave_dw_space;
   const unsigned pad = used ? align(used, mask + 1) - used : mask + 1;

   if (!pad)
      return;

   assert(cs->cdw + pad <= cs->max_dw);
   memset(cs->buf + cs->cdw, 0, pad * 4);
   /* A type-3 NOP cannot have one dword on GFX7. */
   cs->buf[cs->cdw] = pad == 1 ? PKT2_NOP_PAD : PKT3(PKT3_NOP, pad - 2, 0);
   cs->cdw += pad;
}

static bool
cs_chain(struct ac_cmdbuf *cs, struct ac_cmdbuf *next_cs, bool pre_ena)
{
   return false;
}

static void
cs_unchain(struct ac_cmdbuf *cs)
{
}

static void
cs_add_buffer(struct ac_cmdbuf *cs, struct radeon_winsys_bo *bo)
{
   /* Everything stays resident. */
}

static void
cs_execute_secondary(struct ac_cmdbuf *rparent, struct ac_cmdbuf *rchild, bool allow_ib2)
{
   struct radv_console_cs *parent = radv_console_cs(rparent);
   struct radv_console_cs *child = radv_console_cs(rchild);

   if (parent->status != VK_SUCCESS || child->status != VK_SUCCESS)
      return;

   assert(child->finalized);
   util_dynarray_foreach (&child->blocks, struct radv_console_cs_block, block) {
      if (parent->base.cdw + block->cdw > parent->base.max_dw) {
         cs_grow(&parent->base, block->cdw);
         if (parent->status != VK_SUCCESS)
            return;
      }

      memcpy(parent->base.buf + parent->base.cdw, block->buf, block->cdw * 4ull);
      parent->base.cdw += block->cdw;
      parent->base.reserved_dw = MAX2(parent->base.reserved_dw, parent->base.cdw);
   }
}

static void
cs_execute_ib(struct ac_cmdbuf *cs, struct radeon_winsys_bo *bo, const uint64_t va, const uint32_t cdw,
              const bool predicate)
{
   const struct radv_console_cs *ccs = radv_console_cs(cs);
   const uint64_t ib_va = bo ? bo->va : va;

   if (ccs->status != VK_SUCCESS)
      return;

   assert(ib_va && ib_va % ccs->ws->info.ip[ccs->ip_type].ib_alignment == 0);
   ac_emit_cp_indirect_buffer(cs, ib_va, cdw, 0, predicate);
}

static void
cs_chain_dgc_ib(struct ac_cmdbuf *cs, uint64_t va, uint32_t cdw, uint64_t trailer_va, const bool predicate)
{
   assert(radv_console_cs(cs)->ip_type == AMD_IP_GFX);
   cs_execute_ib(cs, NULL, va, cdw, predicate);
}

static enum radeon_bo_domain
cs_domain(const struct radeon_winsys *ws)
{
   /* The CPU writes these buffers, so they stay in memory that it caches. */
   return RADEON_DOMAIN_GTT;
}

static void
cs_annotate(struct ac_cmdbuf *rcs, const char *annotation)
{
   struct radv_console_cs *cs = radv_console_cs(rcs);
   const uint32_t *at = rcs->buf + rcs->cdw;
   char *text;

   if (!cs->annotations)
      cs->annotations = _mesa_pointer_hash_table_create(NULL);
   if (!cs->annotations)
      return;

   struct hash_entry *entry = _mesa_hash_table_search(cs->annotations, at);
   if (entry) {
      if (asprintf(&text, "%s -> %s", (const char *)entry->data, annotation) < 0)
         return;
      free(entry->data);
      entry->data = text;
   } else if ((text = strdup(annotation))) {
      _mesa_hash_table_insert(cs->annotations, at, text);
   }
}

static void
get_cpu_addr(void *data, uint64_t addr, struct ac_addr_info *info)
{
   const struct radv_console_cs *cs = data;

   memset(info, 0, sizeof(*info));
   info->valid = radv_console_memory_find(cs->ws->memory, addr, &info->use_after_free);
   if (info->valid)
      info->cpu_addr = (void *)(uintptr_t)addr;
}

static void
cs_dump(struct ac_cmdbuf *rcs, FILE *file, const int *trace_ids, int trace_id_count, enum radv_cs_dump_type type)
{
   struct radv_console_cs *cs = radv_console_cs(rcs);
   static const char *const names[] = {
      [RADV_CS_DUMP_TYPE_PREAMBLE_IBS] = "Preamble",
      [RADV_CS_DUMP_TYPE_MAIN_IBS] = "Main",
      [RADV_CS_DUMP_TYPE_POSTAMBLE_IBS] = "Postamble",
   };
   unsigned index = 0;

   util_dynarray_foreach (&cs->blocks, struct radv_console_cs_block, block) {
      if (type == RADV_CS_DUMP_TYPE_CTX_ROLLS) {
         ac_gather_context_rolls(file, &block->buf, &block->cdw, 1, cs->annotations, &cs->ws->info);
         continue;
      }

      struct ac_ib_parser parser = {
         .f = file,
         .ib = block->buf,
         .num_dw = block->cdw,
         .trace_ids = trace_ids,
         .trace_id_count = trace_id_count,
         .gfx_level = cs->ws->info.gfx_level,
         .vcn_version = cs->ws->info.vcn_ip_version,
         .sdma_version = cs->ws->info.sdma_ip_version,
         .family = cs->ws->info.family,
         .ip_type = cs->ip_type,
         .addr_callback = get_cpu_addr,
         .addr_callback_data = cs,
         .annotations = cs->annotations,
      };
      char name[64];
      snprintf(name, sizeof(name), "%s IB (block %u)", names[type], index++);
      ac_parse_ib(&parser, name);
   }
}

static unsigned
count_dwords(struct ac_cmdbuf **array, unsigned count)
{
   unsigned dwords = 0;

   for (unsigned i = 0; i < count; i++) {
      util_dynarray_foreach (&radv_console_cs(array[i])->blocks, struct radv_console_cs_block, block)
         dwords += block->cdw;
   }
   return dwords;
}

static void
emit_streams(struct radv_console_ring *ring, struct ac_cmdbuf **array, unsigned count)
{
   for (unsigned i = 0; i < count; i++) {
      assert(radv_console_cs(array[i])->finalized);
      util_dynarray_foreach (&radv_console_cs(array[i])->blocks, struct radv_console_cs_block, block)
         radv_console_ring_emit(ring, block->buf, block->cdw);
   }
}

/* Makes one submission of as many streams as fit, from the first one on. Returns how many, or 0 on failure. */
static unsigned
submit_streams(struct radv_console_ctx *ctx, const struct radv_winsys_submit_info *submit, unsigned first,
               VkResult *result)
{
   struct radv_console_ring *ring = ctx->ws->ring;
   struct ac_cmdbuf **preambles = first ? submit->continue_preamble_cs : submit->initial_preamble_cs;
   const unsigned preamble_count = first ? submit->continue_preamble_count : submit->initial_preamble_count;
   const unsigned postamble_dw = count_dwords(submit->postamble_cs, submit->postamble_count);
   unsigned count = 0;

   if (!radv_console_ring_begin(ring)) {
      *result = VK_ERROR_DEVICE_LOST;
      return 0;
   }

   if (count_dwords(preambles, preamble_count) + postamble_dw <= radv_console_ring_space(ring)) {
      emit_streams(ring, preambles, preamble_count);

      for (; first + count < submit->cs_count; count++) {
         struct ac_cmdbuf **cs = &submit->cs_array[first + count];
         if (count_dwords(cs, 1) + postamble_dw > radv_console_ring_space(ring))
            break;
         emit_streams(ring, cs, 1);
      }
   }

   if (!count) {
      radv_console_ring_cancel(ring);
      mesa_loge("radv/console: a command buffer of %u dwords is larger than a submission can be",
                count_dwords(&submit->cs_array[first], 1));
      *result = VK_ERROR_OUT_OF_HOST_MEMORY;
      return 0;
   }

   emit_streams(ring, submit->postamble_cs, submit->postamble_count);

   const uint64_t number = radv_console_ring_end(ring);
   if (!number) {
      *result = VK_ERROR_DEVICE_LOST;
      return 0;
   }

   ctx->last_submission = number;
   return count;
}

static VkResult
cs_submit(struct radeon_winsys_ctx *rctx, const struct radv_winsys_submit_info *submit, uint32_t wait_count,
          const struct vk_sync_wait *waits, uint32_t signal_count, const struct vk_sync_signal *signals)
{
   struct radv_console_ctx *ctx = (struct radv_console_ctx *)rctx;
   VkResult result = VK_SUCCESS;

   assert(submit->ip_type == AMD_IP_GFX);

   for (unsigned i = 0; i < submit->cs_count; i++) {
      if (radv_console_cs(submit->cs_array[i])->status != VK_SUCCESS)
         return radv_console_cs(submit->cs_array[i])->status;
   }

   radv_console_memory_drain(ctx->ws->memory);

   /* Once the work behind a semaphore is submitted, the order of the ring is enough. */
   uint64_t number = radv_console_sync_wait_submitted(wait_count, waits);

   for (unsigned done = 0; done < submit->cs_count;) {
      const unsigned count = submit_streams(ctx, submit, done, &result);
      if (!count)
         return result;
      done += count;
   }

   /* Without commands, the signals still come after the waits and after everything this queue was given before. */
   number = MAX2(number, ctx->last_submission);
   radv_console_sync_signal_at(signal_count, signals, number);
   return VK_SUCCESS;
}

static VkResult
ctx_create(struct radeon_winsys *rws, enum radeon_ctx_priority priority, struct radeon_winsys_ctx **out_ctx)
{
   /* There is one ring. Accepting a priority would promise what it cannot do. */
   if (priority != RADEON_CTX_PRIORITY_MEDIUM)
      return VK_ERROR_NOT_PERMITTED;

   struct radv_console_ctx *ctx = CALLOC_STRUCT(radv_console_ctx);
   if (!ctx)
      return VK_ERROR_OUT_OF_HOST_MEMORY;

   ctx->ws = radv_console_winsys(rws);
   *out_ctx = (struct radeon_winsys_ctx *)ctx;
   return VK_SUCCESS;
}

static void
ctx_destroy(struct radeon_winsys_ctx *ctx)
{
   FREE(ctx);
}

static bool
ctx_wait_idle(struct radeon_winsys_ctx *rctx, enum amd_ip_type ip_type, int ring_index)
{
   const struct radv_console_ctx *ctx = (const struct radv_console_ctx *)rctx;

   return radv_console_ring_wait(ctx->ws->ring, ctx->last_submission, os_time_get_absolute_timeout(1000000000ull));
}

static int
ctx_set_pstate(struct radeon_winsys_ctx *ctx, uint32_t pstate, uint64_t timeout)
{
   /* No interface for the clocks is known. */
   return -1;
}

void
radv_console_cs_init_functions(struct radv_console_winsys *ws)
{
   ws->base.ctx_create = ctx_create;
   ws->base.ctx_destroy = ctx_destroy;
   ws->base.ctx_wait_idle = ctx_wait_idle;
   ws->base.ctx_set_pstate = ctx_set_pstate;
   ws->base.cs_domain = cs_domain;
   ws->base.cs_create = cs_create;
   ws->base.cs_destroy = cs_destroy;
   ws->base.cs_reset = cs_reset;
   ws->base.cs_chain = cs_chain;
   ws->base.cs_unchain = cs_unchain;
   ws->base.cs_finalize = cs_finalize;
   ws->base.cs_grow = cs_grow;
   ws->base.cs_set_last_cp_dma_header = cs_set_last_cp_dma_header;
   ws->base.cs_get_last_cp_dma_header = cs_get_last_cp_dma_header;
   ws->base.cs_submit = cs_submit;
   ws->base.cs_add_buffer = cs_add_buffer;
   ws->base.cs_execute_secondary = cs_execute_secondary;
   ws->base.cs_execute_ib = cs_execute_ib;
   ws->base.cs_chain_dgc_ib = cs_chain_dgc_ib;
   ws->base.cs_dump = cs_dump;
   ws->base.cs_annotate = cs_annotate;
   ws->base.cs_pad = cs_pad;
}
