/*
 * Copyright 2026 Mikołaj Mikołajczyk
 * SPDX-License-Identifier: MIT
 *
 * The display of a console: it scans out a fixed set of buffers and shows them in the order of the flips.
 */

#ifndef WSI_CONSOLE_DISPLAY_H
#define WSI_CONSOLE_DISPLAY_H

#include <stdbool.h>
#include <stdint.h>

#define WSI_CONSOLE_MAX_IMAGES 8

struct wsi_console_display;

/* Whether the display reads images in the GPU's own layout for scan-out. Otherwise it reads linear ones. */
bool wsi_console_display_is_tiled(void);

/* The images have 32 bits per pixel, red in the lowest byte. The pitch is only for linear ones. Returns NULL when the
 * display refuses them. */
struct wsi_console_display *wsi_console_display_open(uint32_t width, uint32_t height, uint32_t pitch_in_pixels,
                                                     uint32_t image_count, void *const *images);

/* Shows the image at a vertical blank after all earlier flips. */
bool wsi_console_display_flip(struct wsi_console_display *display, uint32_t image);

/* The number of flips that have not reached the screen. The image of the last one that has is still being read. */
uint32_t wsi_console_display_pending(struct wsi_console_display *display);

void wsi_console_display_close(struct wsi_console_display *display);

#endif
