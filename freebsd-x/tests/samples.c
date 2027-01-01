/* Tries vkCmdResolveImage and vkCmdCopyImage between multisampled images on the card (Vulkan 1.0), with 2, 4 and 8
 * samples. Every sample of every pixel of the source is another colour (a draw for each sample,
 * with a sample mask); the destination is cleared, a part of the source is copied to another place
 * in it, and each of its samples is then drawn to a plain image by texelFetch, and read. The same
 * part of the source is also resolved, to that place in the second layer of the second level of an
 * image, whose first layer must stay as it was.
 *   cc -o samples samples.c -I/usr/local/include -L/usr/local/lib -lvulkan
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <vulkan/vulkan.h>
#include "samples_vert.h"
#include "samples_write_frag.h"
#include "samples_read_frag.h"

#define MUST(call) do { VkResult r_ = (call); if (r_ != VK_SUCCESS) { printf("FAIL  %s = %d\n", #call, r_); return 2; } } while (0)
enum { W = 24, H = 20, SX = 3, SY = 1, DX = 9, DY = 6, CW = 11, CH = 10, CLEAR = 200 };
#define FORMAT VK_FORMAT_R8G8B8A8_UNORM

static VkPhysicalDevice physical;
static VkDevice device;

static uint32_t memory_type(uint32_t bits, VkMemoryPropertyFlags want)
{
   VkPhysicalDeviceMemoryProperties m;
   vkGetPhysicalDeviceMemoryProperties(physical, &m);
   for (uint32_t i = 0; i < m.memoryTypeCount; ++i)
      if ((bits & (1u << i)) && (m.memoryTypes[i].propertyFlags & want) == want) return i;
   return 0;
}

struct image { VkImage image; VkImageView view; };

static int make_image(struct image * out, VkSampleCountFlagBits samples)
{
   VkImageCreateInfo const ici = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = FORMAT, .extent = {W, H, 1}, .mipLevels = 1, .arrayLayers = 1, .samples = samples, .tiling = VK_IMAGE_TILING_OPTIMAL,
      .usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT};
   MUST(vkCreateImage(device, &ici, NULL, &out->image));
   VkMemoryRequirements req;
   vkGetImageMemoryRequirements(device, out->image, &req);
   VkMemoryAllocateInfo const mai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = req.size, .memoryTypeIndex = memory_type(req.memoryTypeBits, 0)};
   VkDeviceMemory memory;
   MUST(vkAllocateMemory(device, &mai, NULL, &memory));
   MUST(vkBindImageMemory(device, out->image, memory, 0));
   VkImageViewCreateInfo const vci = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = out->image, .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = FORMAT, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
   MUST(vkCreateImageView(device, &vci, NULL, &out->view));
   return 0;
}

static int make_pass(VkRenderPass * out, VkSampleCountFlagBits samples, VkAttachmentLoadOp load)
{
   VkAttachmentDescription const a = {.format = FORMAT, .samples = samples, .loadOp = load, .storeOp = VK_ATTACHMENT_STORE_OP_STORE, .initialLayout = VK_IMAGE_LAYOUT_GENERAL, .finalLayout = VK_IMAGE_LAYOUT_GENERAL};
   VkAttachmentReference const ref = {0, VK_IMAGE_LAYOUT_GENERAL};
   VkSubpassDescription const sub = {.colorAttachmentCount = 1, .pColorAttachments = &ref};
   VkRenderPassCreateInfo const rpci = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, .attachmentCount = 1, .pAttachments = &a, .subpassCount = 1, .pSubpasses = &sub};
   MUST(vkCreateRenderPass(device, &rpci, NULL, out));
   return 0;
}

static int make_framebuffer(VkFramebuffer * out, VkRenderPass pass, VkImageView view)
{
   VkFramebufferCreateInfo const fci = {.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, .renderPass = pass, .attachmentCount = 1, .pAttachments = &view, .width = W, .height = H, .layers = 1};
   MUST(vkCreateFramebuffer(device, &fci, NULL, out));
   return 0;
}

static int make_module(VkShaderModule * out, uint32_t const * code, size_t size)
{
   VkShaderModuleCreateInfo const smci = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = size, .pCode = code};
   MUST(vkCreateShaderModule(device, &smci, NULL, out));
   return 0;
}

static int make_pipeline(VkPipeline * out, VkPipelineLayout layout, VkRenderPass pass, VkShaderModule vert, VkShaderModule frag, VkSampleCountFlagBits samples, VkSampleMask mask)
{
   VkPipelineShaderStageCreateInfo const stages[2] = {
      {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = vert, .pName = "main"},
      {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = frag, .pName = "main"}};
   VkPipelineVertexInputStateCreateInfo const vi = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
   VkPipelineInputAssemblyStateCreateInfo const ia = {.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
   VkViewport const port = {0, 0, W, H, 0, 1};
   VkRect2D const scissor = {{0, 0}, {W, H}};
   VkPipelineViewportStateCreateInfo const vp = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, .viewportCount = 1, .pViewports = &port, .scissorCount = 1, .pScissors = &scissor};
   VkPipelineRasterizationStateCreateInfo const rs = {.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, .polygonMode = VK_POLYGON_MODE_FILL, .cullMode = VK_CULL_MODE_NONE, .lineWidth = 1};
   VkPipelineMultisampleStateCreateInfo const ms = {.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, .rasterizationSamples = samples, .pSampleMask = &mask};
   VkPipelineColorBlendAttachmentState const ba = {.colorWriteMask = 0xf};
   VkPipelineColorBlendStateCreateInfo const cb = {.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, .attachmentCount = 1, .pAttachments = &ba};
   VkGraphicsPipelineCreateInfo const gp = {.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .stageCount = 2, .pStages = stages, .pVertexInputState = &vi, .pInputAssemblyState = &ia, .pViewportState = &vp, .pRasterizationState = &rs, .pMultisampleState = &ms, .pColorBlendState = &cb, .layout = layout, .renderPass = pass};
   MUST(vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &gp, NULL, out));
   return 0;
}

static void wait_for_all(VkCommandBuffer cb)
{
   VkMemoryBarrier const b = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT, .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT};
   vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &b, 0, NULL, 0, NULL);
}

int main(void)
{
   VkApplicationInfo const app = {.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_0};
   VkInstanceCreateInfo const ici = {.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app};
   VkInstance instance;
   MUST(vkCreateInstance(&ici, NULL, &instance));
   uint32_t n = 1;
   VkResult const found = vkEnumeratePhysicalDevices(instance, &n, &physical);
   if ((found != VK_SUCCESS && found != VK_INCOMPLETE) || n == 0) { printf("FAIL  no device\n"); return 2; }
   VkPhysicalDeviceProperties props;
   vkGetPhysicalDeviceProperties(physical, &props);
   printf("device: %s\n", props.deviceName);
   if (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU && getenv("TRY_ON_CPU") == NULL) { printf("FAIL  that is not the card\n"); return 2; }
   float const priority = 1.0f;
   VkDeviceQueueCreateInfo const qci = {.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueCount = 1, .pQueuePriorities = &priority};
   VkDeviceCreateInfo const dci = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qci};
   MUST(vkCreateDevice(physical, &dci, NULL, &device));
   VkQueue queue;
   vkGetDeviceQueue(device, 0, 0, &queue);

   VkDeviceSize const size = 4 * W * H * (8 + 2);   /* the samples; the two layers resolved to */
   VkBufferCreateInfo const bci = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = size, .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT};
   VkBuffer buffer;
   MUST(vkCreateBuffer(device, &bci, NULL, &buffer));
   VkMemoryRequirements req;
   vkGetBufferMemoryRequirements(device, buffer, &req);
   VkMemoryAllocateInfo const mai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = req.size, .memoryTypeIndex = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)};
   VkDeviceMemory memory;
   MUST(vkAllocateMemory(device, &mai, NULL, &memory));
   MUST(vkBindBufferMemory(device, buffer, memory, 0));
   uint8_t (*bytes)[H][W][4];
   MUST(vkMapMemory(device, memory, 0, size, 0, (void **)&bytes));

   VkShaderModule vert, write, read;
   if (make_module(&vert, samples_vert, sizeof(samples_vert)) || make_module(&write, samples_write_frag, sizeof(samples_write_frag)) || make_module(&read, samples_read_frag, sizeof(samples_read_frag))) return 2;
   VkDescriptorSetLayoutBinding const bind = {.binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT};
   VkDescriptorSetLayoutCreateInfo const slci = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 1, .pBindings = &bind};
   VkDescriptorSetLayout set_layout;
   MUST(vkCreateDescriptorSetLayout(device, &slci, NULL, &set_layout));
   VkPushConstantRange const push = {VK_SHADER_STAGE_FRAGMENT_BIT, 0, 4};
   VkPipelineLayoutCreateInfo const plci = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &set_layout, .pushConstantRangeCount = 1, .pPushConstantRanges = &push};
   VkPipelineLayout layout;
   MUST(vkCreatePipelineLayout(device, &plci, NULL, &layout));
   VkDescriptorPoolSize const ps = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 3};
   VkDescriptorPoolCreateInfo const dpci = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 3, .poolSizeCount = 1, .pPoolSizes = &ps};
   VkDescriptorPool pool;
   MUST(vkCreateDescriptorPool(device, &dpci, NULL, &pool));
   VkSamplerCreateInfo const sci = {.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
   VkSampler sampler;
   MUST(vkCreateSampler(device, &sci, NULL, &sampler));
   VkCommandPoolCreateInfo const cpci = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
   VkCommandPool commands;
   MUST(vkCreateCommandPool(device, &cpci, NULL, &commands));

   VkRenderPass plain_pass;
   if (make_pass(&plain_pass, VK_SAMPLE_COUNT_1_BIT, VK_ATTACHMENT_LOAD_OP_DONT_CARE)) return 2;
   VkPipeline reader;
   if (make_pipeline(&reader, layout, plain_pass, vert, read, VK_SAMPLE_COUNT_1_BIT, ~0u)) return 2;
   VkImageSubresourceLayers const layers = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
   VkImageSubresourceRange const range = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
   int failed = 0;
   for (uint32_t samples = 2; samples <= 8; samples *= 2) {
      if (!(props.limits.framebufferColorSampleCounts & props.limits.sampledImageColorSampleCounts & samples)) { printf("      %u samples aren't offered\n", samples); continue; }
      for (uint32_t i = 0; i < size; ++i) ((uint8_t *)bytes)[i] = 7;
      struct image src, dst, plain[8];
      if (make_image(&src, samples) || make_image(&dst, samples)) return 2;
      VkImageCreateInfo const two = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = FORMAT, .extent = {2 * W, 2 * H, 1}, .mipLevels = 2, .arrayLayers = 2, .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL,
         .usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT};
      VkImage resolved;
      MUST(vkCreateImage(device, &two, NULL, &resolved));
      vkGetImageMemoryRequirements(device, resolved, &req);
      VkMemoryAllocateInfo const rai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = req.size, .memoryTypeIndex = memory_type(req.memoryTypeBits, 0)};
      VkDeviceMemory resolved_memory;
      MUST(vkAllocateMemory(device, &rai, NULL, &resolved_memory));
      MUST(vkBindImageMemory(device, resolved, resolved_memory, 0));
      VkRenderPass pass;
      VkFramebuffer fb, plain_fb[8];
      VkPipeline writer[8];
      if (make_pass(&pass, samples, VK_ATTACHMENT_LOAD_OP_LOAD) || make_framebuffer(&fb, pass, src.view)) return 2;
      for (uint32_t s = 0; s < samples; ++s)
         if (make_image(&plain[s], VK_SAMPLE_COUNT_1_BIT) || make_framebuffer(&plain_fb[s], plain_pass, plain[s].view) || make_pipeline(&writer[s], layout, pass, vert, write, samples, 1u << s)) return 2;
      VkDescriptorSetAllocateInfo const dsai = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = pool, .descriptorSetCount = 1, .pSetLayouts = &set_layout};
      VkDescriptorSet set;
      MUST(vkAllocateDescriptorSets(device, &dsai, &set));
      VkDescriptorImageInfo const dii = {sampler, dst.view, VK_IMAGE_LAYOUT_GENERAL};
      VkWriteDescriptorSet const w = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &dii};
      vkUpdateDescriptorSets(device, 1, &w, 0, NULL);

      VkCommandBufferAllocateInfo const cbai = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = commands, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1};
      VkCommandBuffer cb;
      MUST(vkAllocateCommandBuffers(device, &cbai, &cb));
      VkCommandBufferBeginInfo const begin = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
      MUST(vkBeginCommandBuffer(cb, &begin));
      VkImageSubresourceRange const both = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 2, 0, 2};
      for (uint32_t i = 0; i < 3 + samples; ++i) {
         VkImageMemoryBarrier const to = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT, .newLayout = VK_IMAGE_LAYOUT_GENERAL, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = i == 2 + samples ? resolved : i == 0 ? src.image : i == 1 ? dst.image : plain[i - 2].image, .subresourceRange = i == 2 + samples ? both : range};
         vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0, NULL, 1, &to);
      }
      VkClearColorValue const grey = {.float32 = {CLEAR / 255.0f, CLEAR / 255.0f, CLEAR / 255.0f, 1}};
      vkCmdClearColorImage(cb, src.image, VK_IMAGE_LAYOUT_GENERAL, &grey, 1, &range);
      vkCmdClearColorImage(cb, dst.image, VK_IMAGE_LAYOUT_GENERAL, &grey, 1, &range);
      vkCmdClearColorImage(cb, resolved, VK_IMAGE_LAYOUT_GENERAL, &grey, 1, &both);
      wait_for_all(cb);
      VkRenderPassBeginInfo rbi = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, .renderPass = pass, .framebuffer = fb, .renderArea = {{0, 0}, {W, H}}};
      vkCmdBeginRenderPass(cb, &rbi, VK_SUBPASS_CONTENTS_INLINE);
      for (int32_t s = 0; s < (int32_t)samples; ++s) {
         vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, writer[s]);
         vkCmdPushConstants(cb, layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, 4, &s);
         vkCmdDraw(cb, 3, 1, 0, 0);
      }
      vkCmdEndRenderPass(cb);
      wait_for_all(cb);
      VkImageCopy const copy = {.srcSubresource = layers, .srcOffset = {SX, SY, 0}, .dstSubresource = layers, .dstOffset = {DX, DY, 0}, .extent = {CW, CH, 1}};
      vkCmdCopyImage(cb, src.image, VK_IMAGE_LAYOUT_GENERAL, dst.image, VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
      VkImageResolve const resolve = {.srcSubresource = layers, .srcOffset = {SX, SY, 0}, .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 1, 1, 1}, .dstOffset = {DX, DY, 0}, .extent = {CW, CH, 1}};
      vkCmdResolveImage(cb, src.image, VK_IMAGE_LAYOUT_GENERAL, resolved, VK_IMAGE_LAYOUT_GENERAL, 1, &resolve);
      wait_for_all(cb);
      for (int32_t s = 0; s < (int32_t)samples; ++s) {
         rbi.renderPass = plain_pass;
         rbi.framebuffer = plain_fb[s];
         vkCmdBeginRenderPass(cb, &rbi, VK_SUBPASS_CONTENTS_INLINE);
         vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, reader);
         vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &set, 0, NULL);
         vkCmdPushConstants(cb, layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, 4, &s);
         vkCmdDraw(cb, 3, 1, 0, 0);
         vkCmdEndRenderPass(cb);
      }
      wait_for_all(cb);
      for (uint32_t s = 0; s < samples; ++s) {
         VkBufferImageCopy const out = {.bufferOffset = 4 * W * H * s, .imageSubresource = layers, .imageExtent = {W, H, 1}};
         vkCmdCopyImageToBuffer(cb, plain[s].image, VK_IMAGE_LAYOUT_GENERAL, buffer, 1, &out);
      }
      VkBufferImageCopy const out = {.bufferOffset = 4 * W * H * 8, .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 1, 0, 2}, .imageExtent = {W, H, 1}};
      vkCmdCopyImageToBuffer(cb, resolved, VK_IMAGE_LAYOUT_GENERAL, buffer, 1, &out);
      wait_for_all(cb);
      MUST(vkEndCommandBuffer(cb));
      VkFenceCreateInfo const fci = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
      VkFence fence;
      MUST(vkCreateFence(device, &fci, NULL, &fence));
      VkSubmitInfo const si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cb};
      MUST(vkQueueSubmit(queue, 1, &si, fence));
      VkResult const done = vkWaitForFences(device, 1, &fence, VK_TRUE, 10000000000ull);
      if (done != VK_SUCCESS) { printf("FAIL  %u samples: it isn't finished after 10 s (%d)\n", samples, done); return 2; }
      int wrong = 0;
      for (int s = 0; s < (int)samples; ++s)
         for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
               int const in = x >= DX && x < DX + CW && y >= DY && y < DY + CH;
               int const want[3] = {in ? x - DX + SX : CLEAR, in ? y - DY + SY : CLEAR, in ? s + 1 : CLEAR};
               uint8_t const * got = bytes[s][y][x];
               if (got[0] != want[0] || got[1] != want[1] || got[2] != want[2]) {
                  if (++wrong <= 6) printf("      sample %d at %d,%d: %d %d %d, not %d %d %d\n", s, x, y, got[0], got[1], got[2], want[0], want[1], want[2]);
               }
            }
      printf("%s  %u samples: %d of %d wrong\n", wrong ? "FAIL" : "ok  ", samples, wrong, (int)samples * W * H);
      failed += wrong != 0;
      wrong = 0;
      for (int layer = 0; layer < 2; ++layer)
         for (int y = 0; y < H; ++y)
            for (int x = 0; x < W; ++x) {
               int const in = layer == 1 && x >= DX && x < DX + CW && y >= DY && y < DY + CH;
               /* The average of the samples' 1 to `samples` ends in a half: either way it's rounded will do. */
               int const want[3] = {in ? x - DX + SX : CLEAR, in ? y - DY + SY : CLEAR, in ? (int)samples / 2 : CLEAR};
               uint8_t const * got = bytes[8 + layer][y][x];
               if (got[0] != want[0] || got[1] != want[1] || (got[2] != want[2] && !(in && got[2] == want[2] + 1))) {
                  if (++wrong <= 6) printf("      resolved, layer %d at %d,%d: %d %d %d, not %d %d %d\n", layer, x, y, got[0], got[1], got[2], want[0], want[1], want[2]);
               }
            }
      printf("%s  %u samples, resolved: %d of %d wrong\n", wrong ? "FAIL" : "ok  ", samples, wrong, 2 * W * H);
      failed += wrong != 0;
   }
   printf(failed ? "FAILED\n" : "PASSED\n");
   return failed != 0;
}
