/*
 * Copyright 2026 Mikołaj Mikołajczyk
 * SPDX-License-Identifier: MIT
 *
 * Tests command streams, submission and semaphores against a GPU that finishes work only when it is told to.
 */

#include "radv_console_winsys.h"

#include "util/os_time.h"
#include "util/u_atomic.h"
#include "util/u_thread.h"

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct radv_console_ring ring;
static struct radv_console_memory memory;
static struct radv_console_winsys ws;
static unsigned failures;

/* What the fake GPU was given. */
static uint32_t *last;
static unsigned last_count, submissions, pauses, idles;
static bool refuse;
/* The fence value to write after this many pauses, to finish work while somebody waits. */
static unsigned finish_after;
static uint32_t finish_value;

#define CHECK(x)                                                                                                       \
   do {                                                                                                                \
      if (!(x)) {                                                                                                      \
         printf("FAILED line %d: %s\n", __LINE__, #x);                                                                 \
         failures++;                                                                                                   \
      }                                                                                                                \
   } while (0)

struct radv_console_memory *
radv_console_get_memory(void)
{
   return &memory;
}

struct radv_console_ring *
radv_console_get_ring(void)
{
   return &ring;
}

bool
radv_console_submit(uint32_t *dwords, unsigned count, volatile uint32_t *fence, uint32_t value)
{
   if (refuse)
      return false;

   /* The fence, then padding. GFX7 has two events, the second with the number. GFX10 has one. */
   const bool gfx10 = ring.gfx_level >= GFX10;
   const uint32_t header = gfx10 ? PKT3(PKT3_RELEASE_MEM, 6, 0) : PKT3(PKT3_EVENT_WRITE_EOP, 4, 0);
   const unsigned size = gfx10 ? 8 : 12, event = gfx10 ? 8 : 6, address = gfx10 ? 5 : 4, data = gfx10 ? 3 : 2;
   unsigned end = count;
   CHECK(count % 8 == 0 && fence == ring.fence);
   while (end >= size && !(dwords[end - event] == header && dwords[end - data] == value &&
                           dwords[end - address] == (uint32_t)(uintptr_t)fence))
      end--;
   CHECK(end >= size && dwords[end - size] == header && count - end < 8);

   last = dwords;
   last_count = end - size;
   submissions++;
   return true;
}

void
radv_console_pause(void)
{
   pauses++;
   if (finish_after && !--finish_after)
      *ring.fence = finish_value;
}

void
radv_console_idle(void)
{
   CHECK(*ring.fence == (uint32_t)ring.submitted);
   idles++;
}

bool radv_console_grant(uint64_t va, uint64_t size) { return true; }
void radv_console_revoke(uint64_t va, uint64_t size) {}
bool radv_console_use_uncached(uint64_t va, uint64_t size, uint64_t *phys) { return false; }
void radv_console_put_back(uint64_t va, uint64_t size, uint64_t phys) {}

static bool
is_idle(void *data, bool wait)
{
   return true;
}

/* A stream that counts up from first. */
static struct ac_cmdbuf *
stream(uint32_t first, unsigned count, unsigned step)
{
   struct ac_cmdbuf *cs = ws.base.cs_create(&ws.base, AMD_IP_GFX, false);

   for (unsigned i = 0; i < count; i++) {
      if (i % step == 0 && cs->cdw + step > cs->max_dw)
         ws.base.cs_grow(cs, step);
      cs->buf[cs->cdw++] = first + i;
      cs->reserved_dw = cs->cdw;
   }
   CHECK(ws.base.cs_finalize(cs) == VK_SUCCESS);
   return cs;
}

static bool
counts_up(const uint32_t *dwords, uint32_t first, unsigned count)
{
   for (unsigned i = 0; i < count; i++) {
      if (dwords[i] != first + i)
         return false;
   }
   return true;
}

static VkResult
submit_all(struct radeon_winsys_ctx *ctx, struct ac_cmdbuf **cs, unsigned count, struct ac_cmdbuf **initial,
           struct ac_cmdbuf **next, struct ac_cmdbuf **post, uint32_t wait_count, const struct vk_sync_wait *waits,
           uint32_t signal_count, const struct vk_sync_signal *signals)
{
   const struct radv_winsys_submit_info info = {
      .ip_type = AMD_IP_GFX,
      .cs_array = cs,
      .cs_count = count,
      .initial_preamble_cs = initial,
      .initial_preamble_count = initial != NULL,
      .continue_preamble_cs = next,
      .continue_preamble_count = next != NULL,
      .postamble_cs = post,
      .postamble_count = post != NULL,
   };
   return ws.base.cs_submit(ctx, &info, wait_count, waits, signal_count, signals);
}

static void
test_streams(struct radeon_winsys_ctx *ctx)
{
   /* Growth keeps the order, and a block never moves. */
   struct ac_cmdbuf *a = stream(1000, 50000, 7);
   CHECK(submit_all(ctx, &a, 1, NULL, NULL, NULL, 0, NULL, 0, NULL) == VK_SUCCESS);
   CHECK(last_count == 50000 && counts_up(last, 1000, 50000));

   /* A secondary buffer is copied, more than once if needed, and stays usable. */
   struct ac_cmdbuf *parent = ws.base.cs_create(&ws.base, AMD_IP_GFX, false);
   ws.base.cs_execute_secondary(parent, a, true);
   ws.base.cs_execute_secondary(parent, a, false);
   CHECK(ws.base.cs_finalize(parent) == VK_SUCCESS);
   CHECK(submit_all(ctx, &parent, 1, NULL, NULL, NULL, 0, NULL, 0, NULL) == VK_SUCCESS);
   CHECK(last_count == 100000 && counts_up(last, 1000, 50000) && counts_up(last + 50000, 1000, 50000));

   /* A reset stream starts again, also twice in a row and before it was finalized. */
   ws.base.cs_reset(parent);
   ws.base.cs_reset(parent);
   parent->buf[parent->cdw++] = 7;
   parent->reserved_dw = 1;
   CHECK(ws.base.cs_finalize(parent) == VK_SUCCESS);
   CHECK(submit_all(ctx, &parent, 1, NULL, NULL, NULL, 0, NULL, 0, NULL) == VK_SUCCESS);
   CHECK(last_count == 1 && last[0] == 7);

   /* Every length pads to whole packets. */
   for (unsigned used = 0; used < 17; used++) {
      ws.base.cs_reset(parent);
      parent->cdw = used;
      ws.base.cs_pad(parent, 0);
      CHECK(parent->cdw % 8 == 0 && parent->cdw >= used && parent->cdw > 0);
      if (parent->cdw == used + 1)
         CHECK(parent->buf[used] == PKT2_NOP_PAD);
      else if (parent->cdw > used)
         CHECK(used + 2 + PKT_COUNT_G(parent->buf[used]) == parent->cdw);
   }
   ws.base.cs_destroy(parent);
   ws.base.cs_destroy(a);
}

static void
test_split(struct radeon_winsys_ctx *ctx)
{
   /* Three streams of which two fit: two submissions, the second with the other preamble. */
   struct ac_cmdbuf *big[3], *initial = stream(1, 3, 1), *next = stream(11, 4, 1), *post = stream(21, 5, 1);
   for (unsigned i = 0; i < 3; i++)
      big[i] = stream(i << 24, 200000, 1);

   const unsigned before = submissions;
   CHECK(submit_all(ctx, big, 3, &initial, &next, &post, 0, NULL, 0, NULL) == VK_SUCCESS);
   CHECK(submissions == before + 2);
   CHECK(last_count == 4 + 200000 + 5 && counts_up(last, 11, 4) && counts_up(last + 4, 2 << 24, 200000) &&
         counts_up(last + 200004, 21, 5));
   const uint32_t *first = ring.staging + (ring.submitted - 1) % RADV_CONSOLE_RING_SLOTS * RADV_CONSOLE_SLOT_DWORDS;
   CHECK(counts_up(first, 1, 3) && counts_up(first + 3, 0, 200000) && counts_up(first + 200003, 1 << 24, 200000) &&
         counts_up(first + 400003, 21, 5));

   /* One that can never fit fails, and the ring still works. */
   struct ac_cmdbuf *huge = stream(0, RADV_CONSOLE_SLOT_DWORDS, 1);
   const uint64_t submitted = ring.submitted;
   CHECK(submit_all(ctx, &huge, 1, NULL, NULL, NULL, 0, NULL, 0, NULL) == VK_ERROR_OUT_OF_HOST_MEMORY);
   CHECK(ring.submitted == submitted);

   /* A refused submission does not count. */
   refuse = true;
   CHECK(submit_all(ctx, &post, 1, NULL, NULL, NULL, 0, NULL, 0, NULL) == VK_ERROR_DEVICE_LOST);
   refuse = false;
   CHECK(ring.submitted == submitted);
   CHECK(submit_all(ctx, &post, 1, NULL, NULL, NULL, 0, NULL, 0, NULL) == VK_SUCCESS);
   CHECK(ring.submitted == submitted + 1);

   for (unsigned i = 0; i < 3; i++)
      ws.base.cs_destroy(big[i]);
   ws.base.cs_destroy(huge);
   ws.base.cs_destroy(initial);
   ws.base.cs_destroy(next);
   ws.base.cs_destroy(post);
}

static void
test_slots(struct radeon_winsys_ctx *ctx)
{
   struct ac_cmdbuf *cs = stream(5, 5, 1);

   *ring.fence = ring.submitted;
   pauses = 0;
   for (unsigned i = 0; i < RADV_CONSOLE_RING_SLOTS; i++)
      CHECK(submit_all(ctx, &cs, 1, NULL, NULL, NULL, 0, NULL, 0, NULL) == VK_SUCCESS);
   CHECK(!pauses);

   /* The next one waits until the GPU has finished with the oldest slot, and no longer. */
   finish_value = ring.submitted - RADV_CONSOLE_RING_SLOTS + 1;
   finish_after = 3;
   CHECK(submit_all(ctx, &cs, 1, NULL, NULL, NULL, 0, NULL, 0, NULL) == VK_SUCCESS);
   CHECK(pauses == 3 && !finish_after);
   CHECK(radv_console_ring_completed(&ring) == ring.submitted - RADV_CONSOLE_RING_SLOTS);

   /* The fence has 32 bits and the number has 64. */
   *ring.fence = 0xffffffff;
   ring.submitted = 0x1ffffffffull;
   CHECK(radv_console_ring_completed(&ring) == 0x1ffffffffull);
   CHECK(submit_all(ctx, &cs, 1, NULL, NULL, NULL, 0, NULL, 0, NULL) == VK_SUCCESS);
   CHECK(radv_console_ring_completed(&ring) == 0x1ffffffffull);
   *ring.fence = 0;
   CHECK(radv_console_ring_completed(&ring) == 0x200000000ull);

   ws.base.cs_destroy(cs);
}

static struct vk_sync *
new_sync(uint64_t initial)
{
   struct vk_sync *sync = calloc(1, radv_console_sync_type.size);

   sync->type = &radv_console_sync_type;
   CHECK(sync->type->init(NULL, sync, initial) == VK_SUCCESS);
   return sync;
}

static VkResult
wait_for(struct vk_sync *a, struct vk_sync *b, enum vk_sync_wait_flags flags, uint64_t abs_timeout_ns)
{
   const struct vk_sync_wait waits[] = {{.sync = a}, {.sync = b}};
   return radv_console_sync_type.wait_many(NULL, b ? 2 : 1, waits, flags, abs_timeout_ns);
}

static int
signal_later(void *sync)
{
   os_time_sleep(20000);
   radv_console_sync_type.signal(NULL, sync, 0);
   return 0;
}

static void
test_syncs(struct radeon_winsys_ctx *ctx)
{
   const struct vk_sync_type *type = &radv_console_sync_type;
   struct ac_cmdbuf *cs = stream(5, 5, 1);
   struct vk_sync *a = new_sync(0), *b = new_sync(1), *c = new_sync(0);

   *ring.fence = ring.submitted;
   CHECK(wait_for(a, NULL, 0, 0) == VK_TIMEOUT && wait_for(b, NULL, 0, 0) == VK_SUCCESS);
   CHECK(wait_for(a, b, 0, 0) == VK_TIMEOUT && wait_for(a, b, VK_SYNC_WAIT_ANY, 0) == VK_SUCCESS);
   CHECK(wait_for(a, NULL, VK_SYNC_WAIT_PENDING, 0) == VK_TIMEOUT);

   /* Submitted is not finished. */
   const struct vk_sync_signal signal_a = {.sync = a}, signal_c = {.sync = c};
   const struct vk_sync_wait wait_a = {.sync = a}, wait_c = {.sync = c};
   CHECK(submit_all(ctx, &cs, 1, NULL, NULL, NULL, 0, NULL, 1, &signal_a) == VK_SUCCESS);
   CHECK(wait_for(a, NULL, 0, 0) == VK_TIMEOUT && wait_for(a, NULL, VK_SYNC_WAIT_PENDING, 0) == VK_SUCCESS);

   /* A submission may wait for one that the GPU has not finished, without stopping the CPU. */
   pauses = 0;
   CHECK(submit_all(ctx, &cs, 1, NULL, NULL, NULL, 1, &wait_a, 1, &signal_c) == VK_SUCCESS);
   CHECK(!pauses);
   *ring.fence = ring.submitted - 1;
   idles = 0;
   CHECK(wait_for(a, NULL, 0, 0) == VK_SUCCESS && wait_for(c, NULL, 0, 0) == VK_TIMEOUT);

   /* A wait with a timeout ends, and one without ends when the GPU finishes. */
   const uint64_t start = os_time_get_nano();
   CHECK(wait_for(c, NULL, 0, start + 5000000) == VK_TIMEOUT && os_time_get_nano() >= start + 5000000);
   finish_value = ring.submitted;
   finish_after = 5;
   CHECK(wait_for(c, NULL, VK_SYNC_WAIT_PENDING, 0) == VK_SUCCESS && !idles);
   /* The system hears that the GPU is idle from the wait for the last submission, and not before. */
   CHECK(wait_for(c, NULL, 0, UINT64_MAX) == VK_SUCCESS && !finish_after && idles == 1);

   /* An empty submission signals after what was submitted before it. */
   CHECK(type->reset(NULL, a) == VK_SUCCESS && wait_for(a, NULL, 0, 0) == VK_TIMEOUT);
   CHECK(submit_all(ctx, &cs, 1, NULL, NULL, NULL, 0, NULL, 0, NULL) == VK_SUCCESS);
   CHECK(submit_all(ctx, NULL, 0, NULL, NULL, NULL, 0, NULL, 1, &signal_a) == VK_SUCCESS);
   CHECK(wait_for(a, NULL, 0, 0) == VK_TIMEOUT);

   /* Copies and moves take the state along. */
   CHECK(type->reset(NULL, c) == VK_SUCCESS);
   CHECK(radv_console_copy_sync_payloads(NULL, 1, &wait_a, 1, &signal_c) == VK_SUCCESS);
   CHECK(wait_for(c, NULL, 0, 0) == VK_TIMEOUT && wait_for(c, NULL, VK_SYNC_WAIT_PENDING, 0) == VK_SUCCESS);
   CHECK(type->move(NULL, b, a) == VK_SUCCESS);
   CHECK(wait_for(a, NULL, VK_SYNC_WAIT_PENDING, 0) == VK_TIMEOUT && wait_for(b, NULL, 0, 0) == VK_TIMEOUT);
   *ring.fence = ring.submitted;
   CHECK(wait_for(b, c, 0, 0) == VK_SUCCESS);

   /* A submission that waits for a signal from the CPU does not hold the ring: another one passes it. */
   thrd_t thread;
   CHECK(type->reset(NULL, c) == VK_SUCCESS);
   CHECK(thrd_create(&thread, signal_later, c) == thrd_success);
   CHECK(submit_all(ctx, &cs, 1, NULL, NULL, NULL, 1, &wait_c, 0, NULL) == VK_SUCCESS);
   CHECK(wait_for(c, NULL, 0, 0) == VK_SUCCESS);
   thrd_join(thread, NULL);

   free(a);
   free(b);
   free(c);
   ws.base.cs_destroy(cs);
}

static int
submit_many(void *data)
{
   struct radeon_winsys_ctx *ctx;
   struct ac_cmdbuf *cs = stream((uintptr_t)data, 3000, 5);

   CHECK(ws.base.ctx_create(&ws.base, RADEON_CTX_PRIORITY_MEDIUM, &ctx) == VK_SUCCESS);
   for (unsigned i = 0; i < 3000; i++)
      CHECK(submit_all(ctx, &cs, 1, NULL, NULL, NULL, 0, NULL, 0, NULL) == VK_SUCCESS);
   ws.base.ctx_destroy(ctx);
   ws.base.cs_destroy(cs);
   return 0;
}

static int
fake_gpu(void *stop)
{
   while (!p_atomic_read((bool *)stop)) {
      p_atomic_set(ring.fence, (uint32_t)p_atomic_read(&ring.submitted));
      sched_yield();
   }
   return 0;
}

static void
test_threads(void)
{
   thrd_t gpu, threads[4];
   bool stop = false;
   const uint64_t before = ring.submitted;

   CHECK(thrd_create(&gpu, fake_gpu, &stop) == thrd_success);
   for (uintptr_t i = 0; i < 4; i++)
      CHECK(thrd_create(&threads[i], submit_many, (void *)(i << 20)) == thrd_success);
   for (unsigned i = 0; i < 4; i++)
      thrd_join(threads[i], NULL);
   p_atomic_set(&stop, true);
   thrd_join(gpu, NULL);
   CHECK(ring.submitted == before + 4 * 3000);
}

int
main(void)
{
   const struct radv_console_arena arena = {.va_start = 0x200000, .va_end = 0x400000, .page_size = 0x4000};
   struct radeon_winsys_ctx *ctx;

   radv_console_ring_init(&ring, aligned_alloc(4096, RADV_CONSOLE_RING_BYTES));
   ring.gfx_level = GFX7;
   radv_console_memory_init(&memory, &arena, is_idle, NULL);
   ws.ring = &ring;
   ws.memory = &memory;
   ws.info.gfx_level = GFX7;
   ws.info.ip[AMD_IP_GFX].ib_pad_dw_mask = 7;
   ws.info.ip[AMD_IP_GFX].ib_alignment = 256;
   radv_console_cs_init_functions(&ws);

   CHECK(ws.base.ctx_create(&ws.base, RADEON_CTX_PRIORITY_HIGH, &ctx) == VK_ERROR_NOT_PERMITTED);
   CHECK(ws.base.ctx_create(&ws.base, RADEON_CTX_PRIORITY_MEDIUM, &ctx) == VK_SUCCESS);
   test_streams(ctx);
   test_split(ctx);
   test_slots(ctx);
   test_syncs(ctx);
   test_threads();
   ring.gfx_level = ws.info.gfx_level = GFX10;
   test_threads();
   ws.base.ctx_destroy(ctx);

   printf("console submission: %s\n", failures ? "FAILED" : "every check passed");
   return failures != 0;
}
