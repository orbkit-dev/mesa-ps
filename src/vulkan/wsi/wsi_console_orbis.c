/*
 * Copyright 2026 Mikołaj Mikołajczyk
 * SPDX-License-Identifier: MIT
 *
 * The PlayStation 4's display, which is sceVideoOut.
 */

#include "wsi_console_display.h"

#include "util/log.h"

#include <orbis/VideoOut.h>
#include <stdlib.h>

struct wsi_console_display {
   int32_t handle;
   int64_t flips;
};

bool
wsi_console_display_is_tiled(void)
{
   return false;
}

struct wsi_console_display *
wsi_console_display_open(uint32_t width, uint32_t height, uint32_t pitch_in_pixels, uint32_t image_count,
                         void *const *images)
{
   struct wsi_console_display *display = calloc(1, sizeof(*display));
   if (!display)
      return NULL;

   display->handle = sceVideoOutOpen(ORBIS_VIDEO_USER_MAIN, ORBIS_VIDEO_OUT_BUS_MAIN, 0, NULL);
   if (display->handle < 0) {
      mesa_loge("wsi/console: sceVideoOutOpen: 0x%08x", (unsigned)display->handle);
      free(display);
      return NULL;
   }

   /* SRGB says how the display reads the bytes. An UNORM image with encoded values is shown correctly too. */
   OrbisVideoOutBufferAttribute attribute = {0};
   sceVideoOutSetBufferAttribute(&attribute, ORBIS_VIDEO_OUT_PIXEL_FORMAT_A8B8G8R8_SRGB,
                                 ORBIS_VIDEO_OUT_TILING_MODE_LINEAR, ORBIS_VIDEO_OUT_ASPECT_RATIO_16_9, width, height,
                                 pitch_in_pixels);

   int32_t ret = sceVideoOutRegisterBuffers(display->handle, 0, images, image_count, &attribute);
   if (ret < 0) {
      mesa_loge("wsi/console: sceVideoOutRegisterBuffers: 0x%08x for %u images of %ux%u, pitch %u", (unsigned)ret,
                image_count, width, height, pitch_in_pixels);
      wsi_console_display_close(display);
      return NULL;
   }

   ret = sceVideoOutSetFlipRate(display->handle, ORBIS_VIDEO_OUT_FLIP_60HZ);
   if (ret < 0)
      mesa_logw("wsi/console: sceVideoOutSetFlipRate: 0x%08x", (unsigned)ret);

   return display;
}

bool
wsi_console_display_flip(struct wsi_console_display *display, uint32_t image)
{
   const int32_t ret =
      sceVideoOutSubmitFlip(display->handle, image, ORBIS_VIDEO_OUT_FLIP_VSYNC, ++display->flips);
   if (ret)
      mesa_loge("wsi/console: sceVideoOutSubmitFlip: 0x%08x", (unsigned)ret);

   return !ret;
}

uint32_t
wsi_console_display_pending(struct wsi_console_display *display)
{
   OrbisVideoOutFlipStatus status = {0};

   if (sceVideoOutGetFlipStatus(display->handle, &status) || status.numFlipPending < 0)
      return 0;

   return status.numFlipPending;
}

void
wsi_console_display_close(struct wsi_console_display *display)
{
   sceVideoOutClose(display->handle);
   free(display);
}
