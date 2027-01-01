/* Tries shading each sample by itself on the card (sampleRateShading), with 2, 4 and 8 samples: the
 * number, the position and the mask of the sample, interpolation at a sample and at an offset, an
 * input that is the sample's, and, with a shader that asks for nothing of that, sampleShadingEnable,
 * on and off; and the first two with places of our own for the samples, others in each pixel of a
 * square of 2 by 2 (VK_EXT_sample_locations). Each sample of each pixel is then drawn to a plain image by texelFetch, and read.
 *   glslangValidator -V --vn persample_at_frag -o persample_at_frag.h persample_at.frag (and so on)
 *   cc -o persample persample.c -I/usr/local/include -L/usr/local/lib -lvulkan
 */
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <vulkan/vulkan.h>
#include "samples_vert.h"
#include "persample_vert.h"
#include "persample_ids_frag.h"
#include "persample_at_frag.h"
#include "persample_in_frag.h"
#include "persample_plain_frag.h"
#include "persample_varying_frag.h"
#include "samples_read_frag.h"

#define MUST(call) do { VkResult r_ = (call); if (r_ != VK_SUCCESS) { printf("FAIL  %s = %d\n", #call, r_); return 2; } } while (0)
enum { W = 24, H = 20 };
#define FORMAT VK_FORMAT_R8G8B8A8_UNORM

static VkPhysicalDevice physical;
static VkDevice device;
static VkBool32 shade_samples;
static void const * own_places;   /* for the pipeline's pNext */

/* Places of our own, in 1/16, for the sample `s` of the pixel `p` of a square of 2 by 2. */
static int own_x(int s, int p) { return (3 * s + 5 * p) % 15 + 1; }
static int own_y(int s, int p) { return (7 * s + 4 * p + 2) % 15 + 1; }

/* The standard positions, in 1/16. */
static int const where[3][8][2] = {
   {{12, 12}, {4, 4}},
   {{6, 2}, {14, 6}, {2, 10}, {10, 14}},
   {{9, 5}, {7, 11}, {13, 9}, {5, 3}, {3, 13}, {1, 7}, {11, 15}, {15, 1}}};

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
   VkPipelineMultisampleStateCreateInfo const ms = {.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, .pNext = own_places, .rasterizationSamples = samples, .pSampleMask = &mask, .sampleShadingEnable = shade_samples, .minSampleShading = shade_samples ? 1.0f : 0.0f};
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
   VkPhysicalDeviceFeatures can, enabled = {.sampleRateShading = VK_TRUE};
   vkGetPhysicalDeviceFeatures(physical, &can);
   if (!can.sampleRateShading) { printf("FAIL  sampleRateShading isn't offered\n"); return 2; }
   char const * const place = VK_EXT_SAMPLE_LOCATIONS_EXTENSION_NAME;
   static VkExtensionProperties offered[512];
   uint32_t offered_count = 512, can_place = 0;
   vkEnumerateDeviceExtensionProperties(physical, NULL, &offered_count, offered);
   for (uint32_t i = 0; i < offered_count; ++i) can_place |= strcmp(offered[i].extensionName, place) == 0;
   VkDeviceCreateInfo const dci = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qci, .enabledExtensionCount = can_place, .ppEnabledExtensionNames = &place, .pEnabledFeatures = &enabled};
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

   VkShaderModule vert, read, over, ids, at, in, plain_shader, varying;
   if (make_module(&over, persample_vert, sizeof(persample_vert)) || make_module(&ids, persample_ids_frag, sizeof(persample_ids_frag)) || make_module(&at, persample_at_frag, sizeof(persample_at_frag)) ||
       make_module(&in, persample_in_frag, sizeof(persample_in_frag)) || make_module(&plain_shader, persample_plain_frag, sizeof(persample_plain_frag)) || make_module(&varying, persample_varying_frag, sizeof(persample_varying_frag))) return 2;
   if (make_module(&vert, samples_vert, sizeof(samples_vert)) || make_module(&read, samples_read_frag, sizeof(samples_read_frag))) return 2;
   VkDescriptorSetLayoutBinding const bind = {.binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT};
   VkDescriptorSetLayoutCreateInfo const slci = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 1, .pBindings = &bind};
   VkDescriptorSetLayout set_layout;
   MUST(vkCreateDescriptorSetLayout(device, &slci, NULL, &set_layout));
   VkPushConstantRange const push = {VK_SHADER_STAGE_FRAGMENT_BIT, 0, 4};
   VkPipelineLayoutCreateInfo const plci = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &set_layout, .pushConstantRangeCount = 1, .pPushConstantRanges = &push};
   VkPipelineLayout layout;
   MUST(vkCreatePipelineLayout(device, &plci, NULL, &layout));
   VkDescriptorPoolSize const ps = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 32};
   VkDescriptorPoolCreateInfo const dpci = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 32, .poolSizeCount = 1, .pPoolSizes = &ps};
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
   struct { char const * name; VkShaderModule frag; VkBool32 shade; } const cases[] = {
      {"number, position, mask", ids, VK_FALSE}, {"interpolateAtSample, interpolateAtOffset", at, VK_FALSE}, {"a sample input", in, VK_FALSE},
      {"the pipeline's, on", plain_shader, VK_TRUE}, {"the pipeline's, off", plain_shader, VK_FALSE},
      {"the pipeline's, an input, on", varying, VK_TRUE}, {"the pipeline's, an input, off", varying, VK_FALSE},
      {"places of our own, number, position, mask", ids, VK_FALSE}, {"places of our own, interpolateAtSample", at, VK_FALSE}};
   for (uint32_t samples = 2, which = 0; samples <= 8; samples *= 2, ++which) for (int c = 0; c < 9; ++c) {
      if (!(props.limits.framebufferColorSampleCounts & props.limits.sampledImageColorSampleCounts & samples)) { if (c == 0) printf("      %u samples aren't offered\n", samples); continue; }
      if (c >= 7 && !can_place) { printf("      places of our own aren't offered\n"); break; }
      VkMultisamplePropertiesEXT grid = {.sType = VK_STRUCTURE_TYPE_MULTISAMPLE_PROPERTIES_EXT, .maxSampleLocationGridSize = {1, 1}};
      if (can_place) {
         PFN_vkGetPhysicalDeviceMultisamplePropertiesEXT const ask = (PFN_vkGetPhysicalDeviceMultisamplePropertiesEXT)vkGetInstanceProcAddr(instance, "vkGetPhysicalDeviceMultisamplePropertiesEXT");
         if (ask) ask(physical, samples, &grid);
      }
      /* (A driver may have only one pattern for all pixels, as the CPU's.) */
      int const square = grid.maxSampleLocationGridSize.width >= 2 && grid.maxSampleLocationGridSize.height >= 2;
      if (c == 7) printf("      places of our own: %s\n", square ? "others in each pixel of a square of 2 by 2" : "the same in all pixels");
      VkSampleLocationEXT places[4 * 8];
      for (int p = 0; p < 4; ++p) for (int s = 0; s < (int)samples; ++s) places[samples * p + s] = (VkSampleLocationEXT){own_x(s, p) / 16.0f, own_y(s, p) / 16.0f};
      VkPipelineSampleLocationsStateCreateInfoEXT const own = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SAMPLE_LOCATIONS_STATE_CREATE_INFO_EXT, .sampleLocationsEnable = VK_TRUE,
         .sampleLocationsInfo = {.sType = VK_STRUCTURE_TYPE_SAMPLE_LOCATIONS_INFO_EXT, .sampleLocationsPerPixel = samples, .sampleLocationGridSize = {1 + square, 1 + square}, .sampleLocationsCount = (square ? 4 : 1) * samples, .pSampleLocations = places}};
      for (uint32_t i = 0; i < size; ++i) ((uint8_t *)bytes)[i] = 7;
      struct image src, plain[8];
      VkRenderPass pass;
      VkFramebuffer fb, plain_fb[8];
      VkPipeline writer;
      if (make_image(&src, samples) || make_pass(&pass, samples, VK_ATTACHMENT_LOAD_OP_DONT_CARE) || make_framebuffer(&fb, pass, src.view)) return 2;
      own_places = c >= 7 ? &own : NULL;
      shade_samples = cases[c].shade;
      if (make_pipeline(&writer, layout, pass, over, cases[c].frag, samples, ~0u)) return 2;
      shade_samples = VK_FALSE;
      own_places = NULL;
      for (uint32_t s = 0; s < samples; ++s)
         if (make_image(&plain[s], VK_SAMPLE_COUNT_1_BIT) || make_framebuffer(&plain_fb[s], plain_pass, plain[s].view)) return 2;
      VkDescriptorSetAllocateInfo const dsai = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = pool, .descriptorSetCount = 1, .pSetLayouts = &set_layout};
      VkDescriptorSet set;
      MUST(vkAllocateDescriptorSets(device, &dsai, &set));
      VkDescriptorImageInfo const dii = {sampler, src.view, VK_IMAGE_LAYOUT_GENERAL};
      VkWriteDescriptorSet const w = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &dii};
      vkUpdateDescriptorSets(device, 1, &w, 0, NULL);

      VkCommandBufferAllocateInfo const cbai = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = commands, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1};
      VkCommandBuffer cb;
      MUST(vkAllocateCommandBuffers(device, &cbai, &cb));
      VkCommandBufferBeginInfo const begin = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
      MUST(vkBeginCommandBuffer(cb, &begin));
      for (uint32_t i = 0; i < 1 + samples; ++i) {
         VkImageMemoryBarrier const to = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT, .newLayout = VK_IMAGE_LAYOUT_GENERAL, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = i == 0 ? src.image : plain[i - 1].image, .subresourceRange = range};
         vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0, NULL, 1, &to);
      }
      VkRenderPassBeginInfo rbi = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, .renderPass = pass, .framebuffer = fb, .renderArea = {{0, 0}, {W, H}}};
      vkCmdBeginRenderPass(cb, &rbi, VK_SUBPASS_CONTENTS_INLINE);
      vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, writer);
      vkCmdDraw(cb, 3, 1, 0, 0);
      vkCmdEndRenderPass(cb);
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
               int const p = square ? (x & 1) + 2 * (y & 1) : 0, px = 8 * (c >= 7 ? own_x(s, p) : where[which][s][0]), py = 8 * (c >= 7 ? own_y(s, p) : where[which][s][1]), all = (1 << samples) - 1;
               int const want[9][4] = {{s, px, py, 1 << s}, {px, py, 96, 48}, {px, py, 0, 0}, {px, py, 1 << s, 0}, {64, 64, all, 0}, {px, py, 0, 0}, {64, 64, 0, 0}, {s, px, py, 1 << s}, {px, py, 96, 48}};
               int const exact[9] = {0x9, 0, 0, 0x4, 0x4, 0, 0, 0x9, 0};   /* (the others within 1/128 of a pixel) */
               uint8_t const * got = bytes[s][y][x];
               int bad = 0;
               for (int k = 0; k < 4; ++k) bad |= abs(got[k] - want[c][k]) > ((exact[c] >> k) & 1 ? 0 : 1);
               /* (A big triangle may be drawn as several: of a pixel they share, each has some samples.) */
               if (c == 4) bad = got[0] != 64 || got[1] != 64 || !(got[2] >> s & 1) || (got[2] & ~all);
               /* (Vulkan lets it be elsewhere in the pixel; the CPU's driver has it in the center.) */
               if (c == 5 && getenv("TRY_ON_CPU") && got[0] == 64 && got[1] == 64) bad = 0;
               wrong += bad;
               if (bad && x < 2 && y < 2)   /* (one of each pixel of a square) */
                  printf("      sample %d at %d,%d: %d %d %d %d, not %d %d %d %d\n", s, x, y, got[0], got[1], got[2], got[3], want[c][0], want[c][1], want[c][2], want[c][3]);
            }
      printf("%s  %u samples, %s: %d of %d wrong\n", wrong ? "FAIL" : "ok  ", samples, cases[c].name, wrong, (int)samples * W * H);
      failed += wrong != 0;
   }
   printf(failed ? "FAILED\n" : "PASSED\n");
   return failed != 0;
}
