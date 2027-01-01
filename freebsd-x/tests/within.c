/* Tries reading the depth and the stencil as input attachments in the same subpass that draws them,
 * after a barrier within it, twice, for each level of images with both (the small ones are drawn to
 * apart from the image). Then the depth is copied out and looked at too.
 *   cc -o within within.c -I/usr/local/include -L/usr/local/lib -lvulkan
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <vulkan/vulkan.h>
#include <math.h>
#include "within_vert.h"
#include "within_frag.h"

#define MUST(call) do { VkResult r_ = (call); if (r_ != VK_SUCCESS) { printf("FAIL  %s = %d\n", #call, r_); return 2; } } while (0)
enum { W = 64, H = 48, LEVELS = 6, FORMATS = 3 };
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

static int make_view(VkImageView * out, VkImage image, VkFormat format, VkImageAspectFlags aspects, uint32_t level)
{
   VkImageViewCreateInfo const vci = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = image, .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = format, .subresourceRange = {aspects, level, 1, 0, 1}};
   MUST(vkCreateImageView(device, &vci, NULL, out));
   return 0;
}

static int make_image(VkImage * out, VkFormat format, VkImageUsageFlags usage)
{
   VkImageCreateInfo const ici = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = format, .extent = {W, H, 1}, .mipLevels = LEVELS, .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = usage | VK_IMAGE_USAGE_TRANSFER_SRC_BIT};
   MUST(vkCreateImage(device, &ici, NULL, out));
   VkMemoryRequirements req;
   vkGetImageMemoryRequirements(device, *out, &req);
   VkMemoryAllocateInfo const mai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = req.size, .memoryTypeIndex = memory_type(req.memoryTypeBits, 0)};
   VkDeviceMemory memory;
   MUST(vkAllocateMemory(device, &mai, NULL, &memory));
   MUST(vkBindImageMemory(device, *out, memory, 0));
   return 0;
}

static int make_module(VkShaderModule * out, uint32_t const * code, size_t size)
{
   VkShaderModuleCreateInfo const smci = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = size, .pCode = code};
   MUST(vkCreateShaderModule(device, &smci, NULL, out));
   return 0;
}

static int make_pipeline(VkPipeline * out, VkPipelineLayout layout, VkRenderPass pass, VkShaderModule vert, VkShaderModule frag, VkColorComponentFlags mask)
{
   VkPipelineShaderStageCreateInfo const stages[2] = {
      {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = vert, .pName = "main"},
      {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = frag, .pName = "main"}};
   VkPipelineVertexInputStateCreateInfo const vi = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
   VkPipelineInputAssemblyStateCreateInfo const ia = {.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
   /* Without a fragment shader, the one that draws the depth and the stencil. */
   int const draws = frag == VK_NULL_HANDLE;
   VkStencilOpState const replace = {.failOp = VK_STENCIL_OP_REPLACE, .passOp = VK_STENCIL_OP_REPLACE, .depthFailOp = VK_STENCIL_OP_REPLACE, .compareOp = VK_COMPARE_OP_ALWAYS, .compareMask = 0xff, .writeMask = 0xff};
   VkPipelineDepthStencilStateCreateInfo const ds = {.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO, .depthTestEnable = draws, .depthWriteEnable = draws, .depthCompareOp = VK_COMPARE_OP_ALWAYS, .stencilTestEnable = draws, .front = replace, .back = replace};
   VkDynamicState const dynamics[3] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_STENCIL_REFERENCE};
   VkPipelineDynamicStateCreateInfo const dy = {.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, .dynamicStateCount = 3, .pDynamicStates = dynamics};
   VkPipelineViewportStateCreateInfo const vp = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, .viewportCount = 1, .scissorCount = 1};
   VkPipelineRasterizationStateCreateInfo const rs = {.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, .polygonMode = VK_POLYGON_MODE_FILL, .cullMode = VK_CULL_MODE_NONE, .lineWidth = 1};
   VkPipelineMultisampleStateCreateInfo const ms = {.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT};
   VkPipelineColorBlendAttachmentState const ba = {.colorWriteMask = mask};
   VkPipelineColorBlendStateCreateInfo const cb = {.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, .attachmentCount = 1, .pAttachments = &ba};
   VkGraphicsPipelineCreateInfo const gp = {.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .stageCount = draws ? 1 : 2, .pStages = stages, .pVertexInputState = &vi, .pInputAssemblyState = &ia, .pViewportState = &vp, .pRasterizationState = &rs, .pMultisampleState = &ms, .pColorBlendState = &cb, .pDepthStencilState = &ds, .pDynamicState = &dy, .layout = layout, .renderPass = pass};
   MUST(vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &gp, NULL, out));
   return 0;
}

static void wait_for_all(VkCommandBuffer cb)
{
   VkMemoryBarrier const b = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT, .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT};
   vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &b, 0, NULL, 0, NULL);
}

/* All but the draw, so that there can be a barrier between. */
static void prepare(VkCommandBuffer cb, VkPipelineLayout layout, VkPipeline pipeline, VkRect2D where, float depth, float scale, uint32_t stencil)
{
   vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
   vkCmdSetScissor(cb, 0, 1, &where);
   vkCmdSetStencilReference(cb, VK_STENCIL_FACE_FRONT_AND_BACK, stencil);
   vkCmdPushConstants(cb, layout, VK_SHADER_STAGE_VERTEX_BIT, 0, 4, &depth);
   vkCmdPushConstants(cb, layout, VK_SHADER_STAGE_FRAGMENT_BIT, 4, 4, &scale);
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

   VkDeviceSize const size = 2 * 4 * W * H;
   VkBufferCreateInfo const bci = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = size, .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT};
   VkBuffer buffer;
   MUST(vkCreateBuffer(device, &bci, NULL, &buffer));
   VkMemoryRequirements req;
   vkGetBufferMemoryRequirements(device, buffer, &req);
   VkMemoryAllocateInfo const mai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = req.size, .memoryTypeIndex = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)};
   VkDeviceMemory memory;
   MUST(vkAllocateMemory(device, &mai, NULL, &memory));
   MUST(vkBindBufferMemory(device, buffer, memory, 0));
   uint8_t * bytes;
   MUST(vkMapMemory(device, memory, 0, size, 0, (void **)&bytes));

   VkShaderModule vert, frag;
   if (make_module(&vert, within_vert, sizeof(within_vert)) || make_module(&frag, within_frag, sizeof(within_frag))) return 2;
   VkDescriptorSetLayoutBinding const binds[2] = {
      {.binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT},
      {.binding = 1, .descriptorType = VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT}};
   VkDescriptorSetLayoutCreateInfo const slci = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 2, .pBindings = binds};
   VkDescriptorSetLayout set_layout;
   MUST(vkCreateDescriptorSetLayout(device, &slci, NULL, &set_layout));
   VkPushConstantRange const push[2] = {{VK_SHADER_STAGE_VERTEX_BIT, 0, 4}, {VK_SHADER_STAGE_FRAGMENT_BIT, 4, 4}};
   VkPipelineLayoutCreateInfo const plci = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &set_layout, .pushConstantRangeCount = 2, .pPushConstantRanges = push};
   VkPipelineLayout layout;
   MUST(vkCreatePipelineLayout(device, &plci, NULL, &layout));
   VkDescriptorPoolSize const ps = {VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, 2 * LEVELS * FORMATS};
   VkDescriptorPoolCreateInfo const dpci = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = LEVELS * FORMATS, .poolSizeCount = 1, .pPoolSizes = &ps};
   VkDescriptorPool pool;
   MUST(vkCreateDescriptorPool(device, &dpci, NULL, &pool));
   VkCommandPoolCreateInfo const cpci = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
   VkCommandPool commands;
   MUST(vkCreateCommandPool(device, &cpci, NULL, &commands));

   static struct { char const * name; VkFormat format; int bits; } const formats[FORMATS] = {
      {"D16_S8", VK_FORMAT_D16_UNORM_S8_UINT, 16}, {"D24_S8", VK_FORMAT_D24_UNORM_S8_UINT, 24}, {"D32_S8", VK_FORMAT_D32_SFLOAT_S8_UINT, 32}};
   int failures = 0;
   for (int f = 0; f < FORMATS; ++f) {
      VkFormatProperties fp;
      vkGetPhysicalDeviceFormatProperties(physical, formats[f].format, &fp);
      if (!(fp.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT)) { printf("      %s isn't offered\n", formats[f].name); continue; }
      VkImage zs, color;
      if (make_image(&zs, formats[f].format, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT) || make_image(&color, FORMAT, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)) return 2;
      VkAttachmentDescription const ats[2] = {
         {.format = formats[f].format, .samples = VK_SAMPLE_COUNT_1_BIT, .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = VK_ATTACHMENT_STORE_OP_STORE, .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .stencilStoreOp = VK_ATTACHMENT_STORE_OP_STORE, .finalLayout = VK_IMAGE_LAYOUT_GENERAL},
         {.format = FORMAT, .samples = VK_SAMPLE_COUNT_1_BIT, .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = VK_ATTACHMENT_STORE_OP_STORE, .finalLayout = VK_IMAGE_LAYOUT_GENERAL}};
      VkAttachmentReference const refs[2] = {{0, VK_IMAGE_LAYOUT_GENERAL}, {1, VK_IMAGE_LAYOUT_GENERAL}};
      VkSubpassDescription const sub = {.inputAttachmentCount = 1, .pInputAttachments = &refs[0], .colorAttachmentCount = 1, .pColorAttachments = &refs[1], .pDepthStencilAttachment = &refs[0]};
      VkPipelineStageFlags const tests = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
      VkSubpassDependency const deps[2] = {
         {.srcStageMask = tests, .dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, .srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, .dstAccessMask = VK_ACCESS_INPUT_ATTACHMENT_READ_BIT, .dependencyFlags = VK_DEPENDENCY_BY_REGION_BIT},
         {.srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, .dstStageMask = tests, .srcAccessMask = VK_ACCESS_INPUT_ATTACHMENT_READ_BIT, .dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, .dependencyFlags = VK_DEPENDENCY_BY_REGION_BIT}};
      VkRenderPassCreateInfo const rpci = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, .attachmentCount = 2, .pAttachments = ats, .subpassCount = 1, .pSubpasses = &sub, .dependencyCount = 2, .pDependencies = deps};
      VkRenderPass pass;
      MUST(vkCreateRenderPass(device, &rpci, NULL, &pass));
      VkPipeline writer, readers[2];
      if (make_pipeline(&writer, layout, pass, vert, VK_NULL_HANDLE, 0) || make_pipeline(&readers[0], layout, pass, vert, frag, 0x3) || make_pipeline(&readers[1], layout, pass, vert, frag, 0xc)) return 2;

      for (uint32_t level = 0; level < LEVELS; ++level) {
         uint32_t const w = W >> level, h = H >> level ? H >> level : 1;
         VkImageView views[4];
         if (make_view(&views[0], zs, formats[f].format, VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT, level) || make_view(&views[1], color, FORMAT, VK_IMAGE_ASPECT_COLOR_BIT, level) ||
             make_view(&views[2], zs, formats[f].format, VK_IMAGE_ASPECT_DEPTH_BIT, level) || make_view(&views[3], zs, formats[f].format, VK_IMAGE_ASPECT_STENCIL_BIT, level)) return 2;
         VkFramebufferCreateInfo const fbci = {.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, .renderPass = pass, .attachmentCount = 2, .pAttachments = views, .width = w, .height = h, .layers = 1};
         VkFramebuffer fb;
         MUST(vkCreateFramebuffer(device, &fbci, NULL, &fb));
         VkDescriptorSetAllocateInfo const dsai = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = pool, .descriptorSetCount = 1, .pSetLayouts = &set_layout};
         VkDescriptorSet set;
         MUST(vkAllocateDescriptorSets(device, &dsai, &set));
         VkDescriptorImageInfo const dii[2] = {{VK_NULL_HANDLE, views[2], VK_IMAGE_LAYOUT_GENERAL}, {VK_NULL_HANDLE, views[3], VK_IMAGE_LAYOUT_GENERAL}};
         VkWriteDescriptorSet ws[2];
         for (uint32_t i = 0; i < 2; ++i) ws[i] = (VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = i, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, .pImageInfo = &dii[i]};
         vkUpdateDescriptorSets(device, 2, ws, 0, NULL);
         for (uint32_t i = 0; i < size; ++i) bytes[i] = 7;

         VkCommandBufferAllocateInfo const cbai = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = commands, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1};
         VkCommandBuffer cb;
         MUST(vkAllocateCommandBuffers(device, &cbai, &cb));
         VkCommandBufferBeginInfo const begin = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
         MUST(vkBeginCommandBuffer(cb, &begin));
         VkClearValue const clears[2] = {{.depthStencil = {0.2f, 10}}, {.color = {.float32 = {0, 0, 0, 0}}}};
         VkRect2D const all = {{0, 0}, {w, h}}, left = {{0, 0}, {w / 2, h}}, top = {{0, 0}, {w, (h + 1) / 2}};
         VkRenderPassBeginInfo const rbi = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, .renderPass = pass, .framebuffer = fb, .renderArea = all, .clearValueCount = 2, .pClearValues = clears};
         vkCmdBeginRenderPass(cb, &rbi, VK_SUBPASS_CONTENTS_INLINE);
         VkViewport const port = {0, 0, w, h, 0, 1};
         vkCmdSetViewport(cb, 0, 1, &port);
         vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &set, 0, NULL);
         for (int i = 0; i < 2; ++i) {
            prepare(cb, layout, writer, i ? top : left, i ? 0.8f : 0.6f, 9.0f, i ? 140 : 77);
            vkCmdDraw(cb, 3, 1, 0, 0);
            prepare(cb, layout, readers[i], all, 0.5f, i ? 1.0f : 0.5f, 0);
            VkMemoryBarrier const seen = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = deps[0].srcAccessMask, .dstAccessMask = deps[0].dstAccessMask};
            VkImageMemoryBarrier const seen_image = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .srcAccessMask = deps[0].srcAccessMask, .dstAccessMask = deps[0].dstAccessMask, .oldLayout = VK_IMAGE_LAYOUT_GENERAL, .newLayout = VK_IMAGE_LAYOUT_GENERAL, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = zs, .subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT, level, 1, 0, 1}};
            /* One of each kind. */
            vkCmdPipelineBarrier(cb, deps[0].srcStageMask, deps[0].dstStageMask, VK_DEPENDENCY_BY_REGION_BIT, !i, &seen, 0, NULL, i, &seen_image);
            vkCmdDraw(cb, 3, 1, 0, 0);
            VkMemoryBarrier const next = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = deps[1].srcAccessMask, .dstAccessMask = deps[1].dstAccessMask};
            vkCmdPipelineBarrier(cb, deps[1].srcStageMask, deps[1].dstStageMask, VK_DEPENDENCY_BY_REGION_BIT, 1, &next, 0, NULL, 0, NULL);
         }
         vkCmdEndRenderPass(cb);
         wait_for_all(cb);
         VkBufferImageCopy copy = {.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, 1}, .imageExtent = {w, h, 1}};
         vkCmdCopyImageToBuffer(cb, color, VK_IMAGE_LAYOUT_GENERAL, buffer, 1, &copy);
         copy.bufferOffset = 4 * W * H;
         copy.imageSubresource.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
         vkCmdCopyImageToBuffer(cb, zs, VK_IMAGE_LAYOUT_GENERAL, buffer, 1, &copy);
         wait_for_all(cb);
         MUST(vkEndCommandBuffer(cb));
         VkFenceCreateInfo const fci = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
         VkFence fence;
         MUST(vkCreateFence(device, &fci, NULL, &fence));
         VkSubmitInfo const si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cb};
         MUST(vkQueueSubmit(queue, 1, &si, fence));
         VkResult const done = vkWaitForFences(device, 1, &fence, VK_TRUE, 10000000000ull);
         if (done != VK_SUCCESS) { printf("FAIL  it isn't finished after 10 s (%d)\n", done); return 2; }

         static float const table[8] = {1.0f, 0.5f, 0.25f, 0.75f, 0.125f, 0.625f, 0.375f, 0.875f};
         int wrong[3] = {0, 0, 0};
         for (uint32_t y = 0; y < h; ++y) for (uint32_t x = 0; x < w; ++x) {
            int const is_left = x < w / 2, is_top = y < (h + 1) / 2;
            int const first[2] = {is_left ? 153 : 51, is_left ? 77 : 10};
            int const second[2] = {is_top ? 204 : first[0], is_top ? 140 : first[1]};
            uint8_t const * const got = bytes + 4 * (y * w + x);
            wrong[0] += abs(got[0] - (int)(first[0] * 0.5f * table[x & 7] + 0.5f)) > 1 || got[1] != first[1];
            wrong[1] += abs(got[2] - (int)(second[0] * table[x & 7] + 0.5f)) > 1 || got[3] != second[1];
            uint8_t const * const z = bytes + 4 * W * H;
            float const depth = formats[f].bits == 16 ? ((uint16_t const *)z)[y * w + x] / 65535.0f : formats[f].bits == 24 ? (((uint32_t const *)z)[y * w + x] & 0xffffff) / 16777215.0f : ((float const *)z)[y * w + x];
            wrong[2] += !(fabsf(depth * 255.0f - second[0]) < 0.1f);
         }
         int const bad = wrong[0] || wrong[1] || wrong[2];
         printf("%s  %s, %ux%u: wrong %d in the first read, %d in the second, %d at the end, of %u\n", bad ? "FAIL" : "ok  ", formats[f].name, w, h, wrong[0], wrong[1], wrong[2], w * h);
         failures += bad;
      }
   }
   printf(failures ? "FAILED: %d\n" : "PASSED\n", failures);
   return failures != 0;
}
