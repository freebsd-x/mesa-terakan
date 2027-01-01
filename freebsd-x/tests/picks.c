/* Tries taking one of an array of images, samplers, uniform buffers, storage buffers and storage
 * images by a number that isn't constant (shaderSampledImageArrayDynamicIndexing,
 * shaderUniformBufferArrayDynamicIndexing, shaderStorageBufferArrayDynamicIndexing and
 * shaderStorageImageArrayDynamicIndexing). Needs compute.
 *   glslangValidator -V --quiet --vn picks_comp -o picks_comp.h picks.comp
 *   cc -o picks picks.c -I/usr/local/include -L/usr/local/lib -lvulkan
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>
#include "picks_comp.h"

#define MUST(call) do { VkResult r_ = (call); if (r_ != VK_SUCCESS) { printf("FAIL  %s = %d\n", #call, r_); return 2; } } while (0)
/* Where things are in the one buffer, in bytes. */
enum { PICTURES = 0, NUMBERS = 1024, STORES = 2048, IMAGES = 3072, IMAGES_AFTER = 4096, WHERE = 5120, SEEN = 6144, SIZE = 8192, STEP = 256, EACH = 16, ASKED = 13 };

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

static int make_image(VkImage * out, VkImageView * view, VkFormat format, uint32_t width, uint32_t height, VkImageUsageFlags usage)
{
   VkImageCreateInfo const ic = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = format, .extent = {width, height, 1}, .mipLevels = 1, .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | usage};
   MUST(vkCreateImage(device, &ic, NULL, out));
   VkMemoryRequirements req;
   vkGetImageMemoryRequirements(device, *out, &req);
   VkMemoryAllocateInfo const ma = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = req.size, .memoryTypeIndex = memory_type(req.memoryTypeBits, 0)};
   VkDeviceMemory im;
   MUST(vkAllocateMemory(device, &ma, NULL, &im));
   MUST(vkBindImageMemory(device, *out, im, 0));
   VkImageViewCreateInfo const vci = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = *out, .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = format, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
   MUST(vkCreateImageView(device, &vci, NULL, view));
   return 0;
}

static void wait_for_all(VkCommandBuffer cb)
{
   VkMemoryBarrier const b = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT, .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT};
   vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &b, 0, NULL, 0, NULL);
}

/* How pictures look: 4 + i texels wide. */
static int picture(int i, int x, int c) { return c == 0 ? 10 + i : c == 1 ? 20 + i : c == 2 ? 0 : 100 + 10 * i + x; }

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
   VkQueueFamilyProperties family;
   n = 1;
   vkGetPhysicalDeviceQueueFamilyProperties(physical, &n, &family);
   if (!(family.queueFlags & VK_QUEUE_COMPUTE_BIT)) { printf("FAIL  compute isn't offered\n"); return 2; }
   VkPhysicalDeviceFeatures can;
   vkGetPhysicalDeviceFeatures(physical, &can);
   if (!can.shaderSampledImageArrayDynamicIndexing || !can.shaderUniformBufferArrayDynamicIndexing || !can.shaderStorageBufferArrayDynamicIndexing || !can.shaderStorageImageArrayDynamicIndexing) { printf("FAIL  the features aren't offered\n"); return 2; }
   VkPhysicalDeviceFeatures const enabled = {.shaderSampledImageArrayDynamicIndexing = VK_TRUE, .shaderUniformBufferArrayDynamicIndexing = VK_TRUE, .shaderStorageBufferArrayDynamicIndexing = VK_TRUE, .shaderStorageImageArrayDynamicIndexing = VK_TRUE};
   float const priority = 1.0f;
   VkDeviceQueueCreateInfo const qci = {.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueCount = 1, .pQueuePriorities = &priority};
   VkDeviceCreateInfo const dci = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qci, .pEnabledFeatures = &enabled};
   MUST(vkCreateDevice(physical, &dci, NULL, &device));
   VkQueue queue;
   vkGetDeviceQueue(device, 0, 0, &queue);

   VkBufferCreateInfo const bci = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = SIZE, .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT};
   VkBuffer buffer;
   MUST(vkCreateBuffer(device, &bci, NULL, &buffer));
   VkMemoryRequirements req;
   vkGetBufferMemoryRequirements(device, buffer, &req);
   VkMemoryAllocateInfo const mai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = req.size, .memoryTypeIndex = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)};
   VkDeviceMemory memory;
   MUST(vkAllocateMemory(device, &mai, NULL, &memory));
   MUST(vkBindBufferMemory(device, buffer, memory, 0));
   uint8_t * bytes;
   MUST(vkMapMemory(device, memory, 0, SIZE, 0, (void **)&bytes));

   static VkDescriptorType const types[8] = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, VK_DESCRIPTOR_TYPE_SAMPLER, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER};
   VkDescriptorSetLayoutBinding binds[8];
   VkDescriptorPoolSize ps[8];
   for (uint32_t b = 0; b < 8; ++b) {
      uint32_t const count = b == 4 || b == 7 ? 1 : 4;
      binds[b] = (VkDescriptorSetLayoutBinding){.binding = b, .descriptorType = types[b], .descriptorCount = count, .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT};
      ps[b] = (VkDescriptorPoolSize){types[b], count};
   }
   VkDescriptorSetLayoutCreateInfo const slci = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 8, .pBindings = binds};
   VkDescriptorSetLayout set_layout;
   MUST(vkCreateDescriptorSetLayout(device, &slci, NULL, &set_layout));
   VkPushConstantRange const push = {VK_SHADER_STAGE_COMPUTE_BIT, 0, 4};
   VkPipelineLayoutCreateInfo const plci = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &set_layout, .pushConstantRangeCount = 1, .pPushConstantRanges = &push};
   VkPipelineLayout layout;
   MUST(vkCreatePipelineLayout(device, &plci, NULL, &layout));
   VkDescriptorPoolCreateInfo const dpci = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 1, .poolSizeCount = 8, .pPoolSizes = ps};
   VkDescriptorPool pool;
   MUST(vkCreateDescriptorPool(device, &dpci, NULL, &pool));
   VkDescriptorSetAllocateInfo const dsai = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = pool, .descriptorSetCount = 1, .pSetLayouts = &set_layout};
   VkDescriptorSet set;
   MUST(vkAllocateDescriptorSets(device, &dsai, &set));

   VkImage pictures[4], images[4], answers;
   VkImageView answers_view;
   if (make_image(&answers, &answers_view, VK_FORMAT_R32_UINT, 4 * EACH, 1, VK_IMAGE_USAGE_STORAGE_BIT)) return 2;
   for (uint32_t i = 0; i < 4; ++i) {
      VkImageView picture_view, image_view;
      if (make_image(&pictures[i], &picture_view, VK_FORMAT_R8G8B8A8_UNORM, 4 + i, 4, VK_IMAGE_USAGE_SAMPLED_BIT) || make_image(&images[i], &image_view, VK_FORMAT_R32_UINT, 4 + i, 1, VK_IMAGE_USAGE_STORAGE_BIT)) return 2;
      /* On the left of the picture: nothing, or a full border, or its edge, or its right side. */
      VkSamplerCreateInfo const sci = {.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, .addressModeU = i < 2 ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER : i == 2 ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE : VK_SAMPLER_ADDRESS_MODE_REPEAT, .borderColor = i == 0 ? VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK : VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK};
      VkSampler sampler;
      MUST(vkCreateSampler(device, &sci, NULL, &sampler));
      VkDescriptorImageInfo const both = {sampler, picture_view, VK_IMAGE_LAYOUT_GENERAL}, storage = {VK_NULL_HANDLE, image_view, VK_IMAGE_LAYOUT_GENERAL}, seen = {VK_NULL_HANDLE, answers_view, VK_IMAGE_LAYOUT_GENERAL};
      VkDescriptorBufferInfo const numbers = {buffer, NUMBERS + STEP * i, 16}, stores = {buffer, STORES + STEP * i, 8 + 4 * (5 + i)}, where = {buffer, WHERE, 16};
      for (uint32_t b = 0; b < 8; ++b) {
         if ((b == 4 || b == 7) && i) continue;
         VkWriteDescriptorSet const w = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = b, .dstArrayElement = i, .descriptorCount = 1, .descriptorType = types[b], .pImageInfo = b == 3 ? &storage : b == 4 ? &seen : &both, .pBufferInfo = b == 1 ? &numbers : b == 2 ? &stores : &where};
         vkUpdateDescriptorSets(device, 1, &w, 0, NULL);
      }
   }
   VkShaderModuleCreateInfo const smci = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = sizeof(picks_comp), .pCode = picks_comp};
   VkShaderModule module;
   MUST(vkCreateShaderModule(device, &smci, NULL, &module));
   VkCommandPoolCreateInfo const cpci = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
   VkCommandPool commands;
   MUST(vkCreateCommandPool(device, &cpci, NULL, &commands));

   int failed = 0;
   static char const * const hows[5] = {"by a push constant", "by a loop's counter", "by a number from a buffer", "by three numbers at once", "by three numbers in a loop"};
   static int const at[4] = {1, 3, 0, 2};
   for (int32_t how = 0; how < 5; ++how) {
      memset(bytes, 77, SIZE);
      for (int i = 0; i < 4; ++i) {
         for (int k = 0; k < (4 + i) * 4 * 4; ++k) bytes[PICTURES + STEP * i + k] = picture(i, k / 4 % (4 + i), k % 4);
         uint32_t const numbers[4] = {30 + i, 1, 2, 40 + i}, store[3] = {50 + i, 3, 60 + i}, image[3] = {70 + i, 4, 80 + i};
         memcpy(bytes + NUMBERS + STEP * i, numbers, sizeof(numbers));
         memcpy(bytes + STORES + STEP * i, store, sizeof(store));
         memcpy(bytes + IMAGES + STEP * i, image, sizeof(image));
      }
      memcpy(bytes + WHERE, at, sizeof(at));
      VkSpecializationMapEntry const entry = {0, 0, 4};
      VkSpecializationInfo const spec = {1, &entry, 4, &how};
      VkComputePipelineCreateInfo const cp = {.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = module, .pName = "main", .pSpecializationInfo = &spec}, .layout = layout};
      VkPipeline pipeline;
      MUST(vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &cp, NULL, &pipeline));
      VkCommandBufferAllocateInfo const cbai = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = commands, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1};
      VkCommandBuffer cb;
      MUST(vkAllocateCommandBuffers(device, &cbai, &cb));
      VkCommandBufferBeginInfo const begin = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
      MUST(vkBeginCommandBuffer(cb, &begin));
      for (uint32_t i = 0; i < 9; ++i) {
         VkImage const image = i < 4 ? pictures[i] : i < 8 ? images[i - 4] : answers;
         VkImageMemoryBarrier const to = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT, .newLayout = VK_IMAGE_LAYOUT_GENERAL, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = image, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
         vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0, NULL, 1, &to);
         if (i == 8) continue;
         VkBufferImageCopy const in = {.bufferOffset = (i < 4 ? PICTURES : IMAGES) + STEP * (i % 4), .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .imageExtent = {i < 4 ? 4 + i : 3, i < 4 ? 4 : 1, 1}};
         vkCmdCopyBufferToImage(cb, buffer, image, VK_IMAGE_LAYOUT_GENERAL, 1, &in);
      }
      wait_for_all(cb);
      vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
      vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &set, 0, NULL);
      for (int32_t which = 0; which < (how == 1 || how == 4 ? 1 : 4); ++which) {
         vkCmdPushConstants(cb, layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, 4, &which);
         vkCmdDispatch(cb, 1, 1, 1);
         wait_for_all(cb);
      }
      for (uint32_t i = 0; i < 4; ++i) {
         VkBufferImageCopy const out = {.bufferOffset = IMAGES_AFTER + STEP * i, .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .imageExtent = {3, 1, 1}};
         vkCmdCopyImageToBuffer(cb, images[i], VK_IMAGE_LAYOUT_GENERAL, buffer, 1, &out);
      }
      VkBufferImageCopy const out = {.bufferOffset = SEEN, .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .imageExtent = {4 * EACH, 1, 1}};
      vkCmdCopyImageToBuffer(cb, answers, VK_IMAGE_LAYOUT_GENERAL, buffer, 1, &out);
      wait_for_all(cb);
      MUST(vkEndCommandBuffer(cb));
      VkFenceCreateInfo const fci = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
      VkFence fence;
      MUST(vkCreateFence(device, &fci, NULL, &fence));
      VkSubmitInfo const si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cb};
      MUST(vkQueueSubmit(queue, 1, &si, fence));
      VkResult const done = vkWaitForFences(device, 1, &fence, VK_TRUE, 10000000000ull);
      if (done != VK_SUCCESS) { printf("FAIL  it isn't finished after 10 s (%d)\n", done); return 2; }

      static char const * const names[ASKED + 4] = {"a sampled picture", "a fetched picture", "a picture's size", "a uniform buffer, first", "a uniform buffer, last", "a storage buffer", "a storage buffer's length", "an atomic's old value in a buffer", "a storage image", "an atomic's old value in an image", "a storage image's size", "a sampler apart", "a picture apart",
         "written to a buffer", "an atomic's new value in a buffer", "written to an image", "an atomic's new value in an image"};
      int wrong = 0;
      for (int i = 0; i < 4; ++i) {
         int const p = 3 - i;
         uint32_t got[ASKED + 4], again;
         memcpy(&again, bytes + SEEN + (i * EACH + 13) * 4, 4);
         if (how == 4 && again != 11 + 21) { ++wrong; printf("      one from before the loop, time %d: %u, not %u\n", i, again, 11 + 21); }
         memcpy(got, bytes + SEEN + i * EACH * 4, ASKED * 4);
         memcpy(&got[ASKED], bytes + STORES + STEP * i + 4, 8);
         memcpy(&got[ASKED + 2], bytes + IMAGES_AFTER + STEP * i + 4, 8);
         uint32_t const want[ASKED + 4] = {10 + i, 20 + i, 4 + i, 30 + i, 40 + i, 50 + i, 5 + i, 60 + i, 70 + i, 80 + i, 4 + i,
            i == 0 ? 0 : i == 1 ? 255 : picture(p, i == 2 ? 0 : (4 + p) * 3 / 4, 3), 10 + p, 1000 + i, 65 + i, 2000 + i, 87 + i};
         for (int k = 0; k < ASKED + 4; ++k)
            if (got[k] != want[k]) { ++wrong; printf("      %s, number %d: %u, not %u\n", names[k], i, got[k], want[k]); }
      }
      printf("%s  %s: %d of %d wrong\n", wrong ? "FAIL" : "ok  ", hows[how], wrong, 4 * (ASKED + 4));
      failed += wrong != 0;
   }
   printf(failed ? "FAILED\n" : "PASSED\n");
   return failed != 0;
}
