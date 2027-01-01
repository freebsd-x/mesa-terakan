/* Tries reading, writing and atomics of cube pictures in a compute shader, one cube and arrays of
 * them: that each face is the right one.
 *   glslangValidator -V --vn comp_code -o faces_comp.h faces.comp
 *   cc -o faces faces.c -I/usr/local/include -L/usr/local/lib -lvulkan
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>
#include "faces_comp.h"

#define MUST(call) do { VkResult r_ = (call); if (r_ != VK_SUCCESS) { printf("FAIL  %s = %d\n", #call, r_); return 2; } } while (0)
/* Of each picture, 3 cubes of 4x4. In the buffer: what the shader put out, the written picture, and
 * what the read one holds, then the sizes that the shader sees.
 */
enum { SIDE = 4, FACE = SIDE * SIDE, CUBE = 6 * FACE, LAYERS = 18, WRITTEN = 4 * CUBE, HELD = WRITTEN + LAYERS * FACE, SIZES = HELD + LAYERS * FACE, WORDS = SIZES + 5 };

static uint32_t memory_type(VkPhysicalDevice p, uint32_t bits, VkMemoryPropertyFlags want)
{
   VkPhysicalDeviceMemoryProperties m;
   vkGetPhysicalDeviceMemoryProperties(p, &m);
   for (uint32_t i = 0; i < m.memoryTypeCount; ++i)
      if ((bits & (1u << i)) && (m.memoryTypes[i].propertyFlags & want) == want) return i;
   return 0;
}

int main(void)
{
   VkApplicationInfo const app = {.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_0};
   VkInstanceCreateInfo const ici = {.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app};
   VkInstance instance;
   MUST(vkCreateInstance(&ici, NULL, &instance));
   uint32_t n = 1;
   VkPhysicalDevice physical;
   VkResult const found = vkEnumeratePhysicalDevices(instance, &n, &physical);
   if ((found != VK_SUCCESS && found != VK_INCOMPLETE) || n == 0) { printf("FAIL  no device\n"); return 2; }
   VkPhysicalDeviceProperties props;
   vkGetPhysicalDeviceProperties(physical, &props);
   printf("device: %s\n", props.deviceName);
   if (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU && getenv("TRY_ON_CPU") == NULL) { printf("FAIL  that is not the card\n"); return 2; }
   float const priority = 1.0f;
   VkDeviceQueueCreateInfo const qci = {.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueCount = 1, .pQueuePriorities = &priority};
   VkPhysicalDeviceFeatures const features = {.imageCubeArray = VK_TRUE};
   VkDeviceCreateInfo const dci = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qci, .pEnabledFeatures = &features};
   VkDevice device;
   MUST(vkCreateDevice(physical, &dci, NULL, &device));
   VkQueue queue;
   vkGetDeviceQueue(device, 0, 0, &queue);

   VkBufferCreateInfo const bci = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = 4 * WORDS, .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT};
   VkBuffer buffer;
   MUST(vkCreateBuffer(device, &bci, NULL, &buffer));
   VkMemoryRequirements req;
   vkGetBufferMemoryRequirements(device, buffer, &req);
   VkMemoryAllocateInfo const mai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = req.size, .memoryTypeIndex = memory_type(physical, req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)};
   VkDeviceMemory memory;
   MUST(vkAllocateMemory(device, &mai, NULL, &memory));
   MUST(vkBindBufferMemory(device, buffer, memory, 0));
   uint32_t * words;
   MUST(vkMapMemory(device, memory, 0, VK_WHOLE_SIZE, 0, (void **)&words));
   for (uint32_t i = 0; i < WORDS; ++i) words[i] = i < HELD || i >= SIZES ? 7 : 5000 + (i - HELD);

   VkImage images[2];
   VkImageSubresourceRange const all = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, LAYERS};
   for (int i = 0; i < 2; ++i) {
      VkImageCreateInfo const im = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .flags = VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT, .imageType = VK_IMAGE_TYPE_2D, .format = VK_FORMAT_R32_UINT, .extent = {SIDE, SIDE, 1}, .mipLevels = 1, .arrayLayers = LAYERS, .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT};
      MUST(vkCreateImage(device, &im, NULL, &images[i]));
      vkGetImageMemoryRequirements(device, images[i], &req);
      VkMemoryAllocateInfo const imai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = req.size, .memoryTypeIndex = memory_type(physical, req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)};
      VkDeviceMemory image_memory;
      MUST(vkAllocateMemory(device, &imai, NULL, &image_memory));
      MUST(vkBindImageMemory(device, images[i], image_memory, 0));
   }
   /* The single cubes are the second one, the read array is the second and the third, and the
    * written one only the third.
    */
   static struct { int image; VkImageViewType type; uint32_t first, count; } const shown[4] = {
      {0, VK_IMAGE_VIEW_TYPE_CUBE, 6, 6}, {0, VK_IMAGE_VIEW_TYPE_CUBE_ARRAY, 6, 12}, {1, VK_IMAGE_VIEW_TYPE_CUBE, 6, 6}, {1, VK_IMAGE_VIEW_TYPE_CUBE_ARRAY, 12, 6}};
   VkDescriptorSetLayoutBinding bindings[5];
   VkWriteDescriptorSet writes[5];
   VkDescriptorImageInfo infos[4];
   VkDescriptorBufferInfo const whole = {buffer, 0, VK_WHOLE_SIZE};
   for (uint32_t i = 0; i < 5; ++i) {
      VkDescriptorType const type = i ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
      bindings[i] = (VkDescriptorSetLayoutBinding){.binding = i, .descriptorType = type, .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT};
      writes[i] = (VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstBinding = i, .descriptorCount = 1, .descriptorType = type, .pBufferInfo = &whole};
      if (i == 0) continue;
      VkImageViewCreateInfo const vi = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = images[shown[i - 1].image], .viewType = shown[i - 1].type, .format = VK_FORMAT_R32_UINT, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, shown[i - 1].first, shown[i - 1].count}};
      infos[i - 1] = (VkDescriptorImageInfo){.imageLayout = VK_IMAGE_LAYOUT_GENERAL};
      MUST(vkCreateImageView(device, &vi, NULL, &infos[i - 1].imageView));
      writes[i].pImageInfo = &infos[i - 1];
   }
   VkDescriptorSetLayoutCreateInfo const sli = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 5, .pBindings = bindings};
   VkDescriptorSetLayout set_layout;
   MUST(vkCreateDescriptorSetLayout(device, &sli, NULL, &set_layout));
   VkDescriptorPoolSize const pool_sizes[2] = {{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 4}};
   VkDescriptorPoolCreateInfo const dpi = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 1, .poolSizeCount = 2, .pPoolSizes = pool_sizes};
   VkDescriptorPool descriptor_pool;
   MUST(vkCreateDescriptorPool(device, &dpi, NULL, &descriptor_pool));
   VkDescriptorSetAllocateInfo const dai = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = descriptor_pool, .descriptorSetCount = 1, .pSetLayouts = &set_layout};
   VkDescriptorSet set;
   MUST(vkAllocateDescriptorSets(device, &dai, &set));
   for (int i = 0; i < 5; ++i) writes[i].dstSet = set;
   vkUpdateDescriptorSets(device, 5, writes, 0, NULL);

   VkShaderModuleCreateInfo const smi = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = sizeof(comp_code), .pCode = comp_code};
   VkShaderModule module;
   MUST(vkCreateShaderModule(device, &smi, NULL, &module));
   VkPipelineLayoutCreateInfo const pli = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &set_layout};
   VkPipelineLayout layout;
   MUST(vkCreatePipelineLayout(device, &pli, NULL, &layout));
   VkComputePipelineCreateInfo const cpi = {.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = module, .pName = "main"}, .layout = layout};
   VkPipeline pipeline;
   MUST(vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &cpi, NULL, &pipeline));

   VkCommandPoolCreateInfo const pci = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
   VkCommandPool pool;
   MUST(vkCreateCommandPool(device, &pci, NULL, &pool));
   VkCommandBufferAllocateInfo const cai = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = pool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1};
   VkCommandBuffer cb;
   MUST(vkAllocateCommandBuffers(device, &cai, &cb));
   VkCommandBufferBeginInfo const begin = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
   MUST(vkBeginCommandBuffer(cb, &begin));
   vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
   vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &set, 0, NULL);
   VkImageMemoryBarrier barriers[2];
   for (int i = 0; i < 2; ++i) barriers[i] = (VkImageMemoryBarrier){.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_GENERAL, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = images[i], .subresourceRange = all};
   vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 2, barriers);
   VkBufferImageCopy region = {.bufferOffset = 4 * HELD, .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, LAYERS}, .imageExtent = {SIDE, SIDE, 1}};
   vkCmdCopyBufferToImage(cb, buffer, images[0], VK_IMAGE_LAYOUT_GENERAL, 1, &region);
   VkClearColorValue const nine = {.uint32 = {9, 0, 0, 0}};
   vkCmdClearColorImage(cb, images[1], VK_IMAGE_LAYOUT_GENERAL, &nine, 1, &all);
   VkMemoryBarrier barrier = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT};
   vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &barrier, 0, NULL, 0, NULL);
   vkCmdDispatch(cb, SIDE, SIDE, 6);
   barrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
   barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_HOST_READ_BIT;
   vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &barrier, 0, NULL, 0, NULL);
   region.bufferOffset = 4 * WRITTEN;
   vkCmdCopyImageToBuffer(cb, images[1], VK_IMAGE_LAYOUT_GENERAL, buffer, 1, &region);
   barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
   barrier.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
   vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &barrier, 0, NULL, 0, NULL);
   MUST(vkEndCommandBuffer(cb));
   VkSubmitInfo const submit = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cb};
   MUST(vkQueueSubmit(queue, 1, &submit, VK_NULL_HANDLE));
   MUST(vkQueueWaitIdle(queue));

   static struct { char const * name; uint32_t at, count, first, step; } const wanted[] = {
      {"read, a cube", 0, CUBE, 5000 + CUBE, 1},
      {"read, the second cube of an array", CUBE, CUBE, 5000 + 2 * CUBE, 1},
      {"written and read, a cube", 2 * CUBE, CUBE, 1000, 1},
      {"exchanged and added to, an array", 3 * CUBE, CUBE, 2000, 1},
      {"in the picture, the cube not written", WRITTEN, CUBE, 9, 0},
      {"in the picture, the cube written", WRITTEN + CUBE, CUBE, 1000, 1},
      {"in the picture, the array written", WRITTEN + 2 * CUBE, CUBE, 2500, 1}};
   int failures = 0;
   for (uint32_t t = 0; t < sizeof(wanted) / sizeof(wanted[0]); ++t) {
      int wrong = 0;
      for (uint32_t i = 0; i < wanted[t].count; ++i) {
         uint32_t const got = words[wanted[t].at + i], want = wanted[t].first + wanted[t].step * i;
         if (got != want && wrong++ < 4) printf("      face %u, %u,%u: %u, not %u\n", i / FACE, i % SIDE, i / SIDE % SIDE, got, want);
      }
      printf("%s  %s: %d of %u wrong\n", wrong ? "FAIL" : "ok  ", wanted[t].name, wrong, wanted[t].count);
      failures += wrong != 0;
   }
   uint32_t const * const sizes = &words[SIZES];
   int const sized = sizes[0] == SIDE && sizes[1] == SIDE && sizes[2] == 2 && sizes[3] == SIDE && sizes[4] == SIDE;
   printf("%s  sizes: array %u %u %u, cube %u %u\n", sized ? "ok  " : "FAIL", sizes[0], sizes[1], sizes[2], sizes[3], sizes[4]);
   failures += !sized;
   printf(failures ? "FAILED: %d\n" : "all passed\n", failures);
   return failures != 0;
}
