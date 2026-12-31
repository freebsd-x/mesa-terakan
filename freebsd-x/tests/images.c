/* Tries images and texel buffers read back in the shader that writes them on the card (needs compute
 * let through by the kernel driver), with 4 components, and an atomic on an image.
 *   glslangValidator -V --vn comp_code -o images_comp.h images.comp
 *   cc -o images images.c -I/usr/local/include -L/usr/local/lib -lvulkan
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>
#include "images_comp.h"

#define MUST(call) do { VkResult r_ = (call); if (r_ != VK_SUCCESS) { printf("FAIL  %s = %d\n", #call, r_); return 2; } } while (0)
enum { WORDS = 72, TEXELS = 256, WIDTH = 8, HEIGHT = 4 };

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
   char const * const instance_extensions[] = {"VK_KHR_device_group_creation"};
   VkInstanceCreateInfo const ici = {.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app, .enabledExtensionCount = 1, .ppEnabledExtensionNames = instance_extensions};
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
   char const * const device_extensions[] = {"VK_KHR_device_group"};
   VkDeviceCreateInfo const dci = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qci, .enabledExtensionCount = 1, .ppEnabledExtensionNames = device_extensions};
   VkDevice device;
   MUST(vkCreateDevice(physical, &dci, NULL, &device));
   VkQueue queue;
   vkGetDeviceQueue(device, 0, 0, &queue);

   /* The dwords written to, then, at TEXELS dwords, the texel buffer's. */
   VkDeviceSize const size = 4 * (TEXELS + 16);
   VkBufferCreateInfo const bci = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = size, .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_STORAGE_TEXEL_BUFFER_BIT};
   VkBuffer buffer;
   MUST(vkCreateBuffer(device, &bci, NULL, &buffer));
   VkMemoryRequirements req;
   vkGetBufferMemoryRequirements(device, buffer, &req);
   VkMemoryAllocateInfo const mai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = req.size, .memoryTypeIndex = memory_type(physical, req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)};
   VkDeviceMemory memory;
   MUST(vkAllocateMemory(device, &mai, NULL, &memory));
   MUST(vkBindBufferMemory(device, buffer, memory, 0));
   uint32_t * words;
   MUST(vkMapMemory(device, memory, 0, size, 0, (void **)&words));
   for (int i = 0; i < TEXELS + 16; ++i) words[i] = 7;

   VkFormat const formats[2] = {VK_FORMAT_R32G32B32A32_UINT, VK_FORMAT_R32_UINT};
   VkImage images[2];
   VkImageView views[2];
   VkImageSubresourceRange const all = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
   for (int i = 0; i < 2; ++i) {
      VkImageCreateInfo const im = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = formats[i], .extent = {WIDTH, HEIGHT, 1}, .mipLevels = 1, .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT};
      MUST(vkCreateImage(device, &im, NULL, &images[i]));
      vkGetImageMemoryRequirements(device, images[i], &req);
      VkMemoryAllocateInfo const imai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = req.size, .memoryTypeIndex = memory_type(physical, req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)};
      VkDeviceMemory image_memory;
      MUST(vkAllocateMemory(device, &imai, NULL, &image_memory));
      MUST(vkBindImageMemory(device, images[i], image_memory, 0));
      VkImageViewCreateInfo const vi = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = images[i], .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = formats[i], .subresourceRange = all};
      MUST(vkCreateImageView(device, &vi, NULL, &views[i]));
   }
   VkBufferViewCreateInfo const bvi = {.sType = VK_STRUCTURE_TYPE_BUFFER_VIEW_CREATE_INFO, .buffer = buffer, .format = formats[0], .offset = 4 * TEXELS, .range = 4 * 16};
   VkBufferView texels;
   MUST(vkCreateBufferView(device, &bvi, NULL, &texels));

   VkDescriptorSetLayoutBinding const bindings[4] = {
      {.binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT},
      {.binding = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT},
      {.binding = 2, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER, .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT},
      {.binding = 3, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT}};
   VkDescriptorSetLayoutCreateInfo const sli = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 4, .pBindings = bindings};
   VkDescriptorSetLayout set_layout;
   MUST(vkCreateDescriptorSetLayout(device, &sli, NULL, &set_layout));
   VkDescriptorPoolSize const pool_sizes[3] = {{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 2}, {VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER, 1}};
   VkDescriptorPoolCreateInfo const dpi = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 1, .poolSizeCount = 3, .pPoolSizes = pool_sizes};
   VkDescriptorPool descriptor_pool;
   MUST(vkCreateDescriptorPool(device, &dpi, NULL, &descriptor_pool));
   VkDescriptorSetAllocateInfo const dai = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = descriptor_pool, .descriptorSetCount = 1, .pSetLayouts = &set_layout};
   VkDescriptorSet set;
   MUST(vkAllocateDescriptorSets(device, &dai, &set));
   VkDescriptorBufferInfo const written = {buffer, 0, 4 * WORDS};
   VkDescriptorImageInfo const image_infos[2] = {{.imageView = views[0], .imageLayout = VK_IMAGE_LAYOUT_GENERAL}, {.imageView = views[1], .imageLayout = VK_IMAGE_LAYOUT_GENERAL}};
   VkWriteDescriptorSet const writes[4] = {
      {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = 0, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &written},
      {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = 1, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, .pImageInfo = &image_infos[0]},
      {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = 2, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER, .pTexelBufferView = &texels},
      {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = 3, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, .pImageInfo = &image_infos[1]}};
   vkUpdateDescriptorSets(device, 4, writes, 0, NULL);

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
   for (int i = 0; i < 2; ++i) barriers[i] = (VkImageMemoryBarrier){.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_GENERAL, .image = images[i], .subresourceRange = all};
   vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 2, barriers);
   VkClearColorValue const zero = {.uint32 = {0, 0, 0, 0}};
   for (int i = 0; i < 2; ++i) {
      vkCmdClearColorImage(cb, images[i], VK_IMAGE_LAYOUT_GENERAL, &zero, 1, &all);
      barriers[i].srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
      barriers[i].dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
      barriers[i].oldLayout = VK_IMAGE_LAYOUT_GENERAL;
   }
   vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, NULL, 0, NULL, 2, barriers);
   vkCmdDispatch(cb, 1, 1, 1);
   VkMemoryBarrier const to_host = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT};
   vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &to_host, 0, NULL, 0, NULL);
   MUST(vkEndCommandBuffer(cb));
   VkSubmitInfo const submit = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cb};
   MUST(vkQueueSubmit(queue, 1, &submit, VK_NULL_HANDLE));
   MUST(vkQueueWaitIdle(queue));

   static char const * const names[4] = {"image, own", "image, neighbour's", "texel buffer, own", "texel buffer, neighbour's"};
   int failures = 0;
   uint32_t given = 0;
   for (uint32_t i = 0; i < 4; ++i) {
      for (uint32_t k = 0; k < 4; ++k) {
         uint32_t const * const w = &words[16 * i + 4 * k];
         uint32_t const base = (k < 2 ? 100 : 500) + (k & 1 ? i ^ 1 : i);
         int const ok = w[0] == base && w[1] == base + 100 && w[2] == base + 200 && w[3] == base + 300;
         printf("%s  invocation %u, %s: %u %u %u %u (wanted %u %u %u %u)\n", ok ? "ok  " : "FAIL", i, names[k], w[0], w[1], w[2], w[3], base, base + 100, base + 200, base + 300);
         failures += !ok;
      }
      if (words[64 + i] < 4) given |= 1u << words[64 + i];
   }
   int const counted = given == 0xf && words[68] == 4 && words[69] == 4 && words[70] == 4 && words[71] == 4;
   printf("%s  image atomic gave %u %u %u %u (wanted 0 to 3, in any order), count read %u %u %u %u (wanted 4)\n", counted ? "ok  " : "FAIL", words[64], words[65], words[66], words[67], words[68], words[69], words[70], words[71]);
   failures += !counted;
   int landed = 1;
   for (uint32_t i = 0; i < 16; ++i) landed &= words[TEXELS + i] == 500 + 100 * (i % 4) + i / 4;
   printf("%s  the texel buffer holds what was written\n", landed ? "ok  " : "FAIL");
   failures += !landed;
   printf(failures ? "FAILED: %d\n" : "all passed\n", failures);
   return failures != 0;
}
