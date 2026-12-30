/*
 * Copyright 2026 Mikołaj Mikołajczyk
 *
 * SPDX-License-Identifier: MIT
 */

#include "nir/radv_meta_nir.h"
#include "radv_entrypoints.h"
#include "radv_meta.h"
#include "radv_queue.h"
#include "vk_common_entrypoints.h"
#include "vk_shader_module.h"

static VkResult
get_ordered_id_pipeline(struct radv_device *device, VkPipeline *pipeline_out, VkPipelineLayout *layout_out)
{
   enum radv_meta_object_key_type key = RADV_META_OBJECT_KEY_STREAMOUT_ORDERED_ID;
   VkResult result;

   const VkPushConstantRange pc_range = {
      .stageFlags = VK_SHADER_STAGE_VERTEX_BIT,
      .size = 8,
   };

   result = vk_meta_get_pipeline_layout(&device->vk, &device->meta_state.device, NULL, &pc_range, &key, sizeof(key),
                                        layout_out);
   if (result != VK_SUCCESS)
      return result;

   nir_shader *vs_module = radv_meta_nir_build_streamout_ordered_id_vs();

   const VkGraphicsPipelineCreateInfo pipeline_create_info = {
      .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
      .stageCount = 1,
      .pStages =
         &(VkPipelineShaderStageCreateInfo){
            .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
            .stage = VK_SHADER_STAGE_VERTEX_BIT,
            .module = vk_shader_module_handle_from_nir(vs_module),
            .pName = "main",
         },
      .pVertexInputState =
         &(VkPipelineVertexInputStateCreateInfo){
            .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
         },
      .pInputAssemblyState =
         &(VkPipelineInputAssemblyStateCreateInfo){
            .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
            .topology = VK_PRIMITIVE_TOPOLOGY_POINT_LIST,
         },
      .pRasterizationState =
         &(VkPipelineRasterizationStateCreateInfo){
            .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
            .rasterizerDiscardEnable = true,
            .polygonMode = VK_POLYGON_MODE_FILL,
            .cullMode = VK_CULL_MODE_NONE,
            .lineWidth = 1.0f,
         },
      .layout = *layout_out,
   };

   const struct vk_meta_rendering_info render = {0};

   result = vk_meta_create_graphics_pipeline(&device->vk, &device->meta_state.device, &pipeline_create_info, &render,
                                             &key, sizeof(key), pipeline_out);

   ralloc_free(vs_module);
   return result;
}

static VkResult
record_ordered_id_draw(struct radv_device *device, VkCommandBuffer cmd_buffer)
{
   const struct radv_physical_device *pdev = radv_device_physical(device);
   VkPipelineLayout layout;
   VkPipeline pipeline;
   VkResult result;

   result = get_ordered_id_pipeline(device, &pipeline, &layout);
   if (result != VK_SUCCESS)
      return result;

   const VkCommandBufferBeginInfo begin_info = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
      .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
   };

   result = radv_BeginCommandBuffer(cmd_buffer, &begin_info);
   if (result != VK_SUCCESS)
      return result;

   /* Another device of this process can have streamout in flight, and its workgroups must take their turns first. */
   const VkMemoryBarrier2 barrier = {
      .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
      .srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
      .srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT,
      .dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
      .dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT,
   };
   const VkDependencyInfo dep_info = {
      .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
      .memoryBarrierCount = 1,
      .pMemoryBarriers = &barrier,
   };
   radv_CmdPipelineBarrier2(cmd_buffer, &dep_info);

   const VkRenderingInfo rendering_info = {
      .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
      .renderArea.extent = {1, 1},
      .layerCount = 1,
   };
   radv_CmdBeginRendering(cmd_buffer, &rendering_info);

   radv_CmdBindPipeline(cmd_buffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);

   const VkPushConstantsInfo pc_info = {
      .sType = VK_STRUCTURE_TYPE_PUSH_CONSTANTS_INFO,
      .layout = layout,
      .stageFlags = VK_SHADER_STAGE_VERTEX_BIT,
      .size = sizeof(pdev->info.ngg_streamout_state_va),
      .pValues = &pdev->info.ngg_streamout_state_va,
   };
   radv_CmdPushConstants2(cmd_buffer, &pc_info);

   radv_CmdDraw(cmd_buffer, 1, 1, 0, 0);

   radv_CmdEndRendering2KHR(cmd_buffer, NULL);

   return radv_EndCommandBuffer(cmd_buffer);
}

/* The hardware numbers the workgroups of NGG streamout, and this sequence goes on from one process to the next. So
 * one draw has to tell the streamout state where the sequence is, before the first workgroup waits for its turn.
 */
VkResult
radv_device_init_ngg_streamout(struct radv_device *device)
{
   VkDevice _device = radv_device_to_handle(device);
   VkCommandBuffer cmd_buffer;
   VkCommandPool pool;
   VkResult result;

   struct radv_queue *queue = NULL;
   for (uint32_t i = 0; i < device->queue_count && !queue; i++) {
      if (device->queues[i].state.qf == RADV_QUEUE_GENERAL)
         queue = &device->queues[i];
   }

   if (!queue)
      return VK_SUCCESS;

   const VkCommandPoolCreateInfo pool_info = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
      .queueFamilyIndex = queue->vk.queue_family_index,
   };

   result = vk_common_CreateCommandPool(_device, &pool_info, NULL, &pool);
   if (result != VK_SUCCESS)
      return result;

   const VkCommandBufferAllocateInfo alloc_info = {
      .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
      .commandPool = pool,
      .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
      .commandBufferCount = 1,
   };

   result = vk_common_AllocateCommandBuffers(_device, &alloc_info, &cmd_buffer);
   if (result == VK_SUCCESS)
      result = record_ordered_id_draw(device, cmd_buffer);

   if (result == VK_SUCCESS) {
      const VkSubmitInfo submit_info = {
         .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
         .commandBufferCount = 1,
         .pCommandBuffers = &cmd_buffer,
      };

      result = vk_common_QueueSubmit(radv_queue_to_handle(queue), 1, &submit_info, VK_NULL_HANDLE);
   }

   if (result == VK_SUCCESS)
      result = vk_common_QueueWaitIdle(radv_queue_to_handle(queue));

   vk_common_DestroyCommandPool(_device, pool, NULL);
   return result;
}
