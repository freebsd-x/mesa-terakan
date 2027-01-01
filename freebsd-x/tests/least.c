/* Tries reads of textures with a minimum level in the shader (shaderResourceMinLod), with samplers
 * that have a bias and limits of their own.
 *   cc -o least least.c -I/usr/local/include -L/usr/local/lib -lvulkan -lm
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>
#include <math.h>
#include "least_vert.h"
#include "least_frag.h"

#define MUST(call) do { VkResult r_ = (call); if (r_ != VK_SUCCESS) { printf("FAIL  %s = %d\n", #call, r_); return 2; } } while (0)
enum { W = 16, H = 16, LEVELS = 7, SAMPLERS = 5, READS = 11, OTHERS = 20, BYTES = (SAMPLERS * READS + OTHERS) * 4 };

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

static int make_module(VkShaderModule * out, uint32_t const * code, size_t size)
{
   VkShaderModuleCreateInfo const smci = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = size, .pCode = code};
   MUST(vkCreateShaderModule(device, &smci, NULL, out));
   return 0;
}

static int make_pipeline(VkPipeline * out, VkPipelineLayout layout, VkRenderPass pass, VkShaderModule vert, VkShaderModule frag, VkSampleCountFlagBits samples)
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
   VkPipelineMultisampleStateCreateInfo const ms = {.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, .rasterizationSamples = samples};
   VkPipelineColorBlendStateCreateInfo const cb = {.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
   VkGraphicsPipelineCreateInfo const gp = {.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .stageCount = 2, .pStages = stages, .pVertexInputState = &vi, .pInputAssemblyState = &ia, .pViewportState = &vp, .pRasterizationState = &rs, .pMultisampleState = &ms, .pColorBlendState = &cb, .layout = layout, .renderPass = pass};
   MUST(vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &gp, NULL, out));
   return 0;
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
   VkPhysicalDeviceFeatures can;
   vkGetPhysicalDeviceFeatures(physical, &can);
   if (!can.fragmentStoresAndAtomics || !can.shaderResourceMinLod || !can.samplerAnisotropy || !can.shaderSampledImageArrayDynamicIndexing) { printf("FAIL  the features aren't offered\n"); return 2; }
   VkPhysicalDeviceFeatures const enabled = {.fragmentStoresAndAtomics = VK_TRUE, .shaderResourceMinLod = VK_TRUE, .samplerAnisotropy = VK_TRUE, .shaderSampledImageArrayDynamicIndexing = VK_TRUE};
   VkDeviceCreateInfo const dci = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qci, .pEnabledFeatures = &enabled};
   MUST(vkCreateDevice(physical, &dci, NULL, &device));
   VkQueue queue;
   vkGetDeviceQueue(device, 0, 0, &queue);
   VkBufferCreateInfo const bci = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = BYTES, .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT};
   VkBuffer buffer;
   MUST(vkCreateBuffer(device, &bci, NULL, &buffer));
   VkMemoryRequirements req;
   vkGetBufferMemoryRequirements(device, buffer, &req);
   VkMemoryAllocateInfo const mai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = req.size, .memoryTypeIndex = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)};
   VkDeviceMemory memory;
   MUST(vkAllocateMemory(device, &mai, NULL, &memory));
   MUST(vkBindBufferMemory(device, buffer, memory, 0));
   float (*measured)[READS];
   MUST(vkMapMemory(device, memory, 0, BYTES, 0, (void **)&measured));
   memset(measured, 0xff, BYTES);

   /* One of each kind, every level of them full of its number. */
   enum { FLAT, LAYERS, CUBE, DEEP, IMAGES };
   static VkImageViewType const view_types[IMAGES] = {VK_IMAGE_VIEW_TYPE_2D, VK_IMAGE_VIEW_TYPE_2D_ARRAY, VK_IMAGE_VIEW_TYPE_CUBE, VK_IMAGE_VIEW_TYPE_3D};
   static uint32_t const layer_counts[IMAGES] = {1, 3, 6, 1};
   VkImage textures[IMAGES];
   VkImageView views[IMAGES];
   for (int i = 0; i < IMAGES; ++i) {
      VkImageCreateInfo const imci = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .flags = i == CUBE ? VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT : 0, .imageType = i == DEEP ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D, .format = VK_FORMAT_R16_SFLOAT, .extent = {64, 64, i == DEEP ? 64 : 1}, .mipLevels = LEVELS, .arrayLayers = layer_counts[i], .samples = VK_SAMPLE_COUNT_1_BIT, .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT};
      MUST(vkCreateImage(device, &imci, NULL, &textures[i]));
      vkGetImageMemoryRequirements(device, textures[i], &req);
      VkMemoryAllocateInfo const imai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = req.size, .memoryTypeIndex = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)};
      VkDeviceMemory image_memory;
      MUST(vkAllocateMemory(device, &imai, NULL, &image_memory));
      MUST(vkBindImageMemory(device, textures[i], image_memory, 0));
      VkImageViewCreateInfo const ivci = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = textures[i], .viewType = view_types[i], .format = imci.format, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, LEVELS, 0, layer_counts[i]}};
      MUST(vkCreateImageView(device, &ivci, NULL, &views[i]));
   }
   static struct { char const *name; float bias, min, max; } const kinds[SAMPLERS] = {
      {"plain", 0.0f, 0.0f, 16.0f}, {"bias 1.5", 1.5f, 0.0f, 16.0f}, {"levels 2.5 to 3", 0.0f, 2.5f, 3.0f}, {"bias -1, levels 1.5 to 16", -1.0f, 1.5f, 16.0f}, {"anisotropic", 0.0f, 0.0f, 16.0f}};
   VkDescriptorImageInfo images[SAMPLERS];
   for (int i = 0; i < SAMPLERS; ++i) {
      VkSamplerCreateInfo const sci = {.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, .magFilter = VK_FILTER_LINEAR, .minFilter = VK_FILTER_LINEAR, .mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR, .mipLodBias = kinds[i].bias, .minLod = kinds[i].min, .maxLod = kinds[i].max, .anisotropyEnable = i == 4, .maxAnisotropy = i == 4 ? 4.0f : 1.0f};
      images[i] = (VkDescriptorImageInfo){.imageView = views[FLAT], .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
      MUST(vkCreateSampler(device, &sci, NULL, &images[i].sampler));
   }

   VkShaderModule vert, frag;
   if (make_module(&vert, least_vert, sizeof(least_vert)) || make_module(&frag, least_frag, sizeof(least_frag))) return 2;
   /* The others with the sampler that has a bias of 1.5. */
   VkDescriptorImageInfo others[3];
   for (int i = 0; i < 3; ++i) others[i] = (VkDescriptorImageInfo){.sampler = images[1].sampler, .imageView = views[LAYERS + i], .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
   VkDescriptorSetLayoutBinding binds[5] = {
      {.binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = SAMPLERS, .stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT},
      {.binding = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT}};
   for (uint32_t i = 2; i < 5; ++i) binds[i] = (VkDescriptorSetLayoutBinding){.binding = i, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT};
   VkDescriptorSetLayoutCreateInfo const slci = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 5, .pBindings = binds};
   VkDescriptorSetLayout set_layout;
   MUST(vkCreateDescriptorSetLayout(device, &slci, NULL, &set_layout));
   VkPushConstantRange const push = {VK_SHADER_STAGE_FRAGMENT_BIT, 0, 8};
   VkPipelineLayoutCreateInfo const plci = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &set_layout, .pushConstantRangeCount = 1, .pPushConstantRanges = &push};
   VkPipelineLayout layout;
   MUST(vkCreatePipelineLayout(device, &plci, NULL, &layout));
   VkDescriptorPoolSize const ps[2] = {{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1}, {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, SAMPLERS + 3}};
   VkDescriptorPoolCreateInfo const dpci = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 1, .poolSizeCount = 2, .pPoolSizes = ps};
   VkDescriptorPool pool;
   MUST(vkCreateDescriptorPool(device, &dpci, NULL, &pool));
   VkDescriptorSetAllocateInfo const dsai = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = pool, .descriptorSetCount = 1, .pSetLayouts = &set_layout};
   VkDescriptorSet set;
   MUST(vkAllocateDescriptorSets(device, &dsai, &set));
   VkDescriptorBufferInfo const dbi = {buffer, 0, BYTES};
   VkWriteDescriptorSet writes[5] = {
      {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = 0, .descriptorCount = SAMPLERS, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = images},
      {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = 1, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &dbi}};
   for (uint32_t i = 2; i < 5; ++i) writes[i] = (VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = i, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &others[i - 2]};
   vkUpdateDescriptorSets(device, 5, writes, 0, NULL);

   VkSubpassDescription const sub = {.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS};
   VkRenderPassCreateInfo const rpci = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, .subpassCount = 1, .pSubpasses = &sub};
   VkRenderPass pass;
   MUST(vkCreateRenderPass(device, &rpci, NULL, &pass));
   VkFramebufferCreateInfo const fbci = {.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, .renderPass = pass, .width = W, .height = H, .layers = 1};
   VkFramebuffer fb;
   MUST(vkCreateFramebuffer(device, &fbci, NULL, &fb));
   VkPipeline pipeline;
   if (make_pipeline(&pipeline, layout, pass, vert, frag, VK_SAMPLE_COUNT_1_BIT)) return 2;

   VkCommandPoolCreateInfo const cpci = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
   VkCommandPool commands;
   MUST(vkCreateCommandPool(device, &cpci, NULL, &commands));
   VkCommandBufferAllocateInfo const cbai = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = commands, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1};
   VkCommandBuffer cb;
   MUST(vkAllocateCommandBuffers(device, &cbai, &cb));
   VkCommandBufferBeginInfo const begin = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
   MUST(vkBeginCommandBuffer(cb, &begin));
   for (int t = 0; t < IMAGES; ++t) {
      VkImageMemoryBarrier ib = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = textures[t], .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, LEVELS, 0, layer_counts[t]}};
      vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &ib);
      for (uint32_t i = 0; i < LEVELS; ++i) {
         VkClearColorValue const number = {.float32 = {(float)i}};
         VkImageSubresourceRange const level = {VK_IMAGE_ASPECT_COLOR_BIT, i, 1, 0, layer_counts[t]};
         vkCmdClearColorImage(cb, textures[t], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &number, 1, &level);
      }
      ib.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT; ib.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
      ib.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL; ib.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
      vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, NULL, 0, NULL, 1, &ib);
   }
   VkRenderPassBeginInfo const rbi = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, .renderPass = pass, .framebuffer = fb, .renderArea = {{0, 0}, {W, H}}};
   vkCmdBeginRenderPass(cb, &rbi, VK_SUBPASS_CONTENTS_INLINE);
   vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
   vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &set, 0, NULL);
   for (int32_t i = 0; i < SAMPLERS; ++i) {
      int32_t const which[2] = {i > 0, i > 0 ? i - 1 : 0};
      vkCmdPushConstants(cb, layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, 8, which);
      vkCmdDraw(cb, 3, 1, 0, 0);
   }
   vkCmdEndRenderPass(cb);
   VkMemoryBarrier const b = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT};
   vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &b, 0, NULL, 0, NULL);
   MUST(vkEndCommandBuffer(cb));
   VkFenceCreateInfo const fci = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
   VkFence fence;
   MUST(vkCreateFence(device, &fci, NULL, &fence));
   VkSubmitInfo const si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cb};
   MUST(vkQueueSubmit(queue, 1, &si, fence));
   VkResult const done = vkWaitForFences(device, 1, &fence, VK_TRUE, 10000000000ull);
   if (done != VK_SUCCESS) { printf("FAIL  it isn't finished after 10 s (%d)\n", done); return 2; }

   static struct { char const *name; float base, min; } const reads[READS] = {
      {"implicit, not reached", 2.0f, 0.5f},
      {"implicit", 2.0f, 4.25f},
      {"implicit, biased by 1.25", 3.25f, 3.0f},
      {"implicit, biased by 1.25, more", 3.25f, 5.0f},
      {"implicit, the same place", -INFINITY, 2.25f},
      {"derivatives, not reached", 2.0f, 0.5f},
      {"derivatives", 2.0f, 4.25f},
      {"derivatives of 0", -INFINITY, 2.25f},
      {"derivatives of two lengths", 2.0f, 3.25f},
      {"a minimum past the last level", 2.0f, 20.0f},
      {"implicit, with an offset", 2.0f, 4.25f},
   };
   static struct { char const *name; float right; } const more[11] = {
      {"layers, implicit", 3.5f}, {"layers, implicit, not reached", 3.5f}, {"layers, derivatives", 3.5f},
      {"cube, implicit", 3.5f}, {"cube, implicit, not reached", 3.5f}, {"cube, derivatives of 0", 3.25f},
      {"3D, implicit", 3.5f}, {"3D, derivatives along the depth", 3.5f},
      {"vertex shader, derivatives", 4.25f}, {"vertex shader, not reached", 3.5f}, {"vertex shader, derivatives of 0", 2.25f}};
   /* (at least, and at most) */
   static struct { char const *name; float low, high; } const askew[8] = {
      {"anisotropic, askew, both long", 3.0f, 3.0f}, {"anisotropic, askew, both too short", 4.75f, 4.75f},
      {"anisotropic, askew, one short", 2.75f, 2.75f}, {"anisotropic, askew, not reached, against none", 0.0f, 0.0f},
      {"plain, askew, both long", 4.0f, 4.0f}, {"plain, along each other", 3.3219f, 3.3219f},
      {"anisotropic, askew, just not reached, against none", 0.0f, 0.0f}, {"anisotropic, askew, long and thin", 3.0f, 3.0f}};
   static float const anisotropic[3] = {2.0f, 3.5f, 5.25f};
   int failed = 0;
#define CHECK(got, right, ...) do { int const good_ = fabsf((got) - (right)) < 0.1f; printf(good_ ? "ok    " : "FAIL  "); printf(__VA_ARGS__); printf(": %g, by the rules %g\n", got, right); failed += !good_; } while (0)
   for (int s = 0; s < 4; ++s) for (int r = 0; r < READS; ++r) {
      /* (undefined) */
      if (reads[r].min > kinds[s].max && kinds[s].max < LEVELS) continue;
      float const level = fmaxf(reads[r].base + kinds[s].bias, fmaxf(reads[r].min, kinds[s].min));
      CHECK(measured[s][r], fminf(level, fminf(kinds[s].max, LEVELS - 1)), "%s, %s", kinds[s].name, reads[r].name);
   }
   for (int r = 0; r < 3; ++r) CHECK(measured[4][r], anisotropic[r], "anisotropic, %d", r);
   CHECK(measured[4][7], 3.0f, "anisotropic, both along Y");
   for (int s = 0; s < 4; ++s) if (kinds[s].max > 4.25f) CHECK(measured[4][3 + s], 4.25f, "%s, picked by the second of two", kinds[s].name);
   for (int r = 0; r < 11; ++r) CHECK(measured[SAMPLERS][r], more[r].right, "bias 1.5, %s", more[r].name);
   for (int r = 0; r < 8; ++r) {
      float const got = measured[SAMPLERS][11 + r];
      int const good = got > askew[r].low - 0.1f && got < askew[r].high + 0.1f;
      printf("%s  %s: %g, by the rules %g to %g\n", good ? "ok  " : "FAIL", askew[r].name, got, askew[r].low, askew[r].high);
      failed += !good;
   }
   printf(failed ? "FAILED: %d\n" : "PASSED\n", failed);
   return failed != 0;
}
