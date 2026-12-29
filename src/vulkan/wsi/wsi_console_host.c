/*
 * Copyright 2026 Mikołaj Mikołajczyk
 * SPDX-License-Identifier: MIT
 *
 * No display, for running the console driver's code on a computer. Every flip is over at once.
 */

#include "wsi_console_display.h"

#include <stdlib.h>
#include <string.h>

struct wsi_console_display {
   uint32_t image_count;
};

static struct wsi_console_display host_display;

bool
wsi_console_display_is_tiled(void)
{
   const char *gpu = getenv("RADV_CONSOLE_GPU");

   return gpu && !strcmp(gpu, "prospero");
}

struct wsi_console_display *
wsi_console_display_open(uint32_t width, uint32_t height, uint32_t pitch_in_pixels, uint32_t image_count,
                         void *const *images)
{
   host_display.image_count = image_count;
   return &host_display;
}

bool
wsi_console_display_flip(struct wsi_console_display *display, uint32_t image)
{
   return image < display->image_count;
}

uint32_t
wsi_console_display_pending(struct wsi_console_display *display)
{
   return 0;
}

void
wsi_console_display_close(struct wsi_console_display *display)
{
}
