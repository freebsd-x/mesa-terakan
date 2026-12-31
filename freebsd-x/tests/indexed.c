/* Tries vkCmdDrawIndexedIndirect on the card (indices 100 to 105 from the seventh on, a vertex
 * offset of -100; the first six indices and a vertex index that isn't 0 to 5 draw nothing): the
 * draws of instances.c, their numbers read by the card
 * from a buffer, and one more whose instance count is 0 and which must draw nothing. Each draw has
 * a green of its own (a push constant), so every pixel says which draw made it; and a plain draw
 * comes first, with a first instance (7) that an indirect draw going by what is left over, not by
 * its buffer, would show.
 *   glslangValidator -V --vn vert_code -o instances_vert.h instances.vert   (and frag)
 *   cc -o indexed indexed.c -I/usr/local/include -L/usr/local/lib -lvulkan
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>
#include "indexed_vert.h"
#include "indirect_frag.h"

#define MUST(call) do { VkResult r_ = (call); if (r_ != VK_SUCCESS) { printf("FAIL  %s = %d\n", #call, r_); return 2; } } while (0)
enum { W = 8 };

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
   VkDeviceCreateInfo const dci = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qci};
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
   uint32_t draws[4][5] = {{6, 2, 6, (uint32_t)-100, 0}, {6, 2, 6, (uint32_t)-100, 5}, {6, 1, 6, (uint32_t)-100, 3}, {6, 0, 6, (uint32_t)-100, 2}};
   static uint16_t const indices[12] = {0, 0, 0, 0, 0, 0, 100, 101, 102, 103, 104, 105};
   VkBufferCreateInfo const ibi = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = sizeof(indices), .usage = VK_BUFFER_USAGE_INDEX_BUFFER_BIT};
   VkBuffer index_buffer;
   MUST(vkCreateBuffer(device, &ibi, NULL, &index_buffer));
   vkGetBufferMemoryRequirements(device, index_buffer, &req);
   mai.allocationSize = req.size;
   mai.memoryTypeIndex = memory_type(physical, req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
   VkDeviceMemory index_memory;
   MUST(vkAllocateMemory(device, &mai, NULL, &index_memory));
   MUST(vkBindBufferMemory(device, index_buffer, index_memory, 0));
   void * index_mapping;
   MUST(vkMapMemory(device, index_memory, 0, sizeof(indices), 0, &index_mapping));
   memcpy(index_mapping, indices, sizeof(indices));
   VkBufferCreateInfo const dbi = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = sizeof(draws), .usage = VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT};
   VkBuffer draws_buffer;
   MUST(vkCreateBuffer(device, &dbi, NULL, &draws_buffer));
   vkGetBufferMemoryRequirements(device, draws_buffer, &req);
   mai.allocationSize = req.size;
   mai.memoryTypeIndex = memory_type(physical, req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
   VkDeviceMemory draws_memory;
   MUST(vkAllocateMemory(device, &mai, NULL, &draws_memory));
   MUST(vkBindBufferMemory(device, draws_buffer, draws_memory, 0));
   void * draws_mapping;
   MUST(vkMapMemory(device, draws_memory, 0, sizeof(draws), 0, &draws_mapping));
   memcpy(draws_mapping, draws, sizeof(draws));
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
   GREEN(10);
   vkCmdBindIndexBuffer(cb, index_buffer, 0, VK_INDEX_TYPE_UINT16);
   vkCmdDrawIndexed(cb, 6, 1, 6, -100, 7);    /* instance 7 */
   for (uint32_t i = 0; i < 4; ++i) {
      GREEN(20 + 10 * i);
      vkCmdDrawIndexedIndirect(cb, draws_buffer, 20 * i, 1, 20);
   }
   GREEN(60);
   vkCmdDrawIndexed(cb, 6, 1, 6, -100, 4);    /* a plain draw after them: instance 4 */
   vkCmdEndRenderPass(cb);
   VkBufferImageCopy const region = {.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .imageExtent = {W, 1, 1}};
   vkCmdCopyImageToBuffer(cb, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buffer, 1, &region);
   MUST(vkEndCommandBuffer(cb));
   VkSubmitInfo const submit = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cb};
   MUST(vkQueueSubmit(queue, 1, &submit, VK_NULL_HANDLE));
   MUST(vkQueueWaitIdle(queue));

   unsigned char * pixels;
   MUST(vkMapMemory(device, buffer_memory, 0, W * 4, 0, (void **)&pixels));
   /* Column: the instance that is to be there and its draw's green (-1: left as cleared). */
   static int const want[W][2] = {{0, 20}, {1, 20}, {-1, 0}, {3, 40}, {4, 60}, {5, 30}, {6, 30}, {7, 10}};
   int failures = 0;
   for (int x = 0; x < W; ++x) {
      unsigned char const * p = pixels + 4 * x;
      int const cleared = p[0] == 0 && p[1] == 0 && p[2] == 255;
      int const ok = want[x][0] < 0 ? cleared : p[0] == want[x][0] && p[1] == want[x][1] && p[2] == 0;
      printf("%s  column %d: ", ok ? "ok  " : "FAIL", x);
      if (cleared) printf("nothing drawn"); else printf("instance %d of the draw with green %d", p[0], p[1]);
      if (!ok) { if (want[x][0] < 0) printf(" (wanted: nothing)"); else printf(" (wanted: instance %d, green %d)", want[x][0], want[x][1]); }
      printf("\n");
      failures += !ok;
   }
   printf(failures ? "FAILED: %d\n" : "all passed\n", failures);
   return failures != 0;
}
