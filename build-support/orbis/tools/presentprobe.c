/*
 * Copyright 2026 Mikołaj Mikołajczyk
 * SPDX-License-Identifier: MIT
 *
 * Presents to the console's swapchain, on the host.
 *
 *    presentprobe                                    present, waiting on a semaphore that a submission signals
 *    presentprobe --create-destroy [N] [--images K]  N times: create a swapchain, present one frame, destroy it
 *    presentprobe --acquire-timeout [--images K]     take every image, then ask for one more: without a wait
 *                                                    that is VK_NOT_READY, with one it is VK_TIMEOUT
 */
#include <vulkan/vulkan.h>

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(what, expr)                                                                                     \
   do {                                                                                                       \
      const VkResult _r = (expr);                                                                             \
      printf("presentprobe: %-34s -> %d%s\n", (what), _r, _r == VK_SUCCESS ? "" : "  FAILED");                \
      fflush(stdout);                                                                                         \
      if (_r != VK_SUCCESS)                                                                                   \
         return 1;                                                                                            \
   } while (0)

/* Everything the two new modes need that is not the swapchain itself. Built once by probe_open and then
 * left alone: a mode that recreated the device per iteration would be measuring device creation. */
struct probe {
   VkInstance               inst;
   VkPhysicalDevice         pdev;
   VkDevice                 dev;
   VkQueue                  queue;
   uint32_t                 qidx;
   VkSurfaceKHR             surface;
   VkSurfaceFormatKHR       fmt;
   VkSurfaceCapabilitiesKHR caps;
   VkCommandPool            pool;
   VkCommandBuffer          cmd;
};

static int
probe_open(struct probe *p)
{
   memset(p, 0, sizeof(*p));

   const char *inst_exts[] = {VK_KHR_SURFACE_EXTENSION_NAME, VK_EXT_HEADLESS_SURFACE_EXTENSION_NAME};
   VkApplicationInfo app = {.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
                            .pApplicationName = "presentprobe",
                            .apiVersion = VK_API_VERSION_1_3};
   VkInstanceCreateInfo ici = {.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
                               .pApplicationInfo = &app,
                               .enabledExtensionCount = 2,
                               .ppEnabledExtensionNames = inst_exts};
   CHECK("vkCreateInstance", vkCreateInstance(&ici, NULL, &p->inst));

   uint32_t ndev = 0;
   vkEnumeratePhysicalDevices(p->inst, &ndev, NULL);
   if (ndev == 0) {
      printf("presentprobe: no physical device - is VK_DRIVER_FILES pointing at the orbis ICD?\n");
      return 1;
   }
   ndev = 1;
   vkEnumeratePhysicalDevices(p->inst, &ndev, &p->pdev);

   VkPhysicalDeviceProperties props;
   vkGetPhysicalDeviceProperties(p->pdev, &props);
   printf("presentprobe: device \"%s\"\n", props.deviceName);

   uint32_t nq = 0;
   vkGetPhysicalDeviceQueueFamilyProperties(p->pdev, &nq, NULL);
   VkQueueFamilyProperties *qf = calloc(nq, sizeof(*qf));
   vkGetPhysicalDeviceQueueFamilyProperties(p->pdev, &nq, qf);
   p->qidx = UINT32_MAX;
   for (uint32_t i = 0; i < nq; i++)
      if (qf[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) {
         p->qidx = i;
         break;
      }
   free(qf);
   if (p->qidx == UINT32_MAX) {
      printf("presentprobe: no graphics queue\n");
      return 1;
   }

   const float prio = 1.f;
   VkDeviceQueueCreateInfo qci = {.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
                                  .queueFamilyIndex = p->qidx,
                                  .queueCount = 1,
                                  .pQueuePriorities = &prio};
   const char *dev_exts[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
   VkDeviceCreateInfo dci = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
                             .queueCreateInfoCount = 1,
                             .pQueueCreateInfos = &qci,
                             .enabledExtensionCount = 1,
                             .ppEnabledExtensionNames = dev_exts};
   CHECK("vkCreateDevice", vkCreateDevice(p->pdev, &dci, NULL, &p->dev));

   vkGetDeviceQueue(p->dev, p->qidx, 0, &p->queue);

   PFN_vkCreateHeadlessSurfaceEXT create_surface =
      (PFN_vkCreateHeadlessSurfaceEXT)vkGetInstanceProcAddr(p->inst, "vkCreateHeadlessSurfaceEXT");
   if (create_surface == NULL) {
      printf("presentprobe: vkCreateHeadlessSurfaceEXT is not exposed\n");
      return 1;
   }
   VkHeadlessSurfaceCreateInfoEXT sci = {.sType = VK_STRUCTURE_TYPE_HEADLESS_SURFACE_CREATE_INFO_EXT};
   CHECK("vkCreateHeadlessSurfaceEXT", create_surface(p->inst, &sci, NULL, &p->surface));

   VkBool32 supported = VK_FALSE;
   vkGetPhysicalDeviceSurfaceSupportKHR(p->pdev, p->qidx, p->surface, &supported);
   printf("presentprobe: queue family %u presents: %s\n", p->qidx, supported ? "yes" : "NO");

   uint32_t nfmt = 0;
   vkGetPhysicalDeviceSurfaceFormatsKHR(p->pdev, p->surface, &nfmt, NULL);
   VkSurfaceFormatKHR *fmts = calloc(nfmt ? nfmt : 1, sizeof(*fmts));
   vkGetPhysicalDeviceSurfaceFormatsKHR(p->pdev, p->surface, &nfmt, fmts);
   p->fmt = fmts[0];
   free(fmts);
   printf("presentprobe: %u surface format(s), taking [0] = %d / colourspace %d\n", nfmt, p->fmt.format,
          p->fmt.colorSpace);

   vkGetPhysicalDeviceSurfaceCapabilitiesKHR(p->pdev, p->surface, &p->caps);

   VkCommandPoolCreateInfo pci = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
                                  .queueFamilyIndex = p->qidx};
   CHECK("vkCreateCommandPool", vkCreateCommandPool(p->dev, &pci, NULL, &p->pool));
   VkCommandBufferAllocateInfo cbai = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
                                       .commandPool = p->pool,
                                       .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
                                       .commandBufferCount = 1};
   CHECK("vkAllocateCommandBuffers", vkAllocateCommandBuffers(p->dev, &cbai, &p->cmd));
   VkCommandBufferBeginInfo bi = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
   vkBeginCommandBuffer(p->cmd, &bi);
   CHECK("vkEndCommandBuffer", vkEndCommandBuffer(p->cmd));

   return 0;
}

static void
probe_close(struct probe *p)
{
   if (p->dev != VK_NULL_HANDLE) {
      vkDeviceWaitIdle(p->dev);
      if (p->pool != VK_NULL_HANDLE)
         vkDestroyCommandPool(p->dev, p->pool, NULL);
      vkDestroyDevice(p->dev, NULL);
   }
   if (p->inst != VK_NULL_HANDLE) {
      if (p->surface != VK_NULL_HANDLE)
         vkDestroySurfaceKHR(p->inst, p->surface, NULL);
      vkDestroyInstance(p->inst, NULL);
   }
   memset(p, 0, sizeof(*p));
}

/* `images` of 0 means "whatever the surface says is the minimum", which is what an application does and
 * what the default mode has always asked for. Anything else is passed through untouched - including a
 * count BELOW that minimum, which is the only way to make the WSI fall back from registering the
 * swapchain's own images to allocating its own and copying into them. */
static VkResult
probe_make_swapchain(struct probe *p, uint32_t images, VkSwapchainKHR *out)
{
   const uint32_t want = images != 0 ? images : (p->caps.minImageCount < 2 ? 2 : p->caps.minImageCount);
   VkSwapchainCreateInfoKHR swci = {.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
                                    .surface = p->surface,
                                    .minImageCount = want,
                                    .imageFormat = p->fmt.format,
                                    .imageColorSpace = p->fmt.colorSpace,
                                    .imageExtent = {1920, 1080},
                                    .imageArrayLayers = 1,
                                    .imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
                                    .imageSharingMode = VK_SHARING_MODE_EXCLUSIVE,
                                    .preTransform = p->caps.currentTransform,
                                    .compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
                                    .presentMode = VK_PRESENT_MODE_FIFO_KHR,
                                    .clipped = VK_TRUE};
   *out = VK_NULL_HANDLE;
   return vkCreateSwapchainKHR(p->dev, &swci, NULL, out);
}

/* ---------------------------------------------------------------- the original probe, unchanged
 *
 * One swapchain, one present that waits on a semaphore, and a second present to flush the deferral. This
 * is what build.sh has always run and what reproduced two NULL sync entries; the modes below are extra
 * arguments and take nothing away from it.
 */
static int
probe_default(struct probe *p)
{
   VkSwapchainKHR swapchain = VK_NULL_HANDLE;
   CHECK("vkCreateSwapchainKHR", probe_make_swapchain(p, 0, &swapchain));

   uint32_t nimg = 0;
   vkGetSwapchainImagesKHR(p->dev, swapchain, &nimg, NULL);
   printf("presentprobe: swapchain has %u image(s)\n", nimg);

   VkSemaphoreCreateInfo sem_ci = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
   VkSemaphore acquired = VK_NULL_HANDLE, rendered = VK_NULL_HANDLE;
   CHECK("vkCreateSemaphore(acquired)", vkCreateSemaphore(p->dev, &sem_ci, NULL, &acquired));
   CHECK("vkCreateSemaphore(rendered)", vkCreateSemaphore(p->dev, &sem_ci, NULL, &rendered));

   uint32_t image_index = 0;
   CHECK("vkAcquireNextImageKHR",
         vkAcquireNextImageKHR(p->dev, swapchain, 1000000000ull, acquired, VK_NULL_HANDLE, &image_index));
   printf("presentprobe: acquired image %u\n", image_index);

   const VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
   VkSubmitInfo si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
                      .waitSemaphoreCount = 1,
                      .pWaitSemaphores = &acquired,
                      .pWaitDstStageMask = &wait_stage,
                      .commandBufferCount = 1,
                      .pCommandBuffers = &p->cmd,
                      .signalSemaphoreCount = 1,
                      .pSignalSemaphores = &rendered};
   CHECK("vkQueueSubmit(signals rendered)", vkQueueSubmit(p->queue, 1, &si, VK_NULL_HANDLE));

   printf("presentprobe: --- vkQueuePresentKHR, waiting on one semaphore ---\n");
   fflush(stdout);
   VkPresentInfoKHR pi = {.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
                          .waitSemaphoreCount = 1,
                          .pWaitSemaphores = &rendered,
                          .swapchainCount = 1,
                          .pSwapchains = &swapchain,
                          .pImageIndices = &image_index};
   const VkResult pr = vkQueuePresentKHR(p->queue, &pi);
   printf("presentprobe: vkQueuePresentKHR -> %d%s\n", pr,
          pr == VK_SUCCESS ? "  THE PRESENT PATH SURVIVED" : "");
   fflush(stdout);

   {
      uint32_t second = 0;
      const VkResult acq2 =
         vkAcquireNextImageKHR(p->dev, swapchain, UINT64_MAX, VK_NULL_HANDLE, VK_NULL_HANDLE, &second);
      printf("presentprobe: --- second acquire -> %d, image %u ---\n", acq2, second);
      fflush(stdout);

      if (acq2 == VK_SUCCESS) {
         VkPresentInfoKHR pi2 = {.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
                                 .swapchainCount = 1,
                                 .pSwapchains = &swapchain,
                                 .pImageIndices = &second};
         const VkResult pr2 = vkQueuePresentKHR(p->queue, &pi2);
         printf("presentprobe: second vkQueuePresentKHR -> %d%s\n", pr2,
                pr2 == VK_SUCCESS ? "  THE DEFERRED FRAME WAS FLUSHED" : "");
         fflush(stdout);
      }
   }

   vkQueueWaitIdle(p->queue);
   vkDestroySwapchainKHR(p->dev, swapchain, NULL);
   vkDestroySemaphore(p->dev, acquired, NULL);
   vkDestroySemaphore(p->dev, rendered, NULL);
   printf("presentprobe: done\n");
   return pr == VK_SUCCESS ? 0 : 1;
}

/* The frame is still on its way to the display when the swapchain goes. */
static int
probe_create_destroy(struct probe *p, unsigned loops, uint32_t images)
{
   printf("presentprobe: create/destroy loop - %u iteration(s), %u image(s) requested\n", loops, images);
   fflush(stdout);

   for (unsigned i = 0; i < loops; i++) {
      VkSwapchainKHR swapchain = VK_NULL_HANDLE;
      const VkResult cr = probe_make_swapchain(p, images, &swapchain);
      if (cr != VK_SUCCESS) {
         printf("presentprobe: iteration %u: vkCreateSwapchainKHR -> %d  FAILED\n", i, cr);
         return 1;
      }

      uint32_t nimg = 0;
      vkGetSwapchainImagesKHR(p->dev, swapchain, &nimg, NULL);

      VkSemaphoreCreateInfo sem_ci = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
      VkSemaphore acquired = VK_NULL_HANDLE, rendered = VK_NULL_HANDLE;
      vkCreateSemaphore(p->dev, &sem_ci, NULL, &acquired);
      vkCreateSemaphore(p->dev, &sem_ci, NULL, &rendered);

      uint32_t idx = 0;
      const VkResult acq =
         vkAcquireNextImageKHR(p->dev, swapchain, 1000000000ull, acquired, VK_NULL_HANDLE, &idx);
      if (acq != VK_SUCCESS) {
         printf("presentprobe: iteration %u: vkAcquireNextImageKHR -> %d  FAILED\n", i, acq);
         return 1;
      }

      const VkPipelineStageFlags wait_stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
      VkSubmitInfo si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
                         .waitSemaphoreCount = 1,
                         .pWaitSemaphores = &acquired,
                         .pWaitDstStageMask = &wait_stage,
                         .commandBufferCount = 1,
                         .pCommandBuffers = &p->cmd,
                         .signalSemaphoreCount = 1,
                         .pSignalSemaphores = &rendered};
      vkQueueSubmit(p->queue, 1, &si, VK_NULL_HANDLE);

      VkPresentInfoKHR pi = {.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
                             .waitSemaphoreCount = 1,
                             .pWaitSemaphores = &rendered,
                             .swapchainCount = 1,
                             .pSwapchains = &swapchain,
                             .pImageIndices = &idx};
      const VkResult pr = vkQueuePresentKHR(p->queue, &pi);

      /* Idle first, so the destroy below is the only thing left that can touch the images. Without it a
       * fault could be blamed on a submission still running, which is exactly the ambiguity this loop
       * exists to remove. */
      vkQueueWaitIdle(p->queue);

      printf("presentprobe: iteration %2u: %u image(s), acquired %u, present -> %d, destroying with a "
             "frame still pending\n",
             i, nimg, idx, pr);
      fflush(stdout);

      vkDestroySwapchainKHR(p->dev, swapchain, NULL);
      vkDestroySemaphore(p->dev, acquired, NULL);
      vkDestroySemaphore(p->dev, rendered, NULL);
   }

   printf("presentprobe: create/destroy loop survived %u teardown(s) with a deferred frame pending\n",
          loops);
   return 0;
}

static const char *
probe_result_name(VkResult r)
{
   switch (r) {
   case VK_SUCCESS:   return "VK_SUCCESS";
   case VK_NOT_READY: return "VK_NOT_READY";
   case VK_TIMEOUT:   return "VK_TIMEOUT";
   default:           return "(other)";
   }
}

static int
probe_acquire_timeout(struct probe *p, uint32_t images)
{
   printf("presentprobe: acquire timeout codes - %u image(s) requested\n", images);
   fflush(stdout);

   VkSwapchainKHR swapchain = VK_NULL_HANDLE;
   CHECK("vkCreateSwapchainKHR", probe_make_swapchain(p, images, &swapchain));

   uint32_t nimg = 0;
   vkGetSwapchainImagesKHR(p->dev, swapchain, &nimg, NULL);

   /* 100 ms rather than 0, because acquire skips an image it has just handed back once before
    * returning it - a zero timeout can stop one image early and then the swapchain is not actually
    * empty, which is the one precondition this test has. */
   unsigned held = 0;
   for (;;) {
      uint32_t idx = 0;
      const VkResult acq = vkAcquireNextImageKHR(p->dev, swapchain, 100ull * 1000 * 1000,
                                                 VK_NULL_HANDLE, VK_NULL_HANDLE, &idx);
      if (acq != VK_SUCCESS)
         break;
      held++;
      if (held > nimg)
         break;
   }
   printf("presentprobe: swapchain has %u image(s), %u now held - it can hand out no more\n", nimg,
          held);

   uint32_t idx = 0;
   const VkResult zero = vkAcquireNextImageKHR(p->dev, swapchain, 0, VK_NULL_HANDLE, VK_NULL_HANDLE,
                                               &idx);
   const VkResult finite = vkAcquireNextImageKHR(p->dev, swapchain, 50ull * 1000 * 1000,
                                                 VK_NULL_HANDLE, VK_NULL_HANDLE, &idx);

   printf("presentprobe: timeout 0     -> %d %s (want %d VK_NOT_READY)\n", zero,
          probe_result_name(zero), VK_NOT_READY);
   printf("presentprobe: timeout 50 ms -> %d %s (want %d VK_TIMEOUT)\n", finite,
          probe_result_name(finite), VK_TIMEOUT);

   vkDestroySwapchainKHR(p->dev, swapchain, NULL);

   int rc = 0;
   if (held != nimg) {
      printf("presentprobe: FAILED - held %u of %u images, so the swapchain was not empty and neither "
             "answer means anything\n",
             held, nimg);
      rc = 1;
   }
   if (zero != VK_NOT_READY) {
      printf("presentprobe: FAILED - a zero timeout must be VK_NOT_READY, not %s\n",
             probe_result_name(zero));
      rc = 1;
   }
   if (finite != VK_TIMEOUT) {
      printf("presentprobe: FAILED - an expired non-zero timeout must be VK_TIMEOUT, not %s. A caller "
             "that tells the two apart reads this as a swapchain with no images rather than as a wait "
             "that ran out.\n",
             probe_result_name(finite));
      rc = 1;
   }
   if (rc == 0)
      printf("presentprobe: acquire reports VK_NOT_READY for a poll and VK_TIMEOUT for an expired "
             "wait\n");
   return rc;
}

int
main(int argc, char **argv)
{
   unsigned create_destroy = 0;
   bool     acquire_timeout = false;
   uint32_t images = 0;

   for (int i = 1; i < argc; i++) {
      const bool has_n = i + 1 < argc && argv[i + 1][0] >= '0' && argv[i + 1][0] <= '9';

      if (strcmp(argv[i], "--create-destroy") == 0) {
         create_destroy = has_n ? (unsigned)strtoul(argv[++i], NULL, 10) : 16;
      } else if (strcmp(argv[i], "--acquire-timeout") == 0) {
         acquire_timeout = true;
      } else if (strcmp(argv[i], "--images") == 0 && i + 1 < argc) {
         images = (uint32_t)strtoul(argv[++i], NULL, 10);
      } else {
         printf("presentprobe: usage: presentprobe [--create-destroy [N]] "
                "[--acquire-timeout] [--images N]\n");
         return 2;
      }
   }

   struct probe p;
   const int    opened = probe_open(&p);
   if (opened != 0)
      return opened;

   int rc = 0;
   if (create_destroy == 0 && !acquire_timeout)
      rc = probe_default(&p);
   if (create_destroy != 0)
      rc |= probe_create_destroy(&p, create_destroy, images);
   if (acquire_timeout)
      rc |= probe_acquire_timeout(&p, images);

   probe_close(&p);
   return rc;
}
