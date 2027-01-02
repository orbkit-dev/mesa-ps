/*
 * Copyright 2026 Mikołaj Mikołajczyk
 * SPDX-License-Identifier: MIT
 *
 * The way to the GPU. A process has one ring and the GPU works through it in order, so one number says how far it got.
 *
 * A submission is one stream of commands, copied into staging memory. The last thing in it writes its number to the
 * fence. Work that was submitted earlier therefore needs no semaphore on the GPU.
 */

#ifndef RADV_CONSOLE_RING_H
#define RADV_CONSOLE_RING_H

#include "amd_family.h"

#include "util/simple_mtx.h"

#include <stdbool.h>
#include <stdint.h>

#define RADV_CONSOLE_RING_SLOTS   16
#define RADV_CONSOLE_SLOT_DWORDS  (512 * 1024)
#define RADV_CONSOLE_FENCE_BYTES  16384
#define RADV_CONSOLE_RING_BYTES   (RADV_CONSOLE_FENCE_BYTES + RADV_CONSOLE_RING_SLOTS * RADV_CONSOLE_SLOT_DWORDS * 4ull)

struct radv_console_ring {
   volatile uint32_t *fence;       /* the number of the last submission that finished */
   volatile uint32_t *drain_fence; /* GFX7 writes this one first; never read */
   void *streamout_state;          /* only for the GPU. The numbers in it go on for as long as the process lives. */
   uint32_t *staging;
   enum amd_gfx_level gfx_level;   /* set before the first submission */
   bool dump;

   /* The number of the last submission. Written under the mutex, read without it. */
   uint64_t submitted;

   /* Held from begin to end. */
   simple_mtx_t mutex;
   uint32_t *buf;
   unsigned cdw;
};

/* map has RADV_CONSOLE_RING_BYTES, which the CPU and the GPU can access. */
void radv_console_ring_init(struct radv_console_ring *ring, void *map);

/* Returns false when the GPU does not free a slot in time, which means that it hangs. */
bool radv_console_ring_begin(struct radv_console_ring *ring);
unsigned radv_console_ring_space(const struct radv_console_ring *ring);
void radv_console_ring_emit(struct radv_console_ring *ring, const uint32_t *dwords, unsigned count);
/* Returns the number of the submission, or 0 when the console refused it. Ends the submission in both cases. */
uint64_t radv_console_ring_end(struct radv_console_ring *ring);
void radv_console_ring_cancel(struct radv_console_ring *ring);

uint64_t radv_console_ring_submitted(struct radv_console_ring *ring);
uint64_t radv_console_ring_completed(struct radv_console_ring *ring);
bool radv_console_ring_wait(struct radv_console_ring *ring, uint64_t number, uint64_t abs_timeout_ns);
/* Tells the system when the GPU is idle. Otherwise only the next submission would, and a program that waits for its user
 * makes none. */
void radv_console_ring_report_idle(struct radv_console_ring *ring);

/* Paces a loop that polls the GPU, and reports when it takes long. An endless wait stays endless, as Vulkan demands. */
struct radv_console_poll {
   struct radv_console_ring *ring;
   uint64_t abs_timeout_ns;
   uint64_t next_report_ns;
   unsigned reports;
};

void radv_console_poll_init(struct radv_console_poll *poll, struct radv_console_ring *ring, uint64_t abs_timeout_ns);
/* Pauses, and returns false at the timeout. */
bool radv_console_poll_again(struct radv_console_poll *poll);

#endif
