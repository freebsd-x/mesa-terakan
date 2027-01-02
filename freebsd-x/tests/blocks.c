/* Tries reading each slice and row of blocks of compressed 3D pictures, stacks of pictures and cubes,
 * and copying them back, with various heights, with and without mip levels. Each block holds its slice and its row. Pictures of
 * RGBA8 with as many texels as the others have blocks are for comparison.
 *   glslangValidator -V --vn comp_code -o blocks_comp.h blocks.comp
 *   cc -o blocks blocks.c -I/usr/local/include -L/usr/local/lib -lvulkan
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>
#include "blocks_comp.h"

#define MUST(call) do { VkResult r_ = (call); if (r_ != VK_SUCCESS) { printf("FAIL  %s = %d\n", #call, r_); return 2; } } while (0)
enum { SLICES = 12, ROWS = 64, PART = SLICES * ROWS * 2, OUT = 3 * PART, DATA = 4 * 1024 * 1024 };
static struct { char const * name; VkFormat format; uint32_t bytes, side; } const formats[] = {
   {"BC1", VK_FORMAT_BC1_RGB_UNORM_BLOCK, 8, 4}, {"BC3", VK_FORMAT_BC3_UNORM_BLOCK, 16, 4}, {"RGBA8", VK_FORMAT_R8G8B8A8_UNORM, 4, 1}};
static uint32_t const widths[] = {51, 256}, heights[] = {17, 32, 33, 64, 65, 68, 97, 129, 160, 200, 252};
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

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
   VkPhysicalDeviceFeatures const features = {.textureCompressionBC = VK_TRUE, .imageCubeArray = VK_TRUE};
   VkDeviceCreateInfo const dci = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qci, .pEnabledFeatures = &features};
   VkDevice device;
   MUST(vkCreateDevice(physical, &dci, NULL, &device));
   VkQueue queue;
   vkGetDeviceQueue(device, 0, 0, &queue);

   /* What the shader put out, what is copied to the pictures, and what is copied back. */
   VkBuffer buffers[3];
   uint32_t * mapped[3];
   VkMemoryRequirements req;
   for (int i = 0; i < 3; ++i) {
      VkBufferCreateInfo const bci = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = i == 2 ? 3 * (DATA / 2) : i ? DATA : 4 * OUT, .usage = i == 2 ? VK_BUFFER_USAGE_TRANSFER_DST_BIT : i ? VK_BUFFER_USAGE_TRANSFER_SRC_BIT : VK_BUFFER_USAGE_STORAGE_BUFFER_BIT};
      MUST(vkCreateBuffer(device, &bci, NULL, &buffers[i]));
      vkGetBufferMemoryRequirements(device, buffers[i], &req);
      VkMemoryAllocateInfo const mai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = req.size, .memoryTypeIndex = memory_type(physical, req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)};
      VkDeviceMemory memory;
      MUST(vkAllocateMemory(device, &mai, NULL, &memory));
      MUST(vkBindBufferMemory(device, buffers[i], memory, 0));
      MUST(vkMapMemory(device, memory, 0, VK_WHOLE_SIZE, 0, (void **)&mapped[i]));
   }

   VkSamplerCreateInfo const sai = {.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
   VkSampler sampler;
   MUST(vkCreateSampler(device, &sai, NULL, &sampler));
   VkDescriptorSetLayoutBinding const bindings[4] = {
      {0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
      {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
      {2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
      {3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL}};
   VkDescriptorSetLayoutCreateInfo const sli = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 4, .pBindings = bindings};
   VkDescriptorSetLayout set_layout;
   MUST(vkCreateDescriptorSetLayout(device, &sli, NULL, &set_layout));
   VkDescriptorPoolSize const pool_sizes[2] = {{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1}, {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 3}};
   VkDescriptorPoolCreateInfo const dpi = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 1, .poolSizeCount = 2, .pPoolSizes = pool_sizes};
   VkDescriptorPool descriptor_pool;
   MUST(vkCreateDescriptorPool(device, &dpi, NULL, &descriptor_pool));
   VkDescriptorSetAllocateInfo const dai = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = descriptor_pool, .descriptorSetCount = 1, .pSetLayouts = &set_layout};
   VkDescriptorSet set;
   MUST(vkAllocateDescriptorSets(device, &dai, &set));

   VkShaderModuleCreateInfo const smi = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = sizeof(comp_code), .pCode = comp_code};
   VkShaderModule module;
   MUST(vkCreateShaderModule(device, &smi, NULL, &module));
   VkPushConstantRange const range = {VK_SHADER_STAGE_COMPUTE_BIT, 0, 12};
   VkPipelineLayoutCreateInfo const pli = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &set_layout, .pushConstantRangeCount = 1, .pPushConstantRanges = &range};
   VkPipelineLayout layout;
   MUST(vkCreatePipelineLayout(device, &pli, NULL, &layout));
   VkComputePipelineCreateInfo const cpi = {.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = module, .pName = "main"}, .layout = layout};
   VkPipeline pipeline;
   MUST(vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &cpi, NULL, &pipeline));

   VkCommandPoolCreateInfo const pci = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT};
   VkCommandPool pool;
   MUST(vkCreateCommandPool(device, &pci, NULL, &pool));
   VkCommandBufferAllocateInfo const cai = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = pool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1};
   VkCommandBuffer cb;
   MUST(vkAllocateCommandBuffers(device, &cai, &cb));

   int failures = 0, tried = 0;
   for (uint32_t f = 0; f < COUNT(formats); ++f)
   for (uint32_t w = 0; w < COUNT(widths); ++w)
   for (uint32_t h = 0; h < COUNT(heights); ++h)
   for (uint32_t mips = 0; mips < 2; ++mips) {
      uint32_t const side = formats[f].side, columns = (widths[w] + 3) / 4, rows = (heights[h] + 3) / 4;
      VkExtent3D const extent = side == 1 ? (VkExtent3D){columns, rows, 1} : (VkExtent3D){widths[w], heights[h], 1};
      uint32_t const size = side == 1 ? rows : heights[h];
      /* The second half is for the cubes, which are as wide as they are high. */
      for (uint32_t half = 0; half < 2; ++half)
      for (uint32_t z = 0; z < SLICES; ++z)
      for (uint32_t y = 0; y < rows; ++y)
      for (uint32_t x = 0; x < (half ? rows : columns); ++x) {
         uint8_t * const block = (uint8_t *)mapped[1] + half * (DATA / 2) + formats[f].bytes * ((z * rows + y) * (half ? rows : columns) + x);
         if (side == 1) {
            uint8_t const texel[4] = {(uint8_t)((z * 255 + 15) / 31), (uint8_t)((y * 255 + 31) / 63), 0, 255};
            memcpy(block, texel, 4);
         } else {
            /* One colour: the slice in the 5 bits of red, and the row in the 6 bits of green. */
            uint16_t const colour = (uint16_t)(z << 11 | y << 5);
            uint16_t const words[4] = {colour, colour, 0, 0}, opaque[4] = {0xffff, 0, 0, 0};
            if (formats[f].bytes == 16) memcpy(block, opaque, 8);
            memcpy(block + formats[f].bytes - 8, words, 8);
         }
      }
      for (uint32_t i = 0; i < OUT; ++i) mapped[0][i] = 0xffff;
      memset(mapped[2], 0x77, 3 * (DATA / 2));

      VkImage images[3];
      VkImageView views[3];
      VkDeviceMemory memories[3];
      VkImageMemoryBarrier barriers[3];
      VkDescriptorImageInfo infos[3];
      VkDescriptorBufferInfo const whole = {buffers[0], 0, VK_WHOLE_SIZE};
      VkWriteDescriptorSet writes[4] = {{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = 0, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &whole}};
      for (uint32_t i = 0; i < 3; ++i) {
         uint32_t const layers = i ? SLICES : 1;
         VkImageCreateInfo const im = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = i ? VK_IMAGE_TYPE_2D : VK_IMAGE_TYPE_3D, .format = formats[f].format, .flags = i == 2 ? VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT : 0, .extent = {i == 2 ? size : extent.width, extent.height, i ? 1 : SLICES}, .mipLevels = mips ? 3 : 1, .arrayLayers = layers, .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT};
         MUST(vkCreateImage(device, &im, NULL, &images[i]));
         vkGetImageMemoryRequirements(device, images[i], &req);
         VkMemoryAllocateInfo const imai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = req.size, .memoryTypeIndex = memory_type(physical, req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)};
         MUST(vkAllocateMemory(device, &imai, NULL, &memories[i]));
         MUST(vkBindImageMemory(device, images[i], memories[i], 0));
         VkImageSubresourceRange const all = {VK_IMAGE_ASPECT_COLOR_BIT, 0, im.mipLevels, 0, layers};
         VkImageViewCreateInfo const vi = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = images[i], .viewType = i == 2 ? VK_IMAGE_VIEW_TYPE_CUBE_ARRAY : i ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_3D, .format = formats[f].format, .subresourceRange = all};
         MUST(vkCreateImageView(device, &vi, NULL, &views[i]));
         infos[i] = (VkDescriptorImageInfo){sampler, views[i], VK_IMAGE_LAYOUT_GENERAL};
         writes[1 + i] = (VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = 1 + i, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &infos[i]};
         barriers[i] = (VkImageMemoryBarrier){.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_GENERAL, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = images[i], .subresourceRange = all};
      }
      vkUpdateDescriptorSets(device, 4, writes, 0, NULL);

      VkCommandBufferBeginInfo const begin = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
      MUST(vkBeginCommandBuffer(cb, &begin));
      vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 3, barriers);
      for (uint32_t i = 0; i < 3; ++i) {
         VkBufferImageCopy const region = {.bufferOffset = i == 2 ? DATA / 2 : 0, .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, i ? SLICES : 1}, .imageExtent = {i == 2 ? size : extent.width, extent.height, i ? 1 : SLICES}};
         vkCmdCopyBufferToImage(cb, buffers[1], images[i], VK_IMAGE_LAYOUT_GENERAL, 1, &region);
      }
      VkMemoryBarrier barrier = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT};
      vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &barrier, 0, NULL, 0, NULL);
      vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
      vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &set, 0, NULL);
      int32_t const push[3] = {(int32_t)side, (int32_t)columns - 1, (int32_t)size};
      vkCmdPushConstants(cb, layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, 12, push);
      vkCmdDispatch(cb, 2, rows, SLICES);
      for (uint32_t i = 0; i < 3; ++i) {
         VkBufferImageCopy const region = {.bufferOffset = i * (DATA / 2), .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, i ? SLICES : 1}, .imageExtent = {i == 2 ? size : extent.width, extent.height, i ? 1 : SLICES}};
         vkCmdCopyImageToBuffer(cb, images[i], VK_IMAGE_LAYOUT_GENERAL, buffers[2], 1, &region);
      }
      /* Read again, as copying reads the same memory in another format. Reads need no barriers. */
      VkMemoryBarrier const written = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT, .dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT};
      vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &written, 0, NULL, 0, NULL);
      vkCmdDispatch(cb, 2, rows, SLICES);
      barrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
      barrier.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
      vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &barrier, 0, NULL, 0, NULL);
      MUST(vkEndCommandBuffer(cb));
      VkSubmitInfo const submit = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cb};
      MUST(vkQueueSubmit(queue, 1, &submit, VK_NULL_HANDLE));
      MUST(vkQueueWaitIdle(queue));

      for (uint32_t i = 0; i < 3; ++i) {
         uint32_t wrong = 0;
         char first[200] = "";
         size_t used = 0;
         for (uint32_t z = 0; z < SLICES; ++z)
         for (uint32_t y = 0; y < rows; ++y)
         for (uint32_t x = 0; x < 2; ++x) {
            uint32_t const got = mapped[0][i * PART + z * 2 * ROWS + y * 2 + x];
            if (got == (z << 8 | y)) continue;
            /* The first row of some slices tells how far apart those read are. */
            if (x == 0 && (y == 0 || y == rows - 1) && used < 150) used += (size_t)snprintf(first + used, sizeof(first) - used, "  %u,%u gave %u,%u", z, y, got >> 8, got & 0xff);
            ++wrong;
         }
         uint32_t const part_bytes = formats[f].bytes * (i == 2 ? rows : columns) * rows;
         uint32_t wrong_back = 0;
         for (uint32_t z = 0; z < SLICES; ++z)
            wrong_back += memcmp((uint8_t *)mapped[2] + i * (DATA / 2) + z * part_bytes, (uint8_t *)mapped[1] + (i == 2 ? DATA / 2 : 0) + z * part_bytes, part_bytes) != 0;
         ++tried;
         failures += wrong != 0 || wrong_back != 0;
         if (wrong != 0 || wrong_back != 0 || getenv("SHOW") != NULL)
            printf("%s  %s, %s, %ux%u, %s: %u of %u wrong, %u slices copied back wrong%s\n", wrong || wrong_back ? "FAIL" : "ok  ", formats[f].name, i == 2 ? "cubes" : i ? "stack" : "3D", i == 2 ? size : extent.width, extent.height, mips ? "3 levels" : "1 level", wrong, 2 * rows * SLICES, wrong_back, first);
         vkDestroyImageView(device, views[i], NULL);
         vkDestroyImage(device, images[i], NULL);
         vkFreeMemory(device, memories[i], NULL);
      }
   }
   printf(failures ? "FAILED: %d of %d\n" : "all passed\n", failures, tried);
   return failures != 0;
}
