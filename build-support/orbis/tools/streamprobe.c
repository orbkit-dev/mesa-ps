/*
 * Copyright 2026 Mikołaj Mikołajczyk
 * SPDX-License-Identifier: MIT
 *
 * One small Vulkan workload per run, to compare command streams between two builds of the driver.
 *
 *     streamprobe <case> [--verify]
 *
 * --verify checks the memory the GPU wrote. Use it on a real GPU only: a host build executes nothing.
 * Exits non-zero on any Vulkan error, on a missing feature, and on a failed check.
 */
#include <vulkan/vulkan.h>

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "stream_shaders.h"

#define SIZE 64
#define DEPTH 16
#define WORDS 1024
#define RB_BYTES (SIZE * SIZE * 4)

#define VK(expr)                                                                                   \
   do {                                                                                            \
      const VkResult r_ = (expr);                                                                  \
      if (r_ != VK_SUCCESS)                                                                        \
         die(#expr, r_);                                                                           \
   } while (0)

static VkPhysicalDevice pdev;
static VkDevice dev;
static VkQueue queue;
static VkCommandBuffer cmd;
static VkPipelineLayout layout;
static VkDescriptorSet set;
static VkRenderPass pass;
static VkFramebuffer fb;
static VkImage target, volume;
static VkBuffer vertices, args, readback;
static uint32_t *readback_map;

static void
die(const char *what, int r)
{
   printf("streamprobe: FAILED - %.80s -> %d\n", what, r);
   exit(1);
}

static uint32_t
memory_type(uint32_t bits, VkMemoryPropertyFlags want)
{
   VkPhysicalDeviceMemoryProperties mp;
   vkGetPhysicalDeviceMemoryProperties(pdev, &mp);
   for (uint32_t i = 0; i < mp.memoryTypeCount; i++)
      if ((bits & (1u << i)) && (mp.memoryTypes[i].propertyFlags & want) == want)
         return i;
   die("no suitable memory type", 0);
   return 0;
}

static VkDeviceMemory
allocate(VkMemoryRequirements req, VkMemoryPropertyFlags want)
{
   VkDeviceMemory mem;
   VK(vkAllocateMemory(dev,
                       &(VkMemoryAllocateInfo){.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
                                               .allocationSize = req.size,
                                               .memoryTypeIndex = memory_type(req.memoryTypeBits, want)},
                       NULL, &mem));
   return mem;
}

#define FILL 0x5a17c0deu

static VkBuffer
make_buffer(VkDeviceSize size, VkBufferUsageFlags usage, void **map)
{
   VkBuffer buf;
   VkMemoryRequirements req;
   VK(vkCreateBuffer(dev,
                     &(VkBufferCreateInfo){.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = size, .usage = usage},
                     NULL, &buf));
   vkGetBufferMemoryRequirements(dev, buf, &req);
   VkDeviceMemory mem =
      allocate(req, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
   VK(vkBindBufferMemory(dev, buf, mem, 0));
   VK(vkMapMemory(dev, mem, 0, VK_WHOLE_SIZE, 0, map));
   memset(*map, 0, size);
   return buf;
}

static VkImageView
make_image(VkImageType type, VkFormat format, VkExtent3D extent, VkImageUsageFlags usage, VkImage *img)
{
   VkMemoryRequirements req;
   VkImageView view;
   VK(vkCreateImage(dev,
                    &(VkImageCreateInfo){.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
                                         .imageType = type,
                                         .format = format,
                                         .extent = extent,
                                         .mipLevels = 1,
                                         .arrayLayers = 1,
                                         .samples = VK_SAMPLE_COUNT_1_BIT,
                                         .tiling = VK_IMAGE_TILING_OPTIMAL,
                                         .usage = usage},
                    NULL, img));
   vkGetImageMemoryRequirements(dev, *img, &req);
   VK(vkBindImageMemory(dev, *img, allocate(req, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT), 0));
   VK(vkCreateImageView(dev,
                        &(VkImageViewCreateInfo){.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                                                 .image = *img,
                                                 .viewType = type == VK_IMAGE_TYPE_3D ? VK_IMAGE_VIEW_TYPE_3D
                                                                                      : VK_IMAGE_VIEW_TYPE_2D,
                                                 .format = format,
                                                 .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}},
                        NULL, &view));
   return view;
}

static VkPipelineShaderStageCreateInfo
stage(VkShaderStageFlagBits bit, const uint32_t *code, size_t size)
{
   VkShaderModule mod;
   VK(vkCreateShaderModule(dev,
                           &(VkShaderModuleCreateInfo){.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
                                                       .codeSize = size,
                                                       .pCode = code},
                           NULL, &mod));
   return (VkPipelineShaderStageCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                                            .stage = bit,
                                            .module = mod,
                                            .pName = "main"};
}
#define STAGE(bit, name) stage(VK_SHADER_STAGE_##bit##_BIT, name, sizeof(name))

static void
bind_compute(VkPipelineShaderStageCreateInfo s)
{
   VkPipeline p;
   VK(vkCreateComputePipelines(dev, VK_NULL_HANDLE, 1,
                               &(VkComputePipelineCreateInfo){.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
                                                              .stage = s,
                                                              .layout = layout},
                               NULL, &p));
   vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, p);
   vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &set, 0, NULL);
}

static void
begin_graphics(bool geometry, bool tessellation)
{
   VkPipelineShaderStageCreateInfo s[5];
   uint32_t n = 0;
   s[n++] = STAGE(VERTEX, quad_vert);
   if (tessellation) {
      s[n++] = STAGE(TESSELLATION_CONTROL, split_tesc);
      s[n++] = STAGE(TESSELLATION_EVALUATION, split_tese);
   }
   if (geometry)
      s[n++] = STAGE(GEOMETRY, expand_geom);
   s[n++] = STAGE(FRAGMENT, flat_frag);

   /* Stride 10 leaves the 8-byte attribute aligned to 2 only, which is what the vertex fetch quirk is about. */
   const VkVertexInputBindingDescription binding = {0, 10, VK_VERTEX_INPUT_RATE_VERTEX};
   const VkVertexInputAttributeDescription attribute = {0, 0, VK_FORMAT_R16G16B16A16_SNORM, 0};
   const VkViewport viewport = {0, 0, SIZE, SIZE, 0, 1};
   const VkRect2D area = {{0, 0}, {SIZE, SIZE}};
   const VkPipelineColorBlendAttachmentState blend = {.colorWriteMask = 0xf};
   VkPipeline p;
   VK(vkCreateGraphicsPipelines(
      dev, VK_NULL_HANDLE, 1,
      &(VkGraphicsPipelineCreateInfo){
         .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
         .stageCount = n,
         .pStages = s,
         .pVertexInputState =
            &(VkPipelineVertexInputStateCreateInfo){
               .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
               .vertexBindingDescriptionCount = 1,
               .pVertexBindingDescriptions = &binding,
               .vertexAttributeDescriptionCount = 1,
               .pVertexAttributeDescriptions = &attribute},
         .pInputAssemblyState =
            &(VkPipelineInputAssemblyStateCreateInfo){
               .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
               .topology = tessellation ? VK_PRIMITIVE_TOPOLOGY_PATCH_LIST : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST},
         .pTessellationState =
            &(VkPipelineTessellationStateCreateInfo){
               .sType = VK_STRUCTURE_TYPE_PIPELINE_TESSELLATION_STATE_CREATE_INFO, .patchControlPoints = 3},
         .pViewportState =
            &(VkPipelineViewportStateCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
                                                 .viewportCount = 1,
                                                 .pViewports = &viewport,
                                                 .scissorCount = 1,
                                                 .pScissors = &area},
         .pRasterizationState =
            &(VkPipelineRasterizationStateCreateInfo){
               .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, .lineWidth = 1},
         .pMultisampleState =
            &(VkPipelineMultisampleStateCreateInfo){
               .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
               .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT},
         .pColorBlendState =
            &(VkPipelineColorBlendStateCreateInfo){.sType =
                                                      VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
                                                   .attachmentCount = 1,
                                                   .pAttachments = &blend},
         .layout = layout,
         .renderPass = pass},
      NULL, &p));

   vkCmdBeginRenderPass(cmd,
                        &(VkRenderPassBeginInfo){.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO,
                                                 .renderPass = pass,
                                                 .framebuffer = fb,
                                                 .renderArea = area,
                                                 .clearValueCount = 1,
                                                 .pClearValues = &(VkClearValue){.color = {.float32 = {0}}}},
                        VK_SUBPASS_CONTENTS_INLINE);
   vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, p);
   vkCmdBindVertexBuffers(cmd, 0, 1, &vertices, &(VkDeviceSize){0});
}

static void
end_graphics(void)
{
   vkCmdEndRenderPass(cmd);
   vkCmdCopyImageToBuffer(cmd, target, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback, 1,
                          &(VkBufferImageCopy){.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                                               .imageExtent = {SIZE, SIZE, 1}});
}

/* Both triangles of the quad cover the whole target, so every pixel has blue and alpha set. */
static bool
check_pixels(void)
{
   for (unsigned i = 0; i < SIZE * SIZE; i++)
      if ((readback_map[i] & 0xffff0000u) != 0xffff0000u)
         return false;
   return true;
}

static bool
check_words(void)
{
   for (unsigned i = 0; i < WORDS; i++)
      if (readback_map[i] != (0xA5000000u | i))
         return false;
   return true;
}

static bool
check_volume(void)
{
   for (unsigned i = 0; i < DEPTH * DEPTH * DEPTH; i++)
      if (readback_map[i] != (0xA5000000u | i))
         return false;
   return true;
}

static void
case_draw(void)
{
   begin_graphics(false, false);
   vkCmdDraw(cmd, 6, 1, 0, 0);
   end_graphics();
}

static void
case_geometry(void)
{
   begin_graphics(true, false);
   vkCmdDraw(cmd, 6, 1, 0, 0);
   end_graphics();
}

static void
case_tessellation(void)
{
   begin_graphics(false, true);
   vkCmdDraw(cmd, 6, 1, 0, 0);
   end_graphics();
}

/* args: two draws at 0, their count (2 of a possible 4) at 128, one dispatch at 192, one predicate at 256. */
static void
case_indirect_draw(void)
{
   begin_graphics(false, false);
   vkCmdDrawIndirect(cmd, args, 0, 2, sizeof(VkDrawIndirectCommand));
   vkCmdDrawIndirectCount(cmd, args, 0, args, 128, 4, sizeof(VkDrawIndirectCommand));
   end_graphics();
}

static void
case_indirect_dispatch(void)
{
   bind_compute(STAGE(COMPUTE, fill_comp));
   vkCmdDispatchIndirect(cmd, args, 192);
}

static void
case_dispatch(void)
{
   bind_compute(STAGE(COMPUTE, fill_comp));
   vkCmdDispatch(cmd, WORDS / 64, 1, 1);
}

static void
case_conditional(void)
{
   PFN_vkCmdBeginConditionalRenderingEXT begin =
      (PFN_vkCmdBeginConditionalRenderingEXT)vkGetDeviceProcAddr(dev, "vkCmdBeginConditionalRenderingEXT");
   PFN_vkCmdEndConditionalRenderingEXT end =
      (PFN_vkCmdEndConditionalRenderingEXT)vkGetDeviceProcAddr(dev, "vkCmdEndConditionalRenderingEXT");
   if (!begin || !end)
      die("VK_EXT_conditional_rendering entry points", 0);
   const VkConditionalRenderingBeginInfoEXT info = {
      .sType = VK_STRUCTURE_TYPE_CONDITIONAL_RENDERING_BEGIN_INFO_EXT, .buffer = args, .offset = 256};
   begin_graphics(false, false);
   begin(cmd, &info);
   vkCmdDraw(cmd, 6, 1, 0, 0);
   vkCmdDrawIndirect(cmd, args, 0, 2, sizeof(VkDrawIndirectCommand));
   end(cmd);
   end_graphics();
}

static void
case_image3d(void)
{
   VkImageMemoryBarrier b = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                             .dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT,
                             .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
                             .newLayout = VK_IMAGE_LAYOUT_GENERAL,
                             .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                             .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                             .image = volume,
                             .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
   vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, NULL, 0,
                        NULL, 1, &b);
   bind_compute(STAGE(COMPUTE, volume_comp));
   vkCmdDispatch(cmd, DEPTH / 4, DEPTH / 4, DEPTH / 4);
   b.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
   b.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
   b.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
   vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL,
                        1, &b);
   vkCmdCopyImageToBuffer(cmd, volume, VK_IMAGE_LAYOUT_GENERAL, readback, 1,
                          &(VkBufferImageCopy){.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
                                               .imageExtent = {DEPTH, DEPTH, DEPTH}});
}

/* What Mesa does with compute shaders of its own that take an address: a fill and a copy, and new metadata for the depth
 * aspect alone. */
static void
case_meta(void)
{
   const VkMemoryBarrier b = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
                              .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
                              .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT};
   vkCmdFillBuffer(cmd, readback, 8, 248, FILL);
   vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &b, 0, NULL, 0, NULL);
   vkCmdCopyBuffer(cmd, readback, readback, 1, &(VkBufferCopy){8, 1024, 248});

   VkImage zs;
   VkMemoryRequirements req;
   VK(vkCreateImage(dev,
                    &(VkImageCreateInfo){.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
                                         .imageType = VK_IMAGE_TYPE_2D,
                                         .format = VK_FORMAT_D32_SFLOAT_S8_UINT,
                                         .extent = {SIZE, SIZE, 1},
                                         .mipLevels = 1,
                                         .arrayLayers = 1,
                                         .samples = VK_SAMPLE_COUNT_1_BIT,
                                         .tiling = VK_IMAGE_TILING_OPTIMAL,
                                         .usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT},
                    NULL, &zs));
   vkGetImageMemoryRequirements(dev, zs, &req);
   VK(vkBindImageMemory(dev, zs, allocate(req, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT), 0));
   vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT, 0, 0, NULL, 0,
                        NULL, 1,
                        &(VkImageMemoryBarrier){.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
                                                .dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                                                .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
                                                .newLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
                                                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                                                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                                                .image = zs,
                                                .subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1}});
}

static bool
check_meta(void)
{
   const uint32_t *w = readback_map;
   for (unsigned i = 0; i < 62; i++) {
      if (w[2 + i] != FILL || w[256 + i] != FILL)
         return false;
   }
   return w[0] == 0 && w[1] == 0 && w[64] == 0;
}

static const struct {
   const char *name;
   void (*record)(void);
   bool (*check)(void);
} cases[] = {
   {"draw", case_draw, check_pixels},
   {"dispatch", case_dispatch, check_words},
   {"indirect-draw", case_indirect_draw, check_pixels},
   {"indirect-dispatch", case_indirect_dispatch, check_words},
   {"geometry", case_geometry, check_pixels},
   {"tessellation", case_tessellation, check_pixels},
   {"conditional", case_conditional, check_pixels},
   {"image3d", case_image3d, check_volume},
   {"meta", case_meta, check_meta},
};

static void
setup(void)
{
   VkInstance instance;
   VK(vkCreateInstance(&(VkInstanceCreateInfo){.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
                                               .pApplicationInfo =
                                                  &(VkApplicationInfo){.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
                                                                       .pApplicationName = "streamprobe",
                                                                       .apiVersion = VK_API_VERSION_1_2}},
                       NULL, &instance));
   uint32_t n = 1;
   const VkResult r = vkEnumeratePhysicalDevices(instance, &n, &pdev);
   if ((r != VK_SUCCESS && r != VK_INCOMPLETE) || n == 0)
      die("vkEnumeratePhysicalDevices", r);

   VkPhysicalDeviceConditionalRenderingFeaturesEXT cond = {
      .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_CONDITIONAL_RENDERING_FEATURES_EXT};
   VkPhysicalDeviceVulkan12Features have12 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES,
                                              .pNext = &cond};
   VkPhysicalDeviceFeatures2 have = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &have12};
   vkGetPhysicalDeviceFeatures2(pdev, &have);
   if (!have.features.geometryShader || !have.features.tessellationShader || !have.features.multiDrawIndirect ||
       !have12.drawIndirectCount || !cond.conditionalRendering)
      die("a required feature is not exposed", 0);

   cond.inheritedConditionalRendering = VK_FALSE;
   VkPhysicalDeviceVulkan12Features want12 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES,
                                              .pNext = &cond,
                                              .drawIndirectCount = VK_TRUE,
                                              .separateDepthStencilLayouts = VK_TRUE};
   const char *const ext = VK_EXT_CONDITIONAL_RENDERING_EXTENSION_NAME;
   VK(vkCreateDevice(pdev,
                     &(VkDeviceCreateInfo){
                        .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
                        .pNext = &want12,
                        .queueCreateInfoCount = 1,
                        .pQueueCreateInfos = &(VkDeviceQueueCreateInfo){.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
                                                                        .queueCount = 1,
                                                                        .pQueuePriorities = &(float){1.0f}},
                        .enabledExtensionCount = 1,
                        .ppEnabledExtensionNames = &ext,
                        .pEnabledFeatures = &(VkPhysicalDeviceFeatures){.geometryShader = VK_TRUE,
                                                                        .tessellationShader = VK_TRUE,
                                                                        .multiDrawIndirect = VK_TRUE}},
                     NULL, &dev));
   vkGetDeviceQueue(dev, 0, 0, &queue);

   void *map;
   vertices = make_buffer(60, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, &map);
   static const int8_t corner[6][2] = {{-1, -1}, {1, -1}, {-1, 1}, {1, -1}, {1, 1}, {-1, 1}};
   for (unsigned i = 0; i < 6; i++) {
      const int16_t v[4] = {corner[i][0] * 32767, corner[i][1] * 32767, 0, 32767};
      memcpy((char *)map + i * 10, v, sizeof(v));
   }

   args = make_buffer(512, VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_CONDITIONAL_RENDERING_BIT_EXT, &map);
   memcpy(map, (VkDrawIndirectCommand[2]){{3, 1, 0, 0}, {3, 1, 3, 0}}, 2 * sizeof(VkDrawIndirectCommand));
   ((uint32_t *)map)[128 / 4] = 2;
   memcpy((char *)map + 192, &(VkDispatchIndirectCommand){WORDS / 64, 1, 1}, sizeof(VkDispatchIndirectCommand));
   ((uint32_t *)map)[256 / 4] = 1;

   readback = make_buffer(RB_BYTES, VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT |
                                     VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, &map);
   readback_map = map;

   const VkImageView view = make_image(VK_IMAGE_TYPE_2D, VK_FORMAT_R8G8B8A8_UNORM, (VkExtent3D){SIZE, SIZE, 1},
                                       VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, &target);
   const VkImageView view3d = make_image(VK_IMAGE_TYPE_3D, VK_FORMAT_R32_UINT, (VkExtent3D){DEPTH, DEPTH, DEPTH},
                                         VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, &volume);

   const VkAttachmentReference ref = {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
   VK(vkCreateRenderPass(
      dev,
      &(VkRenderPassCreateInfo){
         .sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO,
         .attachmentCount = 1,
         .pAttachments = &(VkAttachmentDescription){.format = VK_FORMAT_R8G8B8A8_UNORM,
                                                    .samples = VK_SAMPLE_COUNT_1_BIT,
                                                    .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
                                                    .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
                                                    .finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL},
         .subpassCount = 1,
         .pSubpasses = &(VkSubpassDescription){.colorAttachmentCount = 1, .pColorAttachments = &ref},
         .dependencyCount = 1,
         .pDependencies = &(VkSubpassDependency){0, VK_SUBPASS_EXTERNAL, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                                                 VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
                                                 VK_ACCESS_TRANSFER_READ_BIT, 0}},
      NULL, &pass));
   VK(vkCreateFramebuffer(dev,
                          &(VkFramebufferCreateInfo){.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO,
                                                     .renderPass = pass,
                                                     .attachmentCount = 1,
                                                     .pAttachments = &view,
                                                     .width = SIZE,
                                                     .height = SIZE,
                                                     .layers = 1},
                          NULL, &fb));

   VkDescriptorSetLayout dsl;
   VkDescriptorPool dpool;
   const VkDescriptorSetLayoutBinding bindings[2] = {
      {0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
      {1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL}};
   const VkDescriptorPoolSize sizes[2] = {{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1}};
   VK(vkCreateDescriptorSetLayout(
      dev,
      &(VkDescriptorSetLayoutCreateInfo){
         .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 2, .pBindings = bindings},
      NULL, &dsl));
   VK(vkCreatePipelineLayout(dev,
                             &(VkPipelineLayoutCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
                                                           .setLayoutCount = 1,
                                                           .pSetLayouts = &dsl},
                             NULL, &layout));
   VK(vkCreateDescriptorPool(dev,
                             &(VkDescriptorPoolCreateInfo){.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
                                                           .maxSets = 1,
                                                           .poolSizeCount = 2,
                                                           .pPoolSizes = sizes},
                             NULL, &dpool));
   VK(vkAllocateDescriptorSets(dev,
                               &(VkDescriptorSetAllocateInfo){.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
                                                              .descriptorPool = dpool,
                                                              .descriptorSetCount = 1,
                                                              .pSetLayouts = &dsl},
                               &set));
   const VkWriteDescriptorSet writes[2] = {
      {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
       .dstSet = set,
       .dstBinding = 0,
       .descriptorCount = 1,
       .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
       .pBufferInfo = &(VkDescriptorBufferInfo){readback, 0, VK_WHOLE_SIZE}},
      {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
       .dstSet = set,
       .dstBinding = 1,
       .descriptorCount = 1,
       .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
       .pImageInfo = &(VkDescriptorImageInfo){.imageView = view3d, .imageLayout = VK_IMAGE_LAYOUT_GENERAL}}};
   vkUpdateDescriptorSets(dev, 2, writes, 0, NULL);

   VkCommandPool pool;
   VK(vkCreateCommandPool(dev, &(VkCommandPoolCreateInfo){.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO}, NULL,
                          &pool));
   VK(vkAllocateCommandBuffers(dev,
                               &(VkCommandBufferAllocateInfo){.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
                                                              .commandPool = pool,
                                                              .commandBufferCount = 1},
                               &cmd));
}

int
main(int argc, char **argv)
{
   const bool verify = argc > 2 && !strcmp(argv[2], "--verify");
   unsigned c = 0;
   while (c < sizeof(cases) / sizeof(cases[0]) && (argc < 2 || strcmp(argv[1], cases[c].name)))
      c++;
   if (c == sizeof(cases) / sizeof(cases[0]) || argc > 3 || (argc == 3 && !verify)) {
      printf("usage: streamprobe <case> [--verify], where case is one of:");
      for (c = 0; c < sizeof(cases) / sizeof(cases[0]); c++)
         printf(" %s", cases[c].name);
      printf("\n");
      return 2;
   }

   setup();
   VK(vkBeginCommandBuffer(cmd, &(VkCommandBufferBeginInfo){.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO}));
   cases[c].record();
   vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                        VK_PIPELINE_STAGE_HOST_BIT, 0, 1,
                        &(VkMemoryBarrier){.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
                                           .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT,
                                           .dstAccessMask = VK_ACCESS_HOST_READ_BIT},
                        0, NULL, 0, NULL);
   VK(vkEndCommandBuffer(cmd));

   VkFence fence;
   VK(vkCreateFence(dev, &(VkFenceCreateInfo){.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO}, NULL, &fence));
   VK(vkQueueSubmit(queue, 1,
                    &(VkSubmitInfo){.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
                                    .commandBufferCount = 1,
                                    .pCommandBuffers = &cmd},
                    fence));
   VK(vkWaitForFences(dev, 1, &fence, VK_TRUE, 5000000000ull));

   if (verify && !cases[c].check())
      die("the GPU wrote something else than expected", 0);
   printf("streamprobe: %s done, %s\n", cases[c].name, verify ? "result verified" : "result not checked");
   return 0;
}
