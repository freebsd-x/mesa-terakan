/* Tries workgroup shared memory on the card (Vulkan 1.0), and with it frexp and packing: three
 * groups of 64, each reading what its others wrote.
 *   cc -o shared shared.c -I/usr/local/include -L/usr/local/lib -lvulkan -lm
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>
#include "shared_comp.h"

#define MUST(call) do { VkResult r_ = (call); if (r_ != VK_SUCCESS) { printf("FAIL  %s = %d\n", #call, r_); return 2; } } while (0)
enum { GROUPS = 3, EACH = 64, WORDS = 8 };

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

   VkDeviceSize const size = 4 * GROUPS * EACH * WORDS;
   VkBufferCreateInfo const bci = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = size, .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT};
   VkBuffer buffer;
   MUST(vkCreateBuffer(device, &bci, NULL, &buffer));
   VkMemoryRequirements req;
   vkGetBufferMemoryRequirements(device, buffer, &req);
   VkMemoryAllocateInfo const mai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = req.size, .memoryTypeIndex = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)};
   VkDeviceMemory memory;
   MUST(vkAllocateMemory(device, &mai, NULL, &memory));
   MUST(vkBindBufferMemory(device, buffer, memory, 0));
   uint32_t (*words)[EACH][WORDS];
   MUST(vkMapMemory(device, memory, 0, size, 0, (void **)&words));
   memset(words, 7, size);
   VkShaderModuleCreateInfo const smci = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = sizeof(shared_comp), .pCode = shared_comp};
   VkShaderModule module;
   MUST(vkCreateShaderModule(device, &smci, NULL, &module));
   VkDescriptorSetLayoutBinding const bind = {.binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT};
   VkDescriptorSetLayoutCreateInfo const slci = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 1, .pBindings = &bind};
   VkDescriptorSetLayout set_layout;
   MUST(vkCreateDescriptorSetLayout(device, &slci, NULL, &set_layout));
   VkPipelineLayoutCreateInfo const plci = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &set_layout};
   VkPipelineLayout layout;
   MUST(vkCreatePipelineLayout(device, &plci, NULL, &layout));
   VkComputePipelineCreateInfo const cpi = {.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = module, .pName = "main"}, .layout = layout};
   VkPipeline pipeline;
   MUST(vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &cpi, NULL, &pipeline));
   VkDescriptorPoolSize const ps = {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1};
   VkDescriptorPoolCreateInfo const dpci = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 1, .poolSizeCount = 1, .pPoolSizes = &ps};
   VkDescriptorPool pool;
   MUST(vkCreateDescriptorPool(device, &dpci, NULL, &pool));
   VkDescriptorSetAllocateInfo const dsai = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = pool, .descriptorSetCount = 1, .pSetLayouts = &set_layout};
   VkDescriptorSet set;
   MUST(vkAllocateDescriptorSets(device, &dsai, &set));
   VkDescriptorBufferInfo const dbi = {buffer, 0, VK_WHOLE_SIZE};
   VkWriteDescriptorSet const w = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &dbi};
   vkUpdateDescriptorSets(device, 1, &w, 0, NULL);
   VkCommandPoolCreateInfo const cpci = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
   VkCommandPool commands;
   MUST(vkCreateCommandPool(device, &cpci, NULL, &commands));
   VkCommandBufferAllocateInfo const cbai = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = commands, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1};
   VkCommandBuffer cb;
   MUST(vkAllocateCommandBuffers(device, &cbai, &cb));
   VkCommandBufferBeginInfo const begin = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
   MUST(vkBeginCommandBuffer(cb, &begin));
   vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
   vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &set, 0, NULL);
   vkCmdDispatch(cb, GROUPS, 1, 1);
   VkMemoryBarrier const b = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT};
   vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &b, 0, NULL, 0, NULL);
   MUST(vkEndCommandBuffer(cb));
   VkFenceCreateInfo const fci = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
   VkFence fence;
   MUST(vkCreateFence(device, &fci, NULL, &fence));
   VkSubmitInfo const si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cb};
   MUST(vkQueueSubmit(queue, 1, &si, fence));
   VkResult const done = vkWaitForFences(device, 1, &fence, VK_TRUE, 10000000000ull);
   if (done != VK_SUCCESS) { printf("FAIL  it isn't finished after 10 s (%d)\n", done); return 2; }
   static char const * const names[WORDS] = {"another's words", "another's vec4", "a shared sum", "a shared maximum", "frexp: the fraction", "frexp: the exponent", "packHalf2x16", "packUnorm4x8"};
   /* 1, 2 and 3 negated as half floats. */
   static uint32_t const halves[GROUPS] = {0xbc00, 0xc000, 0xc200};
   int wrong[WORDS] = {0}, failed = 0;
   for (uint32_t g = 0; g < GROUPS; ++g)
      for (uint32_t i = 0; i < EACH; ++i) {
         uint32_t const other = EACH - 1 - i;
         int e;
         float const f = frexpf((i + 1) * 0.75f, &e);
         uint32_t half = 0;
         if (i != 0) { int he; float const m = frexpf(i * 0.5f, &he); half = (uint32_t)(he - 1 + 15) << 10 | (uint32_t)((m * 2 - 1) * 1024); }
         uint32_t want[WORDS] = {g * 10000 + other * 16 + (i & 15), 3 * other + 300 + g, EACH * (EACH + 1) / 2, 63, 0, (uint32_t)e, half | halves[g] << 16, i | 0xff00u | g << 24};
         memcpy(&want[4], &f, 4);
         for (int k = 0; k < WORDS; ++k)
            if (words[g][i][k] != want[k] && ++wrong[k] <= 3) printf("      %s, group %u, invocation %u: %08x, not %08x\n", names[k], g, i, words[g][i][k], want[k]);
      }
   for (int k = 0; k < WORDS; ++k) { printf("%s  %s: %d wrong\n", wrong[k] ? "FAIL" : "ok  ", names[k], wrong[k]); failed += wrong[k] != 0; }
   printf(failed ? "FAILED\n" : "PASSED\n");
   return failed != 0;
}
