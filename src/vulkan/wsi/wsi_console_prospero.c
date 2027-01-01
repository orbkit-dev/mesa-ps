/*
 * Copyright 2026 Mikołaj Mikołajczyk
 * SPDX-License-Identifier: MIT
 *
 * The PlayStation 5's display. It takes images of 1920x1080 and 3840x2160 in the layout 64K_R_X, which addrlib chooses
 * for scan-out. It refuses linear ones.
 */

#include "wsi_console_display.h"

#include "util/log.h"
#include "util/macros.h"

#include <prospero/libSceVideoOut.h>
#include <stdlib.h>

/* The PlayStation 4's name for the user that every title may open the display for. */
#define USER_MAIN 0xff
#define BUS_MAIN  0

#define FORMAT_R8G8B8A8_SRGB 0x8000000022000000ull
#define TILING_64K_R_X       0
#define FLIP_RATE_60HZ       0
#define FLIP_VSYNC           1

/* What sceVideoOutRegisterBuffers2() takes for each image. */
struct buffer {
   void *pixels;
   void *compression;
   void *unknown[2];
};

struct wsi_console_display {
   int32_t handle;
   int64_t flips;
};

bool
wsi_console_display_is_tiled(void)
{
   return true;
}

struct wsi_console_display *
wsi_console_display_open(uint32_t width, uint32_t height, uint32_t pitch_in_pixels, uint32_t image_count,
                         void *const *images)
{
   struct buffer buffers[WSI_CONSOLE_MAX_IMAGES] = {0};
   uint64_t attribute[10] = {0}; /* 0x50 bytes, which the system fills */

   struct wsi_console_display *display = calloc(1, sizeof(*display));
   if (!display)
      return NULL;

   display->handle = sceVideoOutOpen(USER_MAIN, BUS_MAIN, 0, NULL);
   if (display->handle < 0) {
      mesa_loge("wsi/console: sceVideoOutOpen: 0x%08x", (unsigned)display->handle);
      free(display);
      return NULL;
   }

   for (uint32_t i = 0; i < image_count; i++)
      buffers[i].pixels = images[i];

   sceVideoOutSetBufferAttribute2((void *)attribute, FORMAT_R8G8B8A8_SRGB, TILING_64K_R_X, width, height, 0, 0, 0);
   int32_t ret = sceVideoOutRegisterBuffers2(display->handle, 0, 0, buffers, image_count, (void *)attribute, 0, NULL);
   if (ret < 0) {
      mesa_loge("wsi/console: sceVideoOutRegisterBuffers2: 0x%08x for %u images of %ux%u", (unsigned)ret, image_count,
                width, height);
      wsi_console_display_close(display);
      return NULL;
   }

   ret = sceVideoOutSetFlipRate(display->handle, FLIP_RATE_60HZ);
   if (ret < 0)
      mesa_logw("wsi/console: sceVideoOutSetFlipRate: 0x%08x", (unsigned)ret);

   return display;
}

bool
wsi_console_display_flip(struct wsi_console_display *display, uint32_t image)
{
   const int32_t ret = sceVideoOutSubmitFlip(display->handle, image, FLIP_VSYNC, ++display->flips);
   if (ret)
      mesa_loge("wsi/console: sceVideoOutSubmitFlip: 0x%08x", (unsigned)ret);

   return !ret;
}

uint32_t
wsi_console_display_pending(struct wsi_console_display *display)
{
   const int32_t pending = sceVideoOutIsFlipPending(display->handle);

   return MAX2(pending, 0);
}

void
wsi_console_display_close(struct wsi_console_display *display)
{
   sceVideoOutClose(display->handle);
   free(display);
}
