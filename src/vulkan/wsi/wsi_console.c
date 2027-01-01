/*
 * Copyright 2026 Mikołaj Mikołajczyk
 * SPDX-License-Identifier: MIT
 *
 * Swapchains on a console's display. The surface is a VK_EXT_headless_surface, whose swapchains and formats are replaced
 * here.
 *
 * The display scans out the images themselves, so nothing is copied. An image goes from the application into a queue. It
 * is flipped when the GPU has finished it, and it is free again when the display has moved on to a later one. A thread
 * waits for the GPU and flips, because an application may draw one frame and then nothing until the user presses a button.
 */

#include "util/log.h"
#include "util/macros.h"
#include "util/os_time.h"
#include "util/u_thread.h"
#include "vk_util.h"
#include "wsi_common_private.h"
#include "wsi_console_display.h"

#define NSEC_PER_MSEC 1000000ull
/* How long the thread waits for the GPU before it looks whether it has to end. */
#define FENCE_WAIT    (100 * NSEC_PER_MSEC)

struct wsi_console_swapchain {
   struct wsi_swapchain base;
   struct wsi_console_display *display;

   thrd_t thread;
   /* Protects everything below, and the display. */
   mtx_t mutex;
   /* An image was presented, or the thread has to end. */
   cnd_t changed;
   bool stop;

   /* An error stays until the application makes a new swapchain. */
   VkResult status;

   /* Presented images, oldest first. The first flipped_count of them are with the display. */
   uint32_t queue[WSI_CONSOLE_MAX_IMAGES];
   uint32_t queue_count;
   uint32_t flipped_count;

   struct wsi_image images[WSI_CONSOLE_MAX_IMAGES];
   /* Acquired by the application, or in the queue. */
   bool busy[WSI_CONSOLE_MAX_IMAGES];
};

/* Red is in the lowest byte in both. The display always decodes sRGB: with UNORM the application encodes, with SRGB the
 * GPU does. */
static const VkFormat formats[] = {
   VK_FORMAT_R8G8B8A8_UNORM,
   VK_FORMAT_R8G8B8A8_SRGB,
};

static VkResult
wsi_console_get_formats(VkIcdSurfaceBase *surface, struct wsi_device *wsi_device, uint32_t *count,
                        VkSurfaceFormatKHR *surface_formats)
{
   VK_OUTARRAY_MAKE_TYPED(VkSurfaceFormatKHR, out, surface_formats, count);

   for (unsigned i = 0; i < ARRAY_SIZE(formats); i++) {
      vk_outarray_append_typed(VkSurfaceFormatKHR, &out, format) {
         format->format = formats[i];
         format->colorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
      }
   }
   return vk_outarray_status(&out);
}

static VkResult
wsi_console_get_formats2(VkIcdSurfaceBase *surface, struct wsi_device *wsi_device, const void *info_next,
                         uint32_t *count, VkSurfaceFormat2KHR *surface_formats)
{
   VK_OUTARRAY_MAKE_TYPED(VkSurfaceFormat2KHR, out, surface_formats, count);

   for (unsigned i = 0; i < ARRAY_SIZE(formats); i++) {
      vk_outarray_append_typed(VkSurfaceFormat2KHR, &out, format) {
         format->surfaceFormat.format = formats[i];
         format->surfaceFormat.colorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
      }
   }
   return vk_outarray_status(&out);
}

static VkResult
wsi_console_get_present_modes(VkIcdSurfaceBase *surface, struct wsi_device *wsi_device, uint32_t *count,
                              VkPresentModeKHR *present_modes)
{
   VK_OUTARRAY_MAKE_TYPED(VkPresentModeKHR, out, present_modes, count);

   vk_outarray_append_typed(VkPresentModeKHR, &out, mode)
      *mode = VK_PRESENT_MODE_FIFO_KHR;

   return vk_outarray_status(&out);
}

/* Flips the presented images in their order, each when the GPU has finished it. */
static int
wsi_console_thread(void *data)
{
   struct wsi_console_swapchain *chain = data;
   const struct wsi_device *wsi = chain->base.wsi;

   u_thread_setname("wsi flip");

   mtx_lock(&chain->mutex);
   while (!chain->stop) {
      if (chain->status != VK_SUCCESS || chain->flipped_count == chain->queue_count) {
         cnd_wait(&chain->changed, &chain->mutex);
         continue;
      }

      /* Only this thread flips, so the image stays the next one while the mutex is free. */
      const uint32_t image = chain->queue[chain->flipped_count];
      mtx_unlock(&chain->mutex);
      const VkResult result = wsi->WaitForFences(chain->base.device, 1, &chain->base.fences[image], true, FENCE_WAIT);
      mtx_lock(&chain->mutex);

      if (result == VK_TIMEOUT)
         continue;
      else if (result != VK_SUCCESS)
         chain->status = result;
      else if (!wsi_console_display_flip(chain->display, image))
         chain->status = VK_ERROR_OUT_OF_DATE_KHR;
      else
         chain->flipped_count++;
   }
   mtx_unlock(&chain->mutex);

   return 0;
}

/* Takes back the images that the display no longer reads. Does not wait. The caller has the mutex. */
static VkResult
wsi_console_update(struct wsi_console_swapchain *chain)
{
   if (chain->status != VK_SUCCESS)
      return chain->status;

   /* The display still reads the image on the screen and the ones that wait for their turn. */
   const uint32_t in_use = wsi_console_display_pending(chain->display) + 1;
   while (chain->flipped_count > in_use) {
      chain->busy[chain->queue[0]] = false;
      chain->flipped_count--;
      chain->queue_count--;
      memmove(chain->queue, chain->queue + 1, chain->queue_count * sizeof(chain->queue[0]));
   }
   return VK_SUCCESS;
}

/* Whether images wait for the GPU or for the screen. */
static bool
wsi_console_is_showing(struct wsi_console_swapchain *chain)
{
   mtx_lock(&chain->mutex);
   const bool showing = wsi_console_update(chain) == VK_SUCCESS &&
                        (chain->flipped_count < chain->queue_count || wsi_console_display_pending(chain->display));
   mtx_unlock(&chain->mutex);

   return showing;
}

/* Shows what was presented, then stops the thread and the scan-out, so that the images can be freed. */
static void
wsi_console_close(struct wsi_console_swapchain *chain)
{
   if (!chain->display)
      return;

   const uint64_t deadline = os_time_get_nano() + 2000 * NSEC_PER_MSEC;
   while (wsi_console_is_showing(chain)) {
      if (os_time_get_nano() > deadline) {
         mesa_logw("wsi/console: the display did not finish in 2 s");
         break;
      }
      os_time_sleep(500);
   }

   mtx_lock(&chain->mutex);
   chain->stop = true;
   cnd_signal(&chain->changed);
   mtx_unlock(&chain->mutex);
   thrd_join(chain->thread, NULL);

   wsi_console_display_close(chain->display);
   chain->display = NULL;
   if (chain->status == VK_SUCCESS)
      chain->status = VK_ERROR_OUT_OF_DATE_KHR;
}

static struct wsi_image *
wsi_console_get_wsi_image(struct wsi_swapchain *wsi_chain, uint32_t image)
{
   return &container_of(wsi_chain, struct wsi_console_swapchain, base)->images[image];
}

static VkResult
wsi_console_acquire_next_image(struct wsi_swapchain *wsi_chain, const VkAcquireNextImageInfoKHR *info,
                               uint32_t *image_index)
{
   struct wsi_console_swapchain *chain = container_of(wsi_chain, struct wsi_console_swapchain, base);
   const uint64_t start = os_time_get_nano();

   while (true) {
      mtx_lock(&chain->mutex);
      const VkResult result = wsi_console_update(chain);
      uint32_t image = 0;
      while (image < chain->base.image_count && chain->busy[image])
         image++;
      const bool found = result == VK_SUCCESS && image < chain->base.image_count;
      if (found)
         chain->busy[image] = true;
      mtx_unlock(&chain->mutex);

      if (result != VK_SUCCESS)
         return result;
      if (found) {
         *image_index = image;
         return VK_SUCCESS;
      }

      if (!info->timeout)
         return VK_NOT_READY;
      if (os_time_get_nano() - start >= info->timeout)
         return VK_TIMEOUT;
      os_time_sleep(500);
   }
}

static VkResult
wsi_console_release_images(struct wsi_swapchain *wsi_chain, uint32_t count, const uint32_t *images)
{
   struct wsi_console_swapchain *chain = container_of(wsi_chain, struct wsi_console_swapchain, base);

   mtx_lock(&chain->mutex);
   for (uint32_t i = 0; i < count; i++)
      chain->busy[images[i]] = false;
   mtx_unlock(&chain->mutex);

   return VK_SUCCESS;
}

static VkResult
wsi_console_queue_present(struct wsi_swapchain *wsi_chain, uint32_t image, uint64_t present_id,
                          const VkPresentRegionKHR *damage)
{
   struct wsi_console_swapchain *chain = container_of(wsi_chain, struct wsi_console_swapchain, base);

   mtx_lock(&chain->mutex);
   assert(chain->busy[image] && chain->queue_count < chain->base.image_count);
   chain->queue[chain->queue_count++] = image;
   cnd_signal(&chain->changed);
   const VkResult result = wsi_console_update(chain);
   mtx_unlock(&chain->mutex);

   return result;
}

static VkResult
wsi_console_wait_for_present(struct wsi_swapchain *wsi_chain, uint64_t present_id, uint64_t timeout)
{
   return wsi_swapchain_wait_for_present_semaphore(wsi_chain, present_id, timeout);
}

static VkResult
wsi_console_destroy(struct wsi_swapchain *wsi_chain, const VkAllocationCallbacks *allocator)
{
   struct wsi_console_swapchain *chain = container_of(wsi_chain, struct wsi_console_swapchain, base);

   wsi_console_close(chain);
   for (uint32_t i = 0; i < chain->base.image_count; i++)
      wsi_destroy_image(&chain->base, &chain->images[i]);
   wsi_swapchain_finish(&chain->base);
   cnd_destroy(&chain->changed);
   mtx_destroy(&chain->mutex);
   vk_free(allocator, chain);

   return VK_SUCCESS;
}

static VkResult
wsi_console_create_swapchain(VkIcdSurfaceBase *surface, VkDevice device, struct wsi_device *wsi_device,
                             const VkSwapchainCreateInfoKHR *create_info, const VkAllocationCallbacks *allocator,
                             struct wsi_swapchain **swapchain)
{
   const uint32_t image_count = create_info->minImageCount;
   void *maps[WSI_CONSOLE_MAX_IMAGES];
   uint32_t created = 0;

   /* There is one display, and the new swapchain needs it. */
   VK_FROM_HANDLE(wsi_swapchain, old, create_info->oldSwapchain);
   if (old)
      wsi_console_close(container_of(old, struct wsi_console_swapchain, base));

   if (image_count > WSI_CONSOLE_MAX_IMAGES) {
      mesa_loge("wsi/console: %u images, and %u is the most", image_count, WSI_CONSOLE_MAX_IMAGES);
      return VK_ERROR_INITIALIZATION_FAILED;
   }

   struct wsi_console_swapchain *chain =
      vk_zalloc(allocator, sizeof(*chain), 8, VK_SYSTEM_ALLOCATION_SCOPE_OBJECT);
   if (!chain)
      return VK_ERROR_OUT_OF_HOST_MEMORY;

   const struct wsi_cpu_image_params image_params = {.base.image_type = WSI_IMAGE_TYPE_CPU};
   VkResult result =
      wsi_swapchain_init(wsi_device, &chain->base, device, create_info, &image_params.base, allocator);
   if (result != VK_SUCCESS) {
      vk_free(allocator, chain);
      return result;
   }

   if (wsi_console_display_is_tiled()) {
      chain->base.image_info.create.tiling = VK_IMAGE_TILING_OPTIMAL;
      chain->base.image_info.wsi.scanout = true;
   }

   chain->base.destroy = wsi_console_destroy;
   chain->base.get_wsi_image = wsi_console_get_wsi_image;
   chain->base.acquire_next_image = wsi_console_acquire_next_image;
   chain->base.release_images = wsi_console_release_images;
   chain->base.queue_present = wsi_console_queue_present;
   chain->base.wait_for_present = wsi_console_wait_for_present;
   chain->base.wait_for_present2 = wsi_console_wait_for_present;
   chain->base.present_mode = VK_PRESENT_MODE_FIFO_KHR;
   chain->base.image_count = image_count;

   for (; created < image_count; created++) {
      result = wsi_create_image(&chain->base, &chain->base.image_info, &chain->images[created]);
      if (result != VK_SUCCESS)
         goto fail;
      maps[created] = chain->images[created].cpu_map;
   }

   /* All images were made from the same description, so they have the same pitch. */
   chain->display = wsi_console_display_open(create_info->imageExtent.width, create_info->imageExtent.height,
                                             chain->images[0].row_pitches[0] / 4, image_count, maps);
   if (!chain->display) {
      result = VK_ERROR_INITIALIZATION_FAILED;
      goto fail;
   }

   mtx_init(&chain->mutex, mtx_plain);
   cnd_init(&chain->changed);
   if (u_thread_create(&chain->thread, wsi_console_thread, chain) != thrd_success) {
      mesa_loge("wsi/console: no thread for the flips");
      cnd_destroy(&chain->changed);
      mtx_destroy(&chain->mutex);
      wsi_console_display_close(chain->display);
      result = VK_ERROR_OUT_OF_HOST_MEMORY;
      goto fail;
   }

   *swapchain = &chain->base;
   return VK_SUCCESS;

fail:
   for (uint32_t i = 0; i < created; i++)
      wsi_destroy_image(&chain->base, &chain->images[i]);
   wsi_swapchain_finish(&chain->base);
   vk_free(allocator, chain);
   return result;
}

void
wsi_console_init_wsi(struct wsi_device *wsi_device)
{
   struct wsi_interface *iface = wsi_device->wsi[VK_ICD_WSI_PLATFORM_HEADLESS];

   iface->get_formats = wsi_console_get_formats;
   iface->get_formats2 = wsi_console_get_formats2;
   iface->get_present_modes = wsi_console_get_present_modes;
   iface->create_swapchain = wsi_console_create_swapchain;

   /* The display scans the images out, so there is nothing to blit to. */
   wsi_device->wants_linear = true;
}
