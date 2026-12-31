/* Tries multiview on the card: a picture of 4x1 with three layers, all white at first; then a
 * render pass with views 0 and 2, cleared blue, in which one draw (first instance 1) fills the
 * column "view + instance" with the view in red, and vkCmdClearAttachments makes column 0 red.
 * Layer 1 is not a view and must stay white. An occlusion query around the draw takes two queries
 * (one for each view): both must become available. With MSAA=1 the pass draws to a picture of four
 * samples a pixel that is resolved into the one read back, view by view.
 *   glslangValidator -V --vn vert_code -o views_vert.h views.vert   (and frag)
 *   cc -o views views.c -I/usr/local/include -L/usr/local/lib -lvulkan
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>
#include "views_vert.h"
#include "views_frag.h"

#define MUST(call) do { VkResult r_ = (call); if (r_ != VK_SUCCESS) { printf("FAIL  %s = %d\n", #call, r_); return 2; } } while (0)
enum { W = 4, LAYERS = 3 };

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
   char const * const instance_extensions[] = {"VK_KHR_get_physical_device_properties2"};
   VkInstanceCreateInfo const ici = {.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app, .enabledExtensionCount = 1, .ppEnabledExtensionNames = instance_extensions};
   VkInstance instance;
   MUST(vkCreateInstance(&ici, NULL, &instance));
   uint32_t n = 1;
   VkPhysicalDevice physical;
   VkResult const found = vkEnumeratePhysicalDevices(instance, &n, &physical);
   if ((found != VK_SUCCESS && found != VK_INCOMPLETE) || n == 0) { printf("FAIL  no device\n"); return 2; }
   VkPhysicalDeviceProperties props;
   vkGetPhysicalDeviceProperties(physical, &props);
   int const msaa = getenv("MSAA") != NULL;
   printf("device: %s%s\n", props.deviceName, msaa ? " (four samples, resolved)" : "");
   /* (TRY_ON_CPU=1: the try itself, checked against a software driver.) */
   if (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU && getenv("TRY_ON_CPU") == NULL) { printf("FAIL  that is not the card\n"); return 2; }
   float const priority = 1.0f;
   VkDeviceQueueCreateInfo const qci = {.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueCount = 1, .pQueuePriorities = &priority};
   VkPhysicalDeviceMultiviewFeatures multiview = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MULTIVIEW_FEATURES};
   VkPhysicalDeviceFeatures2 features = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &multiview};
   PFN_vkGetPhysicalDeviceFeatures2KHR const get_features = (PFN_vkGetPhysicalDeviceFeatures2KHR)vkGetInstanceProcAddr(instance, "vkGetPhysicalDeviceFeatures2KHR");
   if (get_features == NULL) { printf("FAIL  no vkGetPhysicalDeviceFeatures2KHR\n"); return 2; }
   get_features(physical, &features);
   if (!multiview.multiview) { printf("FAIL  the driver has no multiview\n"); return 2; }
   multiview.multiviewGeometryShader = multiview.multiviewTessellationShader = VK_FALSE;
   char const * const device_extensions[] = {"VK_KHR_multiview"};
   VkDeviceCreateInfo const dci = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .pNext = &multiview, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qci, .enabledExtensionCount = 1, .ppEnabledExtensionNames = device_extensions};
   VkDevice device;
   MUST(vkCreateDevice(physical, &dci, NULL, &device));
   VkQueue queue;
   vkGetDeviceQueue(device, 0, 0, &queue);

   VkFormat const format = VK_FORMAT_R8G8B8A8_UNORM;
   VkImageCreateInfo const imi = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = format, .extent = {W, 1, 1}, .mipLevels = 1, .arrayLayers = LAYERS, .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT};
   VkImage image;
   MUST(vkCreateImage(device, &imi, NULL, &image));
   VkMemoryRequirements req;
   vkGetImageMemoryRequirements(device, image, &req);
   VkMemoryAllocateInfo mai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = req.size, .memoryTypeIndex = memory_type(physical, req.memoryTypeBits, 0)};
   VkDeviceMemory image_memory;
   MUST(vkAllocateMemory(device, &mai, NULL, &image_memory));
   MUST(vkBindImageMemory(device, image, image_memory, 0));
   VkImageSubresourceRange const whole = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, LAYERS};
   VkImageViewCreateInfo const vci = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = image, .viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY, .format = format, .subresourceRange = whole};
   VkImageView view;
   VkImageView ms_view = VK_NULL_HANDLE;
   if (msaa) {
      VkImageCreateInfo msi = imi;
      msi.samples = VK_SAMPLE_COUNT_4_BIT;
      msi.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
      VkImage ms_image;
      MUST(vkCreateImage(device, &msi, NULL, &ms_image));
      vkGetImageMemoryRequirements(device, ms_image, &req);
      mai.allocationSize = req.size;
      mai.memoryTypeIndex = memory_type(physical, req.memoryTypeBits, 0);
      VkDeviceMemory ms_memory;
      MUST(vkAllocateMemory(device, &mai, NULL, &ms_memory));
      MUST(vkBindImageMemory(device, ms_image, ms_memory, 0));
      VkImageViewCreateInfo mvc = vci;
      mvc.image = ms_image;
      MUST(vkCreateImageView(device, &mvc, NULL, &ms_view));
   }
   MUST(vkCreateImageView(device, &vci, NULL, &view));

   VkBufferCreateInfo const bci = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = W * 4 * LAYERS, .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT};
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
   /* All the layers white, without views. */
   VkAttachmentDescription white_attachment = attachment;
   white_attachment.finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
   VkRenderPassCreateInfo const wpi = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, .attachmentCount = 1, .pAttachments = &white_attachment, .subpassCount = 1, .pSubpasses = &subpass};
   VkRenderPass white_pass;
   MUST(vkCreateRenderPass(device, &wpi, NULL, &white_pass));
   VkFramebufferCreateInfo const wfi = {.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, .renderPass = white_pass, .attachmentCount = 1, .pAttachments = &view, .width = W, .height = 1, .layers = LAYERS};
   VkFramebuffer white_framebuffer;
   MUST(vkCreateFramebuffer(device, &wfi, NULL, &white_framebuffer));
   /* Views 0 and 2. */
   uint32_t const view_mask = 0x5;
   VkRenderPassMultiviewCreateInfo const mvi = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_MULTIVIEW_CREATE_INFO, .subpassCount = 1, .pViewMasks = &view_mask, .correlationMaskCount = 1, .pCorrelationMasks = &view_mask};
   VkAttachmentDescription views_attachments[2] = {attachment, attachment};
   VkAttachmentReference const resolve_ref = {1, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
   VkSubpassDescription views_subpass = subpass;
   if (msaa) {
      /* 0: what is drawn to; 1: the picture read back, which it is resolved into. */
      views_attachments[0].samples = VK_SAMPLE_COUNT_4_BIT;
      views_attachments[0].storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
      views_attachments[0].finalLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
      views_attachments[1].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
      views_attachments[1].initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
      views_subpass.pResolveAttachments = &resolve_ref;
   } else {
      views_attachments[0].initialLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
   }
   VkRenderPassCreateInfo const rpi = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, .pNext = &mvi, .attachmentCount = msaa ? 2 : 1, .pAttachments = views_attachments, .subpassCount = 1, .pSubpasses = &views_subpass};
   VkRenderPass pass;
   MUST(vkCreateRenderPass(device, &rpi, NULL, &pass));
   VkImageView const framebuffer_views[2] = {msaa ? ms_view : view, view};
   VkFramebufferCreateInfo const fbi = {.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, .renderPass = pass, .attachmentCount = msaa ? 2 : 1, .pAttachments = framebuffer_views, .width = W, .height = 1, .layers = 1};
   VkFramebuffer framebuffer;
   MUST(vkCreateFramebuffer(device, &fbi, NULL, &framebuffer));
   VkQueryPoolCreateInfo const qpi = {.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, .queryType = VK_QUERY_TYPE_OCCLUSION, .queryCount = 2};
   VkQueryPool queries;
   MUST(vkCreateQueryPool(device, &qpi, NULL, &queries));

   VkShaderModuleCreateInfo smi = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = sizeof(vert_code), .pCode = vert_code};
   VkShaderModule vert, frag;
   MUST(vkCreateShaderModule(device, &smi, NULL, &vert));
   smi.codeSize = sizeof(frag_code);
   smi.pCode = frag_code;
   MUST(vkCreateShaderModule(device, &smi, NULL, &frag));
   VkPipelineLayoutCreateInfo const pli = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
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
   VkPipelineMultisampleStateCreateInfo const ms = {.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, .rasterizationSamples = msaa ? VK_SAMPLE_COUNT_4_BIT : VK_SAMPLE_COUNT_1_BIT};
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
   vkCmdResetQueryPool(cb, queries, 0, 2);
   VkClearValue const white = {.color = {.float32 = {1, 1, 1, 1}}};
   VkRenderPassBeginInfo const wbi = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, .renderPass = white_pass, .framebuffer = white_framebuffer, .renderArea = scissor, .clearValueCount = 1, .pClearValues = &white};
   vkCmdBeginRenderPass(cb, &wbi, VK_SUBPASS_CONTENTS_INLINE);
   vkCmdEndRenderPass(cb);
   VkClearValue const clear[2] = {{.color = {.float32 = {0, 0, 1, 1}}}, {.color = {.float32 = {0, 0, 1, 1}}}};
   VkRenderPassBeginInfo const rbi = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, .renderPass = pass, .framebuffer = framebuffer, .renderArea = scissor, .clearValueCount = msaa ? 2 : 1, .pClearValues = clear};
   vkCmdBeginRenderPass(cb, &rbi, VK_SUBPASS_CONTENTS_INLINE);
   vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
   vkCmdBeginQuery(cb, queries, 0, 0);
   vkCmdDraw(cb, 6, 1, 0, 1);    /* view 0: column 1; view 2: column 3 */
   vkCmdEndQuery(cb, queries, 0);
   VkClearAttachment const red = {.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT, .colorAttachment = 0, .clearValue = {.color = {.float32 = {1, 0, 0, 1}}}};
   VkClearRect const first_column = {.rect = {{0, 0}, {1, 1}}, .baseArrayLayer = 0, .layerCount = 1};
   vkCmdClearAttachments(cb, 1, &red, 1, &first_column);
   vkCmdEndRenderPass(cb);
   VkBufferImageCopy const region = {.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, LAYERS}, .imageExtent = {W, 1, 1}};
   vkCmdCopyImageToBuffer(cb, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buffer, 1, &region);
   MUST(vkEndCommandBuffer(cb));
   VkSubmitInfo const submit = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cb};
   MUST(vkQueueSubmit(queue, 1, &submit, VK_NULL_HANDLE));
   MUST(vkQueueWaitIdle(queue));

   unsigned char * pixels;
   MUST(vkMapMemory(device, buffer_memory, 0, W * 4 * LAYERS, 0, (void **)&pixels));
   static unsigned char const want[LAYERS][W][3] = {
      {{255, 0, 0}, {0, 255, 0}, {0, 0, 255}, {0, 0, 255}},
      {{255, 255, 255}, {255, 255, 255}, {255, 255, 255}, {255, 255, 255}},
      {{255, 0, 0}, {0, 0, 255}, {0, 0, 255}, {2, 255, 0}}};
   static char const * const what[LAYERS][W] = {
      {"cleared red in the pass", "drawn by view 0", "the pass's blue", "the pass's blue"},
      {"white: not a view", "white: not a view", "white: not a view", "white: not a view"},
      {"cleared red in the pass", "the pass's blue", "the pass's blue", "drawn by view 2"}};
   int failures = 0;
   for (int layer = 0; layer < LAYERS; ++layer) {
      for (int x = 0; x < W; ++x) {
         unsigned char const * p = pixels + 4 * (W * layer + x);
         int const ok = memcmp(p, want[layer][x], 3) == 0;
         printf("%s  layer %d column %d: %3d %3d %3d  (%s)\n", ok ? "ok  " : "FAIL", layer, x, p[0], p[1], p[2], what[layer][x]);
         failures += !ok;
      }
   }
   struct { uint32_t count, available; } results[2] = {{0, 0}, {0, 0}};
   VkResult const got = vkGetQueryPoolResults(device, queries, 0, 2, sizeof(results), results, sizeof(results[0]), VK_QUERY_RESULT_WITH_AVAILABILITY_BIT);
   int const queries_ok = (got == VK_SUCCESS || got == VK_NOT_READY) && results[0].available && results[1].available && results[0].count + results[1].count != 0;
   printf("%s  the query's two queries: %u (available: %u) and %u (available: %u); wanted both available, something counted\n", queries_ok ? "ok  " : "FAIL", results[0].count, results[0].available, results[1].count, results[1].available);
   failures += !queries_ok;
   printf(failures ? "FAILED: %d\n" : "all passed\n", failures);
   return failures != 0;
}
