/* Tries indirect draws of no instances on the card: they must draw nothing. Seven draws, every other
 * one indexed, each of one column of an 8x1 picture, and a plain draw of the last column. The same
 * command buffer is submitted again and again, each time with other instance counts in the buffer
 * the card reads them from: 0 (nothing) or 1. With multiDrawIndirect it's one command for each kind.
 *   glslangValidator -V --vn vert_code -o instances_vert.h instances.vert   (and indirect.frag)
 *   cc -o none none.c -I/usr/local/include -L/usr/local/lib -lvulkan
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>
#include "instances_vert.h"
#include "indirect_frag.h"

#define MUST(call) do { VkResult r_ = (call); if (r_ != VK_SUCCESS) { printf("FAIL  %s = %d\n", #call, r_); return 2; } } while (0)
enum { W = 8, DRAWS = W - 1, STRIDE = 32 };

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
   /* (TRY_ON_CPU=1: the try itself, checked against a software driver.) */
   if (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU && getenv("TRY_ON_CPU") == NULL) { printf("FAIL  that is not the card\n"); return 2; }
   float const priority = 1.0f;
   VkDeviceQueueCreateInfo const qci = {.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueCount = 1, .pQueuePriorities = &priority};
   VkPhysicalDeviceFeatures can;
   vkGetPhysicalDeviceFeatures(physical, &can);
   VkPhysicalDeviceFeatures const features = {.drawIndirectFirstInstance = VK_TRUE, .multiDrawIndirect = can.multiDrawIndirect};
   if (!can.drawIndirectFirstInstance) { printf("FAIL  no drawIndirectFirstInstance\n"); return 2; }
   printf("draws in one command: %s\n", can.multiDrawIndirect ? "yes" : "no");
   VkDeviceCreateInfo const dci = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qci, .pEnabledFeatures = &features};
   VkDevice device;
   MUST(vkCreateDevice(physical, &dci, NULL, &device));
   VkQueue queue;
   vkGetDeviceQueue(device, 0, 0, &queue);

   VkFormat const format = VK_FORMAT_R8G8B8A8_UNORM;
   VkImageCreateInfo const imi = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = format, .extent = {W, 1, 1}, .mipLevels = 1, .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT};
   VkImage image;
   MUST(vkCreateImage(device, &imi, NULL, &image));
   VkMemoryRequirements req;
   vkGetImageMemoryRequirements(device, image, &req);
   VkMemoryAllocateInfo mai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = req.size, .memoryTypeIndex = memory_type(physical, req.memoryTypeBits, 0)};
   VkDeviceMemory image_memory;
   MUST(vkAllocateMemory(device, &mai, NULL, &image_memory));
   MUST(vkBindImageMemory(device, image, image_memory, 0));
   VkImageSubresourceRange const whole = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
   VkImageViewCreateInfo const vci = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = image, .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = format, .subresourceRange = whole};
   VkImageView view;
   MUST(vkCreateImageView(device, &vci, NULL, &view));

   VkBufferCreateInfo const bci = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = W * 4, .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT};
   VkBuffer buffer;
   MUST(vkCreateBuffer(device, &bci, NULL, &buffer));
   vkGetBufferMemoryRequirements(device, buffer, &req);
   mai.allocationSize = req.size;
   mai.memoryTypeIndex = memory_type(physical, req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
   VkDeviceMemory buffer_memory;
   MUST(vkAllocateMemory(device, &mai, NULL, &buffer_memory));
   MUST(vkBindBufferMemory(device, buffer, buffer_memory, 0));

   VkAttachmentDescription const attachment = {.format = format, .samples = VK_SAMPLE_COUNT_1_BIT, .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = VK_ATTACHMENT_STORE_OP_STORE, .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE, .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE, .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED, .finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL};
   VkAttachmentReference const ref = {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
   VkSubpassDescription const subpass = {.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS, .colorAttachmentCount = 1, .pColorAttachments = &ref};
   VkRenderPassCreateInfo const rpi = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, .attachmentCount = 1, .pAttachments = &attachment, .subpassCount = 1, .pSubpasses = &subpass};
   VkRenderPass pass;
   MUST(vkCreateRenderPass(device, &rpi, NULL, &pass));
   VkFramebufferCreateInfo const fbi = {.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, .renderPass = pass, .attachmentCount = 1, .pAttachments = &view, .width = W, .height = 1, .layers = 1};
   VkFramebuffer framebuffer;
   MUST(vkCreateFramebuffer(device, &fbi, NULL, &framebuffer));

   VkShaderModuleCreateInfo smi = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = sizeof(vert_code), .pCode = vert_code};
   VkShaderModule vert, frag;
   MUST(vkCreateShaderModule(device, &smi, NULL, &vert));
   smi.codeSize = sizeof(frag_code);
   smi.pCode = frag_code;
   MUST(vkCreateShaderModule(device, &smi, NULL, &frag));
   /* The draws, {vertices, instances, first vertex, first instance} or {indices, instances, first index,
    * vertex offset, first instance}, and after them the indices: 0 to 5. */
   struct { uint32_t draws[DRAWS][STRIDE / 4]; uint32_t indices[6]; } data = {0};
   for (uint32_t i = 0; i < DRAWS; ++i) {
      data.draws[i][0] = 6;
      data.draws[i][i % 2 ? 4 : 3] = i;
   }
   for (uint32_t i = 0; i < 6; ++i) data.indices[i] = i;
   VkBufferCreateInfo const dbi = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = sizeof(data), .usage = VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT};
   VkBuffer draws_buffer;
   MUST(vkCreateBuffer(device, &dbi, NULL, &draws_buffer));
   vkGetBufferMemoryRequirements(device, draws_buffer, &req);
   mai.allocationSize = req.size;
   mai.memoryTypeIndex = memory_type(physical, req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
   VkDeviceMemory draws_memory;
   MUST(vkAllocateMemory(device, &mai, NULL, &draws_memory));
   MUST(vkBindBufferMemory(device, draws_buffer, draws_memory, 0));
   void * mapping;
   MUST(vkMapMemory(device, draws_memory, 0, sizeof(data), 0, &mapping));
   uint32_t volatile (* const given)[STRIDE / 4] = mapping;
   memcpy(mapping, &data, sizeof(data));
   VkPushConstantRange const range = {VK_SHADER_STAGE_FRAGMENT_BIT, 0, 4};
   VkPipelineLayoutCreateInfo const pli = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .pushConstantRangeCount = 1, .pPushConstantRanges = &range};
   VkPipelineLayout layout;
   MUST(vkCreatePipelineLayout(device, &pli, NULL, &layout));
   VkPipelineShaderStageCreateInfo const stages[2] = {
      {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = vert, .pName = "main"},
      {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = frag, .pName = "main"}};
   VkPipelineVertexInputStateCreateInfo const vi = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
   VkPipelineInputAssemblyStateCreateInfo const ia = {.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
   VkViewport const viewport = {0, 0, W, 1, 0, 1};
   VkRect2D const scissor = {{0, 0}, {W, 1}};
   VkPipelineViewportStateCreateInfo const vp = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, .viewportCount = 1, .pViewports = &viewport, .scissorCount = 1, .pScissors = &scissor};
   VkPipelineRasterizationStateCreateInfo const rs = {.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, .polygonMode = VK_POLYGON_MODE_FILL, .cullMode = VK_CULL_MODE_NONE, .lineWidth = 1.0f};
   VkPipelineMultisampleStateCreateInfo const ms = {.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT};
   VkPipelineColorBlendAttachmentState const blend = {.colorWriteMask = 0xf};
   VkPipelineColorBlendStateCreateInfo const cbs = {.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, .attachmentCount = 1, .pAttachments = &blend};
   VkGraphicsPipelineCreateInfo const gpi = {.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .stageCount = 2, .pStages = stages, .pVertexInputState = &vi, .pInputAssemblyState = &ia, .pViewportState = &vp, .pRasterizationState = &rs, .pMultisampleState = &ms, .pColorBlendState = &cbs, .layout = layout, .renderPass = pass};
   VkPipeline pipeline;
   MUST(vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &gpi, NULL, &pipeline));

   VkCommandPoolCreateInfo const pci = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
   VkCommandPool pool;
   MUST(vkCreateCommandPool(device, &pci, NULL, &pool));
   VkCommandBufferAllocateInfo const cai = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = pool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1};
   VkCommandBuffer cb;
   MUST(vkAllocateCommandBuffers(device, &cai, &cb));
   VkCommandBufferBeginInfo const begin = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
   MUST(vkBeginCommandBuffer(cb, &begin));
   VkClearValue const clear = {.color = {.float32 = {0, 0, 1, 1}}};
   VkRenderPassBeginInfo const rbi = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, .renderPass = pass, .framebuffer = framebuffer, .renderArea = scissor, .clearValueCount = 1, .pClearValues = &clear};
   vkCmdBeginRenderPass(cb, &rbi, VK_SUBPASS_CONTENTS_INLINE);
   vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
   float green;
#define GREEN(value) do { green = (value) / 255.0f; vkCmdPushConstants(cb, layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, 4, &green); } while (0)
   vkCmdBindIndexBuffer(cb, draws_buffer, sizeof(data.draws), VK_INDEX_TYPE_UINT32);
   if (can.multiDrawIndirect) {
      GREEN(20);
      vkCmdDrawIndirect(cb, draws_buffer, 0, (DRAWS + 1) / 2, 2 * STRIDE);
      GREEN(30);
      vkCmdDrawIndexedIndirect(cb, draws_buffer, STRIDE, DRAWS / 2, 2 * STRIDE);
   } else {
      for (uint32_t i = 0; i < DRAWS; ++i) {
         GREEN(i % 2 ? 30 : 20);
         if (i % 2) vkCmdDrawIndexedIndirect(cb, draws_buffer, STRIDE * i, 1, STRIDE);
         else vkCmdDrawIndirect(cb, draws_buffer, STRIDE * i, 1, STRIDE);
      }
   }
   GREEN(60);
   vkCmdDraw(cb, 6, 1, 0, W - 1);
   vkCmdEndRenderPass(cb);
   VkBufferImageCopy const region = {.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .imageExtent = {W, 1, 1}};
   vkCmdCopyImageToBuffer(cb, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buffer, 1, &region);
   MUST(vkEndCommandBuffer(cb));
   VkSubmitInfo const submit = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cb};
   unsigned char * pixels;
   MUST(vkMapMemory(device, buffer_memory, 0, W * 4, 0, (void **)&pixels));
   /* Which draws have an instance, a bit each. */
   static unsigned const rounds[] = {0x7f, 0x00, 0x55, 0x2a, 0x7e, 0x3f, 0x08, 0x7f};
   int failures = 0;
   for (unsigned n_round = 0; n_round < sizeof(rounds) / sizeof(rounds[0]); ++n_round) {
      unsigned const drawn = rounds[n_round];
      for (uint32_t i = 0; i < DRAWS; ++i) given[i][1] = drawn >> i & 1;
      MUST(vkQueueSubmit(queue, 1, &submit, VK_NULL_HANDLE));
      MUST(vkQueueWaitIdle(queue));
      int wrong = 0;
      for (int x = 0; x < W; ++x) {
         unsigned char const * p = pixels + 4 * x;
         int const last = x == W - 1, wanted = last || (drawn >> x & 1);
         int const ok = wanted ? p[0] == x && p[1] == (last ? 60 : x % 2 ? 30 : 20) && p[2] == 0 : p[0] == 0 && p[1] == 0 && p[2] == 255;
         if (!ok) printf("FAIL  round %u, column %d: %d %d %d (wanted: %s)\n", n_round, x, p[0], p[1], p[2], wanted ? "drawn" : "nothing");
         wrong += !ok;
      }
      printf("%s  round %u: draws %02x\n", wrong ? "FAIL" : "ok  ", n_round, drawn);
      failures += wrong;
   }
   printf(failures ? "FAILED: %d\n" : "PASSED\n", failures);
   return failures != 0;
}
