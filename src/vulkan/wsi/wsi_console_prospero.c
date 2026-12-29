/*
 * Copyright 2026 Mikołaj Mikołajczyk
 * SPDX-License-Identifier: MIT
 *
 * The PlayStation 5's display. Nothing works yet, so no swapchain can be created.
 */

#include "wsi_console_display.h"

#include <stddef.h>

struct wsi_console_display *
wsi_console_display_open(uint32_t width, uint32_t height, uint32_t pitch_in_pixels, uint32_t image_count,
                         void *const *images)
{
   return NULL;
}

bool
wsi_console_display_flip(struct wsi_console_display *display, uint32_t image)
{
   return false;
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
