/*
 * Copyright 2026 Mikołaj Mikołajczyk
 * SPDX-License-Identifier: MIT
 *
 * Fences and binary semaphores. One is a number: it is signalled when the GPU has finished the submission with that
 * number. Mesa builds timeline semaphores on top.
 */

#include "radv_console_winsys.h"

#include "util/u_atomic.h"
#include "util/u_math.h"
#include "vk_sync_dummy.h"

/* Two numbers are special. Every submission number is larger than the first and smaller than the second. */
#define SIGNALLED   0
#define UNSIGNALLED UINT64_MAX

struct radv_console_sync {
   struct vk_sync base;
   uint64_t number;
};

static VkResult sync_init(struct vk_device *device, struct vk_sync *sync, uint64_t initial_value);

static struct radv_console_sync *
radv_console_sync(struct vk_sync *sync)
{
   assert(sync->type->init == sync_init);
   return container_of(sync, struct radv_console_sync, base);
}

static uint64_t
get_number(struct vk_sync *sync)
{
   return p_atomic_read(&radv_console_sync(sync)->number);
}

static void
set_number(struct vk_sync *sync, uint64_t number)
{
   p_atomic_set(&radv_console_sync(sync)->number, number);
}

static VkResult
sync_init(struct vk_device *device, struct vk_sync *sync, uint64_t initial_value)
{
   set_number(sync, initial_value ? SIGNALLED : UNSIGNALLED);
   return VK_SUCCESS;
}

static void
sync_finish(struct vk_device *device, struct vk_sync *sync)
{
}

static VkResult
sync_signal(struct vk_device *device, struct vk_sync *sync, uint64_t value)
{
   set_number(sync, SIGNALLED);
   return VK_SUCCESS;
}

static VkResult
sync_reset(struct vk_device *device, struct vk_sync *sync)
{
   set_number(sync, UNSIGNALLED);
   return VK_SUCCESS;
}

static VkResult
sync_move(struct vk_device *device, struct vk_sync *dst, struct vk_sync *src)
{
   set_number(dst, p_atomic_xchg(&radv_console_sync(src)->number, UNSIGNALLED));
   return VK_SUCCESS;
}

static bool
is_done(uint32_t wait_count, const struct vk_sync_wait *waits, enum vk_sync_wait_flags flags)
{
   const uint64_t reached =
      flags & VK_SYNC_WAIT_PENDING ? UNSIGNALLED - 1 : radv_console_ring_completed(radv_console_get_ring());
   uint32_t done = 0;

   for (uint32_t i = 0; i < wait_count; i++)
      done += waits[i].sync->type == &vk_sync_dummy_type || get_number(waits[i].sync) <= reached;

   return flags & VK_SYNC_WAIT_ANY ? done > 0 || !wait_count : done == wait_count;
}

static VkResult
sync_wait_many(struct vk_device *device, uint32_t wait_count, const struct vk_sync_wait *waits,
               enum vk_sync_wait_flags flags, uint64_t abs_timeout_ns)
{
   struct radv_console_ring *ring = radv_console_get_ring();
   struct radv_console_poll poll;

   radv_console_poll_init(&poll, ring, abs_timeout_ns);
   while (!is_done(wait_count, waits, flags)) {
      if (!radv_console_poll_again(&poll))
         return VK_TIMEOUT;
   }

   if (!(flags & VK_SYNC_WAIT_PENDING))
      radv_console_ring_report_idle(ring);
   return VK_SUCCESS;
}

const struct vk_sync_type radv_console_sync_type = {
   .size = sizeof(struct radv_console_sync),
   .features = VK_SYNC_FEATURE_BINARY | VK_SYNC_FEATURE_GPU_WAIT | VK_SYNC_FEATURE_GPU_MULTI_WAIT |
               VK_SYNC_FEATURE_CPU_WAIT | VK_SYNC_FEATURE_CPU_RESET | VK_SYNC_FEATURE_CPU_SIGNAL |
               VK_SYNC_FEATURE_WAIT_ANY | VK_SYNC_FEATURE_WAIT_PENDING,
   .init = sync_init,
   .finish = sync_finish,
   .signal = sync_signal,
   .reset = sync_reset,
   .move = sync_move,
   .wait_many = sync_wait_many,
};

uint64_t
radv_console_sync_wait_submitted(uint32_t wait_count, const struct vk_sync_wait *waits)
{
   uint64_t number = SIGNALLED;

   sync_wait_many(NULL, wait_count, waits, VK_SYNC_WAIT_PENDING, UINT64_MAX);

   for (uint32_t i = 0; i < wait_count; i++) {
      if (waits[i].sync->type != &vk_sync_dummy_type)
         number = MAX2(number, get_number(waits[i].sync));
   }
   return number;
}

void
radv_console_sync_signal_at(uint32_t signal_count, const struct vk_sync_signal *signals, uint64_t number)
{
   for (uint32_t i = 0; i < signal_count; i++) {
      if (signals[i].sync->type != &vk_sync_dummy_type)
         set_number(signals[i].sync, number);
   }
}

VkResult
radv_console_copy_sync_payloads(struct vk_device *device, uint32_t wait_count, const struct vk_sync_wait *waits,
                                uint32_t signal_count, const struct vk_sync_signal *signals)
{
   radv_console_sync_signal_at(signal_count, signals, radv_console_sync_wait_submitted(wait_count, waits));
   return VK_SUCCESS;
}
