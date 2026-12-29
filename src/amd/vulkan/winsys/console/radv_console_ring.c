/*
 * Copyright 2026 Mikołaj Mikołajczyk
 * SPDX-License-Identifier: MIT
 */

#include "radv_console_ring.h"
#include "radv_console_platform.h"

#include "sid.h"

#include "util/log.h"
#include "util/macros.h"
#include "util/os_time.h"
#include "util/u_atomic.h"
#include "util/u_debug.h"
#include "util/u_math.h"

#include <assert.h>
#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#define SECOND_NS 1000000000ull

/* A stream has a multiple of 8 dwords. */
#define PAD_DWORDS   8
#define FENCE_DWORDS (2 * 6 + PAD_DWORDS - 1)

void
radv_console_ring_init(struct radv_console_ring *ring, void *map)
{
   memset(ring, 0, sizeof(*ring));
   simple_mtx_init(&ring->mutex, mtx_plain);
   ring->fence = map;
   ring->drain_fence = ring->fence + 16; /* in a cache line of its own */
   ring->staging = (uint32_t *)((char *)map + RADV_CONSOLE_FENCE_BYTES);
   ring->dump = debug_get_bool_option("RADV_CONSOLE_DUMP_STREAMS", false);
   *ring->fence = 0;
   *ring->drain_fence = 0;
}

void
radv_console_poll_init(struct radv_console_poll *poll, uint64_t abs_timeout_ns)
{
   poll->abs_timeout_ns = abs_timeout_ns;
   poll->next_report_ns = os_time_get_nano() + 5 * SECOND_NS;
   poll->reports = 0;
}

bool
radv_console_poll_again(struct radv_console_poll *poll)
{
   const uint64_t now = os_time_get_nano();

   if (now >= poll->abs_timeout_ns)
      return false;

   if (now >= poll->next_report_ns) {
      poll->reports++;
      poll->next_report_ns = now + 5 * SECOND_NS;
      /* Each line blocks on the console, so there must not be many. */
      if (poll->reports <= 12)
         mesa_logw("radv/console: still waiting for the GPU after %u s", poll->reports * 5);
   }

   radv_console_pause();
   return true;
}

uint64_t
radv_console_ring_submitted(struct radv_console_ring *ring)
{
   return p_atomic_read(&ring->submitted);
}

uint64_t
radv_console_ring_completed(struct radv_console_ring *ring)
{
   /* The fence has 32 bits. Read it first: it can never be ahead of a number that is read later. */
   const uint32_t fence = p_atomic_read(ring->fence);
   const uint64_t submitted = p_atomic_read(&ring->submitted);

   return submitted - (uint32_t)((uint32_t)submitted - fence);
}

bool
radv_console_ring_wait(struct radv_console_ring *ring, uint64_t number, uint64_t abs_timeout_ns)
{
   struct radv_console_poll poll;

   if (radv_console_ring_completed(ring) >= number)
      return true;

   radv_console_poll_init(&poll, abs_timeout_ns);
   while (radv_console_poll_again(&poll)) {
      if (radv_console_ring_completed(ring) >= number)
         return true;
   }
   return false;
}

bool
radv_console_ring_begin(struct radv_console_ring *ring)
{
   simple_mtx_lock(&ring->mutex);

   const uint64_t number = ring->submitted + 1;

   /* The slot still belongs to the submission that used it last. This wait has a limit, because it stops every other
    * thread that submits. */
   if (number > RADV_CONSOLE_RING_SLOTS &&
       !radv_console_ring_wait(ring, number - RADV_CONSOLE_RING_SLOTS, os_time_get_nano() + 5 * SECOND_NS)) {
      mesa_loge("radv/console: the GPU hangs: submission %" PRIu64 " of %" PRIu64 " did not finish",
                radv_console_ring_completed(ring) + 1, ring->submitted);
      simple_mtx_unlock(&ring->mutex);
      return false;
   }

   ring->buf = ring->staging + (number % RADV_CONSOLE_RING_SLOTS) * RADV_CONSOLE_SLOT_DWORDS;
   ring->cdw = 0;
   return true;
}

unsigned
radv_console_ring_space(const struct radv_console_ring *ring)
{
   return RADV_CONSOLE_SLOT_DWORDS - FENCE_DWORDS - ring->cdw;
}

void
radv_console_ring_emit(struct radv_console_ring *ring, const uint32_t *dwords, unsigned count)
{
   assert(count <= radv_console_ring_space(ring));
   memcpy(ring->buf + ring->cdw, dwords, count * 4ull);
   ring->cdw += count;
}

static void
emit_fence(struct radv_console_ring *ring, volatile uint32_t *fence, uint32_t value, unsigned int_sel)
{
   const uint64_t va = (uintptr_t)fence;
   const uint32_t packet[] = {
      PKT3(PKT3_EVENT_WRITE_EOP, 4, 0),
      EVENT_TYPE(V_028A90_CACHE_FLUSH_AND_INV_TS_EVENT) | EVENT_INDEX(5) | EVENT_TCL1_ACTION_ENA | EVENT_TC_ACTION_ENA,
      va,
      ((va >> 32) & 0xffff) | EOP_DST_SEL(EOP_DST_SEL_MEM) | EOP_INT_SEL(int_sel) |
         EOP_DATA_SEL(EOP_DATA_SEL_VALUE_32BIT),
      value,
      0,
   };

   memcpy(ring->buf + ring->cdw, packet, sizeof(packet));
   ring->cdw += ARRAY_SIZE(packet);
}

static void
emit_padding(struct radv_console_ring *ring)
{
   const unsigned pad = align(ring->cdw, PAD_DWORDS) - ring->cdw;

   if (!pad)
      return;

   memset(ring->buf + ring->cdw, 0, pad * 4);
   /* A type-3 NOP cannot have one dword on GFX7. */
   ring->buf[ring->cdw] = pad == 1 ? PKT2_NOP_PAD : PKT3(PKT3_NOP, pad - 2, 0);
   ring->cdw += pad;
}

static void
dump_dwords(const uint32_t *dwords, unsigned count)
{
   for (unsigned i = 0; i < count; i += 8) {
      char line[80] = "";
      for (unsigned j = i; j < MIN2(i + 8, count); j++)
         snprintf(line + (j - i) * 9, 10, "%08x ", dwords[j]);
      mesa_logi("radv/console:   %04x: %s", i * 4, line);
   }
}

/* The stream, then each buffer that it calls, for tools/streamref.py. */
static void
dump_stream(const struct radv_console_ring *ring, uint64_t number)
{
   mesa_logi("radv/console: submission %" PRIu64 ": %u dwords", number, ring->cdw);
   dump_dwords(ring->buf, ring->cdw);

   for (unsigned i = 0; i < ring->cdw;) {
      const uint32_t header = ring->buf[i];

      if (PKT_TYPE_G(header) == 2) {
         i++;
         continue;
      }
      if (PKT_TYPE_G(header) != 3) {
         mesa_loge("radv/console: dword %u (0x%08x) does not start a packet: FAILED", i, header);
         return;
      }
      if (PKT3_IT_OPCODE_G(header) == PKT3_INDIRECT_BUFFER) {
         const uint64_t va = ring->buf[i + 1] | ((uint64_t)(ring->buf[i + 2] & 0xffff) << 32);
         const unsigned count = G_3F3_IB_SIZE(ring->buf[i + 3]);

         mesa_logi("radv/console: submission %" PRIu64 " calls 0x%" PRIx64 ": %u dwords", number, va, count);
         dump_dwords((const uint32_t *)(uintptr_t)va, count);
      }
      i += PKT_COUNT_G(header) + 2;
   }
}

uint64_t
radv_console_ring_end(struct radv_console_ring *ring)
{
   const uint64_t number = ring->submitted + 1;

   if (ring->dump)
      dump_stream(ring, number);

   /* Two events: the first makes all engines go idle, the second writes after that. */
   emit_fence(ring, ring->drain_fence, number - 1, EOP_INT_SEL_NONE);
   emit_fence(ring, ring->fence, number, 2 /* interrupt when the write is confirmed */);
   emit_padding(ring);

   /* Before the GPU can write it to the fence. */
   p_atomic_set(&ring->submitted, number);
   const bool ok = radv_console_submit(ring->buf, ring->cdw, ring->fence, number);
   if (!ok)
      p_atomic_set(&ring->submitted, number - 1);

   simple_mtx_unlock(&ring->mutex);
   return ok ? number : 0;
}

void
radv_console_ring_cancel(struct radv_console_ring *ring)
{
   simple_mtx_unlock(&ring->mutex);
}
