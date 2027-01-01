/* Tries indirect compute dispatches with a group count of 0, which have to do nothing:
 * {0, 1, 1}, {1, 0, 1}, {1, 1, 0} and {0, 0, 0}, each between a direct and an indirect dispatch of 3
 * groups that have to come out right, and first {1, 1, 1} the same way, to compare with. Each in a
 * submission of its own; with ONLY=0 to 4, one alone.
 * (The card is given the 0 as it is: whether it minds is what this asks.)
 *   cc -o nothing nothing.c -I/usr/local/include -L/usr/local/lib -lvulkan
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>
#include "groups_comp.h"

#define MUST(call) do { VkResult r_ = (call); if (r_ != VK_SUCCESS) { printf("FAIL  %s = %d\n", #call, r_); return 2; } } while (0)
enum { SLOT = 8, SLOTS = 3, CASES = 5, WORDS = SLOT * SLOTS * CASES };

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

   /* The dwords written to, then the three group counts of the indirect dispatch. */
   VkDeviceSize const size = 4 * (WORDS + 4 * (CASES + 1));
   VkBufferCreateInfo const bci = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = size, .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT};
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
   static uint32_t const counts[CASES + 1][4] = {{1, 1, 1}, {0, 1, 1}, {1, 0, 1}, {1, 1, 0}, {0, 0, 0}, {3, 1, 1}};
   for (int i = 0; i < WORDS; ++i) words[i] = 7;
   memcpy(words + WORDS, counts, sizeof(counts));

   VkDescriptorSetLayoutBinding const binding = {.binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT};
   VkDescriptorSetLayoutCreateInfo const sli = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 1, .pBindings = &binding};
   VkDescriptorSetLayout set_layout;
   MUST(vkCreateDescriptorSetLayout(device, &sli, NULL, &set_layout));
   VkDescriptorPoolSize const pool_size = {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1};
   VkDescriptorPoolCreateInfo const dpi = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 1, .poolSizeCount = 1, .pPoolSizes = &pool_size};
   VkDescriptorPool descriptor_pool;
   MUST(vkCreateDescriptorPool(device, &dpi, NULL, &descriptor_pool));
   VkDescriptorSetAllocateInfo const dai = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = descriptor_pool, .descriptorSetCount = 1, .pSetLayouts = &set_layout};
   VkDescriptorSet set;
   MUST(vkAllocateDescriptorSets(device, &dai, &set));
   VkDescriptorBufferInfo const written = {buffer, 0, 4 * WORDS};
   VkWriteDescriptorSet const write = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = 0, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &written};
   vkUpdateDescriptorSets(device, 1, &write, 0, NULL);

   VkShaderModuleCreateInfo const smi = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = sizeof(comp_code), .pCode = comp_code};
   VkShaderModule module;
   MUST(vkCreateShaderModule(device, &smi, NULL, &module));
   VkPushConstantRange const range = {VK_SHADER_STAGE_COMPUTE_BIT, 0, 4};
   VkPipelineLayoutCreateInfo const pli = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &set_layout, .pushConstantRangeCount = 1, .pPushConstantRanges = &range};
   VkPipelineLayout layout;
   MUST(vkCreatePipelineLayout(device, &pli, NULL, &layout));
   VkComputePipelineCreateInfo const cpi = {.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .flags = VK_PIPELINE_CREATE_DISPATCH_BASE, .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = module, .pName = "main"}, .layout = layout};
   VkPipeline pipeline;
   MUST(vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &cpi, NULL, &pipeline));

   VkCommandPoolCreateInfo const pci = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
   VkCommandPool pool;
   MUST(vkCreateCommandPool(device, &pci, NULL, &pool));
   VkFenceCreateInfo const fci = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
   int const only = getenv("ONLY") != NULL ? atoi(getenv("ONLY")) : -1;
   int failures = 0;
   for (int c = 0; c < CASES; ++c) {
      if (only >= 0 && only != c) continue;
      VkCommandBufferAllocateInfo const cai = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = pool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1};
      VkCommandBuffer cb;
      MUST(vkAllocateCommandBuffers(device, &cai, &cb));
      VkCommandBufferBeginInfo const begin = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
      MUST(vkBeginCommandBuffer(cb, &begin));
      vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
      vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &set, 0, NULL);
      for (uint32_t s = 0; s < SLOTS; ++s) {
         uint32_t const slot = (c * SLOTS + s) * SLOT;
         vkCmdPushConstants(cb, layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, 4, &slot);
         if (s == 0) vkCmdDispatch(cb, 3, 1, 1);
         else vkCmdDispatchIndirect(cb, buffer, 4 * (WORDS + 4 * (s == 1 ? c : CASES)));
      }
      VkMemoryBarrier const b = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT};
      vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &b, 0, NULL, 0, NULL);
      MUST(vkEndCommandBuffer(cb));
      VkFence fence;
      MUST(vkCreateFence(device, &fci, NULL, &fence));
      VkSubmitInfo const submit = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cb};
      MUST(vkQueueSubmit(queue, 1, &submit, fence));
      VkResult const done = vkWaitForFences(device, 1, &fence, VK_TRUE, 10000000000ull);
      if (done != VK_SUCCESS) { printf("FAIL  {%u, %u, %u}: not finished after 10 s (%d)\n", counts[c][0], counts[c][1], counts[c][2], done); return 2; }

      static uint32_t const want[SLOTS][SLOT] = {{3100, 3101, 3102, 7, 7, 7, 7, 7}, {7, 7, 7, 7, 7, 7, 7, 7}, {3100, 3101, 3102, 7, 7, 7, 7, 7}};
      static char const * const names[SLOTS] = {"the direct one before", "itself", "the indirect one after"};
      for (int s = 0; s < SLOTS; ++s) {
         uint32_t const * const got = words + (c * SLOTS + s) * SLOT;
         static uint32_t const one[SLOT] = {1100, 7, 7, 7, 7, 7, 7, 7};
         int const ok = memcmp(got, c == 0 && s == 1 ? one : want[s], sizeof(want[s])) == 0;
         printf("%s  {%u, %u, %u}, %s:", ok ? "ok  " : "FAIL", counts[c][0], counts[c][1], counts[c][2], names[s]);
         for (int i = 0; i < SLOT; ++i) printf(" %u", got[i]);
         printf("\n");
         failures += !ok;
      }
      fflush(stdout);
   }
   printf(failures ? "FAILED: %d\n" : "all passed\n", failures);
   return failures != 0;
}
