/* Tries points and lines of other sizes than 1, gl_PointCoord, clip and cull distances, and indirect
 * draws (several of one command if that is offered), on the card (Vulkan 1.0).
 *   cc -o shapes shapes.c -I/usr/local/include -L/usr/local/lib -lvulkan -lm
 */
#include <math.h>
#include <string.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <vulkan/vulkan.h>
#include "shapes_points_vert.h"
#include "shapes_points_frag.h"
#include "shapes_clip_vert.h"
#include "shapes_clip_frag.h"

#define MUST(call) do { VkResult r_ = (call); if (r_ != VK_SUCCESS) { printf("FAIL  %s = %d\n", #call, r_); return 2; } } while (0)
enum { W = 32, H = 32 };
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

static int make_pipeline(VkPipeline * out, VkPipelineLayout layout, VkRenderPass pass, VkShaderModule vert, VkShaderModule frag, VkPrimitiveTopology topology, float line)
{
   VkPipelineShaderStageCreateInfo const stages[2] = {
      {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = vert, .pName = "main"},
      {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = frag, .pName = "main"}};
   VkPipelineVertexInputStateCreateInfo const vi = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
   VkPipelineInputAssemblyStateCreateInfo const ia = {.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, .topology = topology};
   VkViewport const port = {0, 0, W, H, 0, 1};
   VkRect2D const scissor = {{0, 0}, {W, H}};
   VkPipelineViewportStateCreateInfo const vp = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, .viewportCount = 1, .pViewports = &port, .scissorCount = 1, .pScissors = &scissor};
   VkPipelineRasterizationStateCreateInfo const rs = {.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, .polygonMode = VK_POLYGON_MODE_FILL, .cullMode = VK_CULL_MODE_NONE, .lineWidth = line};
   VkPipelineMultisampleStateCreateInfo const ms = {.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT};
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
   VkPhysicalDeviceFeatures has;
   vkGetPhysicalDeviceFeatures(physical, &has);
   if (!has.largePoints || !has.wideLines || !has.shaderClipDistance || !has.shaderCullDistance) { printf("FAIL  not offered\n"); return 2; }
   VkPhysicalDeviceFeatures const features = {.largePoints = 1, .wideLines = 1, .shaderClipDistance = 1, .shaderCullDistance = 1, .multiDrawIndirect = has.multiDrawIndirect};
   VkDeviceCreateInfo const dci = {.pEnabledFeatures = &features, .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qci};
   MUST(vkCreateDevice(physical, &dci, NULL, &device));
   VkQueue queue;
   vkGetDeviceQueue(device, 0, 0, &queue);

   VkDeviceSize const size = 4 * W * H * 8 + 256;
   VkBufferCreateInfo const bci = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = size, .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT};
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

   VkShaderModule points_vert, points_frag, clip_vert, clip_frag;
   if (make_module(&points_vert, shapes_points_vert, sizeof(shapes_points_vert)) || make_module(&points_frag, shapes_points_frag, sizeof(shapes_points_frag)) || make_module(&clip_vert, shapes_clip_vert, sizeof(shapes_clip_vert)) || make_module(&clip_frag, shapes_clip_frag, sizeof(shapes_clip_frag))) return 2;
   struct { int32_t kind; float size; } const pushes[8] = {{0, 1}, {0, 2}, {0, 7}, {0, 12}, {1, 1}, {1, 6}, {2, 6}, {3, 0}};
   static char const * const names[8] = {"points of 1", "points of 2, drawn indirectly", "points of 7", "points of 12, drawn indirectly", "a line of 1", "a level line of 6", "an upright line of 6", "clip and cull distances"};
   VkPushConstantRange const push = {VK_SHADER_STAGE_VERTEX_BIT, 0, 8};
   VkPipelineLayoutCreateInfo const plci = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .pushConstantRangeCount = 1, .pPushConstantRanges = &push};
   VkPipelineLayout layout;
   MUST(vkCreatePipelineLayout(device, &plci, NULL, &layout));
   VkRenderPass pass;
   if (make_pass(&pass, VK_SAMPLE_COUNT_1_BIT, VK_ATTACHMENT_LOAD_OP_CLEAR)) return 2;
   memset(bytes, 7, size);
   /* A point for each draw, 20 bytes apart. */
   uint32_t * const draws = (uint32_t *)((uint8_t *)bytes + 4 * W * H * 8);
   for (uint32_t i = 0; i < 4; ++i) { draws[5 * i] = 1; draws[5 * i + 1] = 1; draws[5 * i + 2] = i; draws[5 * i + 3] = 0; }
   VkCommandPoolCreateInfo const cpci = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
   VkCommandPool commands;
   MUST(vkCreateCommandPool(device, &cpci, NULL, &commands));
   VkCommandBufferAllocateInfo const cbai = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = commands, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1};
   VkCommandBuffer cb;
   MUST(vkAllocateCommandBuffers(device, &cbai, &cb));
   VkCommandBufferBeginInfo const begin = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
   MUST(vkBeginCommandBuffer(cb, &begin));
   struct image pictures[8];
   for (int i = 0; i < 8; ++i) {
      VkFramebuffer fb;
      VkPipeline pipeline;
      int const kind = pushes[i].kind;
      if (make_image(&pictures[i], VK_SAMPLE_COUNT_1_BIT) || make_framebuffer(&fb, pass, pictures[i].view) ||
          make_pipeline(&pipeline, layout, pass, kind == 3 ? clip_vert : points_vert, kind == 3 ? clip_frag : points_frag, kind == 0 ? VK_PRIMITIVE_TOPOLOGY_POINT_LIST : kind == 3 ? VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST : VK_PRIMITIVE_TOPOLOGY_LINE_LIST, kind == 1 || kind == 2 ? pushes[i].size : 1)) return 2;
      VkImageMemoryBarrier const to = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT, .newLayout = VK_IMAGE_LAYOUT_GENERAL, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = pictures[i].image, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
      vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0, NULL, 1, &to);
      VkClearValue const white = {.color = {.float32 = {1, 1, 1, 1}}};
      VkRenderPassBeginInfo const rbi = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, .renderPass = pass, .framebuffer = fb, .renderArea = {{0, 0}, {W, H}}, .clearValueCount = 1, .pClearValues = &white};
      vkCmdBeginRenderPass(cb, &rbi, VK_SUBPASS_CONTENTS_INLINE);
      vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
      vkCmdPushConstants(cb, layout, VK_SHADER_STAGE_VERTEX_BIT, 0, 8, &pushes[i]);
      if ((i == 1 || i == 3) && has.multiDrawIndirect) vkCmdDrawIndirect(cb, buffer, 4 * W * H * 8, 4, 20);
      else if (i == 1 || i == 3) for (uint32_t d = 0; d < 4; ++d) vkCmdDrawIndirect(cb, buffer, 4 * W * H * 8 + 20 * d, 1, 20);
      else vkCmdDraw(cb, kind == 0 ? 4 : kind == 3 ? 3 : 2, kind == 3 ? 2 : 1, 0, 0);
      vkCmdEndRenderPass(cb);
   }
   wait_for_all(cb);
   for (uint32_t i = 0; i < 8; ++i) {
      VkBufferImageCopy const out = {.bufferOffset = 4 * W * H * i, .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .imageExtent = {W, H, 1}};
      vkCmdCopyImageToBuffer(cb, pictures[i].image, VK_IMAGE_LAYOUT_GENERAL, buffer, 1, &out);
   }
   wait_for_all(cb);
   MUST(vkEndCommandBuffer(cb));
   VkFenceCreateInfo const fci = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
   VkFence fence;
   MUST(vkCreateFence(device, &fci, NULL, &fence));
   VkSubmitInfo const si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cb};
   MUST(vkQueueSubmit(queue, 1, &si, fence));
   VkResult const done = vkWaitForFences(device, 1, &fence, VK_TRUE, 10000000000ull);
   if (done != VK_SUCCESS) { printf("FAIL  it isn't finished after 10 s (%d)\n", done); return 2; }
   int failed = 0;
   for (int i = 0; i < 8; ++i) {
      int wrong = 0;
      float const half = pushes[i].size / 2;
      for (int y = 0; y < H; ++y)
         for (int x = 0; x < W; ++x) {
            uint8_t const * const got = bytes[i][y][x];
            int const drawn = got[0] != 255 || got[1] != 255 || got[2] != 255;
            float const px = x + 0.5f, py = y + 0.5f;
            int want = -1, colour = 1;   /* -1: either is right */
            if (pushes[i].kind == 0) {
               float const dx = px - (x < 16 ? 8 : 24), dy = py - (y < 16 ? 8 : 24), far = fmaxf(fabsf(dx), fabsf(dy));
               want = far == half ? -1 : far < half;
               if (drawn && want == 1) colour = fabsf(got[0] - 255 * (0.5f + dx / (2 * half))) <= 2 && fabsf(got[1] - 255 * (0.5f + dy / (2 * half))) <= 2;
            } else if (pushes[i].kind == 3) {
               want = x >= 16 && y >= 8;
               if (drawn) colour = got[0] == 0 && got[1] == 255 && got[2] == 0;
            } else {
               float const along = pushes[i].kind == 1 ? px : py, across = fabsf((pushes[i].kind == 1 ? py : px) - 16);
               want = (fabsf(along - 4) <= 1 || fabsf(along - 28) <= 1) && across <= half ? -1 : along > 4 && along < 28 && across < half;
               if (across == half) want = -1;   /* (a width of 1 on the edge between two rows) */
            }
            if (((want >= 0 && drawn != want) || !colour) && ++wrong <= 4) printf("      %s, pixel %d,%d: %d %d %d, %s\n", names[i], x, y, got[0], got[1], got[2], want ? "which should be drawn" : "which shouldn't be drawn");
         }
      printf("%s  %s: %d wrong\n", wrong ? "FAIL" : "ok  ", names[i], wrong);
      failed += wrong != 0;
   }
   printf(failed ? "FAILED\n" : "PASSED\n");
   return failed != 0;
}
