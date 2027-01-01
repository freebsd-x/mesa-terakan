/* Tries a fragment shader that writes to the first and the third of three pictures, before and after a
 * compute program, on the card (Vulkan 1.0).
 *   cc -o gaps gaps.c -I/usr/local/include -L/usr/local/lib -lvulkan
 */
#include <string.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <vulkan/vulkan.h>
#include "gaps_vert.h"
#include "gaps_frag.h"
#include "shared_comp.h"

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

static int make_pass(VkRenderPass * out, VkAttachmentLoadOp load)
{
   VkAttachmentDescription a[3];
   VkAttachmentReference refs[3];
   for (uint32_t i = 0; i < 3; ++i) {
      a[i] = (VkAttachmentDescription){.format = FORMAT, .samples = VK_SAMPLE_COUNT_1_BIT, .loadOp = load, .storeOp = VK_ATTACHMENT_STORE_OP_STORE, .initialLayout = VK_IMAGE_LAYOUT_GENERAL, .finalLayout = VK_IMAGE_LAYOUT_GENERAL};
      refs[i] = (VkAttachmentReference){i, VK_IMAGE_LAYOUT_GENERAL};
   }
   VkSubpassDescription const sub = {.colorAttachmentCount = 3, .pColorAttachments = refs};
   VkRenderPassCreateInfo const rpci = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, .attachmentCount = 3, .pAttachments = a, .subpassCount = 1, .pSubpasses = &sub};
   MUST(vkCreateRenderPass(device, &rpci, NULL, out));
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
   VkPipelineColorBlendAttachmentState const ba[3] = {{.colorWriteMask = 0xf}, {.colorWriteMask = 0}, {.colorWriteMask = 0xf}};
   VkPipelineColorBlendStateCreateInfo const cb = {.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, .attachmentCount = 3, .pAttachments = ba};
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
   VkDeviceCreateInfo const dci = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qci};
   MUST(vkCreateDevice(physical, &dci, NULL, &device));
   VkQueue queue;
   vkGetDeviceQueue(device, 0, 0, &queue);

   VkDeviceSize const size = 4 * W * H * 3;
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

   memset(bytes, 7, size);
   VkBufferCreateInfo const sbci = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = 4 * 3 * 64 * 8, .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT};
   VkBuffer storage;
   MUST(vkCreateBuffer(device, &sbci, NULL, &storage));
   vkGetBufferMemoryRequirements(device, storage, &req);
   VkMemoryAllocateInfo const smai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = req.size, .memoryTypeIndex = memory_type(req.memoryTypeBits, 0)};
   VkDeviceMemory storage_memory;
   MUST(vkAllocateMemory(device, &smai, NULL, &storage_memory));
   MUST(vkBindBufferMemory(device, storage, storage_memory, 0));
   VkDescriptorSetLayoutBinding const sbind = {.binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT};
   VkDescriptorSetLayoutCreateInfo const sslci = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 1, .pBindings = &sbind};
   VkDescriptorSetLayout storage_set_layout;
   MUST(vkCreateDescriptorSetLayout(device, &sslci, NULL, &storage_set_layout));
   VkPipelineLayoutCreateInfo const splci = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &storage_set_layout};
   VkPipelineLayout compute_layout;
   MUST(vkCreatePipelineLayout(device, &splci, NULL, &compute_layout));
   VkDescriptorPoolSize const sps = {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1};
   VkDescriptorPoolCreateInfo const sdpci = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 1, .poolSizeCount = 1, .pPoolSizes = &sps};
   VkDescriptorPool storage_pool;
   MUST(vkCreateDescriptorPool(device, &sdpci, NULL, &storage_pool));
   VkDescriptorSetAllocateInfo const sdsai = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = storage_pool, .descriptorSetCount = 1, .pSetLayouts = &storage_set_layout};
   VkDescriptorSet storage_set;
   MUST(vkAllocateDescriptorSets(device, &sdsai, &storage_set));
   VkDescriptorBufferInfo const dbi = {storage, 0, VK_WHOLE_SIZE};
   VkWriteDescriptorSet const sw = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = storage_set, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &dbi};
   vkUpdateDescriptorSets(device, 1, &sw, 0, NULL);
   VkShaderModule compute;
   if (make_module(&compute, shared_comp, sizeof(shared_comp))) return 2;
   VkComputePipelineCreateInfo const cpi = {.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = compute, .pName = "main"}, .layout = compute_layout};
   VkPipeline dispatcher;
   MUST(vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &cpi, NULL, &dispatcher));

   VkShaderModule vert, frag;
   if (make_module(&vert, gaps_vert, sizeof(gaps_vert)) || make_module(&frag, gaps_frag, sizeof(gaps_frag))) return 2;
   VkPushConstantRange const push = {VK_SHADER_STAGE_FRAGMENT_BIT, 0, 4};
   VkPipelineLayoutCreateInfo const plci = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .pushConstantRangeCount = 1, .pPushConstantRanges = &push};
   VkPipelineLayout layout;
   MUST(vkCreatePipelineLayout(device, &plci, NULL, &layout));
   VkRenderPass pass[2];
   VkPipeline pipeline;
   if (make_pass(&pass[0], VK_ATTACHMENT_LOAD_OP_CLEAR) || make_pass(&pass[1], VK_ATTACHMENT_LOAD_OP_LOAD) || make_pipeline(&pipeline, layout, pass[0], vert, frag, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST, 1)) return 2;
   struct image pictures[3];
   VkImageView views[3];
   for (int i = 0; i < 3; ++i) { if (make_image(&pictures[i], VK_SAMPLE_COUNT_1_BIT)) return 2; views[i] = pictures[i].view; }
   VkFramebufferCreateInfo const fbci = {.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, .renderPass = pass[0], .attachmentCount = 3, .pAttachments = views, .width = W, .height = H, .layers = 1};
   VkFramebuffer fb;
   MUST(vkCreateFramebuffer(device, &fbci, NULL, &fb));
   VkCommandPoolCreateInfo const cpci = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
   VkCommandPool commands;
   MUST(vkCreateCommandPool(device, &cpci, NULL, &commands));
   VkCommandBufferAllocateInfo const cbai = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = commands, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1};
   VkCommandBuffer cb;
   MUST(vkAllocateCommandBuffers(device, &cbai, &cb));
   VkCommandBufferBeginInfo const begin = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
   MUST(vkBeginCommandBuffer(cb, &begin));
   for (int i = 0; i < 3; ++i) {
      VkImageMemoryBarrier const to = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT, .newLayout = VK_IMAGE_LAYOUT_GENERAL, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = pictures[i].image, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
      vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0, NULL, 1, &to);
   }
   VkClearValue const white[3] = {{.color = {.float32 = {1, 1, 1, 1}}}, {.color = {.float32 = {1, 1, 1, 1}}}, {.color = {.float32 = {1, 1, 1, 1}}}};
   for (int k = 0; k < 2; ++k) {
      float const again = (float)k;
      VkRenderPassBeginInfo const rbi = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, .renderPass = pass[k], .framebuffer = fb, .renderArea = {{0, 0}, {W, H}}, .clearValueCount = k ? 0 : 3, .pClearValues = white};
      vkCmdBeginRenderPass(cb, &rbi, VK_SUBPASS_CONTENTS_INLINE);
      vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
      vkCmdPushConstants(cb, layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, 4, &again);
      vkCmdDraw(cb, 3, 1, 0, 0);
      vkCmdEndRenderPass(cb);
      wait_for_all(cb);
      if (k == 0) {
         vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, dispatcher);
         vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, compute_layout, 0, 1, &storage_set, 0, NULL);
         vkCmdDispatch(cb, 3, 1, 1);
         wait_for_all(cb);
      }
   }
   for (uint32_t i = 0; i < 3; ++i) {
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
   for (int i = 0; i < 3; ++i) {
      int wrong = 0;
      for (int y = 0; y < H; ++y)
         for (int x = 0; x < W; ++x) {
            uint8_t const green = x < 16 ? 255 : 0;
            uint8_t const want[3][4] = {{255, green, 0, 255}, {255, 255, 255, 255}, {0, green, 255, 255}};
            uint8_t const * const got = bytes[i][y][x];
            if (memcmp(got, want[i], 4) != 0 && ++wrong <= 4) printf("      picture %d, pixel %d,%d: %d %d %d %d\n", i, x, y, got[0], got[1], got[2], got[3]);
         }
      printf("%s  picture %d: %d wrong\n", wrong ? "FAIL" : "ok  ", i, wrong);
      failed += wrong != 0;
   }
   printf(failed ? "FAILED\n" : "PASSED\n");
   return failed != 0;
}
