/* Tries input attachments on the card (Vulkan 1.0): the second subpass reads the pixels that the
 * first one drew, and writes them with their channels in another order.
 *   cc -o inputs inputs.c -I/usr/local/include -L/usr/local/lib -lvulkan
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <vulkan/vulkan.h>
#include "samples_vert.h"
#include "samples_write_frag.h"
#include "inputs_frag.h"

#define MUST(call) do { VkResult r_ = (call); if (r_ != VK_SUCCESS) { printf("FAIL  %s = %d\n", #call, r_); return 2; } } while (0)
enum { W = 24, H = 20 };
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
      .usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_INPUT_ATTACHMENT_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT};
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

static int make_module(VkShaderModule * out, uint32_t const * code, size_t size)
{
   VkShaderModuleCreateInfo const smci = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = size, .pCode = code};
   MUST(vkCreateShaderModule(device, &smci, NULL, out));
   return 0;
}

static int make_pipeline(VkPipeline * out, VkPipelineLayout layout, VkRenderPass pass, VkShaderModule vert, VkShaderModule frag, uint32_t subpass)
{
   VkPipelineShaderStageCreateInfo const stages[2] = {
      {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = vert, .pName = "main"},
      {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = frag, .pName = "main"}};
   VkPipelineVertexInputStateCreateInfo const vi = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
   VkPipelineInputAssemblyStateCreateInfo const ia = {.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
   VkViewport const port = {0, 0, W, H, 0, 1};
   VkRect2D const scissor = {{0, 0}, {W, H}};
   VkPipelineViewportStateCreateInfo const vp = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, .viewportCount = 1, .pViewports = &port, .scissorCount = 1, .pScissors = &scissor};
   VkPipelineRasterizationStateCreateInfo const rs = {.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, .polygonMode = VK_POLYGON_MODE_FILL, .cullMode = VK_CULL_MODE_NONE, .lineWidth = 1};
   VkPipelineMultisampleStateCreateInfo const ms = {.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT};
   VkPipelineColorBlendAttachmentState const ba = {.colorWriteMask = 0xf};
   VkPipelineColorBlendStateCreateInfo const cb = {.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, .attachmentCount = 1, .pAttachments = &ba};
   VkGraphicsPipelineCreateInfo const gp = {.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .stageCount = 2, .pStages = stages, .pVertexInputState = &vi, .pInputAssemblyState = &ia, .pViewportState = &vp, .pRasterizationState = &rs, .pMultisampleState = &ms, .pColorBlendState = &cb, .layout = layout, .renderPass = pass, .subpass = subpass};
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

   VkDeviceSize const size = 4 * W * H;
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

   VkShaderModule vert, write, read;
   if (make_module(&vert, samples_vert, sizeof(samples_vert)) || make_module(&write, samples_write_frag, sizeof(samples_write_frag)) || make_module(&read, inputs_frag, sizeof(inputs_frag))) return 2;
   VkDescriptorSetLayoutBinding const bind = {.binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT};
   VkDescriptorSetLayoutCreateInfo const slci = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 1, .pBindings = &bind};
   VkDescriptorSetLayout set_layout;
   MUST(vkCreateDescriptorSetLayout(device, &slci, NULL, &set_layout));
   VkPushConstantRange const push = {VK_SHADER_STAGE_FRAGMENT_BIT, 0, 4};
   VkPipelineLayoutCreateInfo const plci = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &set_layout, .pushConstantRangeCount = 1, .pPushConstantRanges = &push};
   VkPipelineLayout layout;
   MUST(vkCreatePipelineLayout(device, &plci, NULL, &layout));
   VkDescriptorPoolSize const ps = {VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, 3};
   VkDescriptorPoolCreateInfo const dpci = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 3, .poolSizeCount = 1, .pPoolSizes = &ps};
   VkDescriptorPool pool;
   MUST(vkCreateDescriptorPool(device, &dpci, NULL, &pool));
   VkCommandPoolCreateInfo const cpci = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
   VkCommandPool commands;
   MUST(vkCreateCommandPool(device, &cpci, NULL, &commands));

   struct image images[2];
   if (make_image(&images[0], VK_SAMPLE_COUNT_1_BIT) || make_image(&images[1], VK_SAMPLE_COUNT_1_BIT)) return 2;
   VkAttachmentDescription const at = {.format = FORMAT, .samples = VK_SAMPLE_COUNT_1_BIT, .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = VK_ATTACHMENT_STORE_OP_STORE, .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED, .finalLayout = VK_IMAGE_LAYOUT_GENERAL};
   VkAttachmentDescription const ats[2] = {at, at};
   VkAttachmentReference const refs[2] = {{0, VK_IMAGE_LAYOUT_GENERAL}, {1, VK_IMAGE_LAYOUT_GENERAL}};
   VkSubpassDescription const subs[2] = {{.colorAttachmentCount = 1, .pColorAttachments = &refs[0]}, {.inputAttachmentCount = 1, .pInputAttachments = &refs[0], .colorAttachmentCount = 1, .pColorAttachments = &refs[1]}};
   VkSubpassDependency const dep = {.srcSubpass = 0, .dstSubpass = 1, .srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, .dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, .srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, .dstAccessMask = VK_ACCESS_INPUT_ATTACHMENT_READ_BIT, .dependencyFlags = VK_DEPENDENCY_BY_REGION_BIT};
   VkRenderPassCreateInfo const rpci = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, .attachmentCount = 2, .pAttachments = ats, .subpassCount = 2, .pSubpasses = subs, .dependencyCount = 1, .pDependencies = &dep};
   VkRenderPass pass;
   MUST(vkCreateRenderPass(device, &rpci, NULL, &pass));
   VkImageView const views[2] = {images[0].view, images[1].view};
   VkFramebufferCreateInfo const fbci = {.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, .renderPass = pass, .attachmentCount = 2, .pAttachments = views, .width = W, .height = H, .layers = 1};
   VkFramebuffer fb;
   MUST(vkCreateFramebuffer(device, &fbci, NULL, &fb));
   VkPipeline writer, reader;
   if (make_pipeline(&writer, layout, pass, vert, write, 0) || make_pipeline(&reader, layout, pass, vert, read, 1)) return 2;
   VkDescriptorSetAllocateInfo const dsai = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = pool, .descriptorSetCount = 1, .pSetLayouts = &set_layout};
   VkDescriptorSet set;
   MUST(vkAllocateDescriptorSets(device, &dsai, &set));
   VkDescriptorImageInfo const dii = {VK_NULL_HANDLE, images[0].view, VK_IMAGE_LAYOUT_GENERAL};
   VkWriteDescriptorSet const w = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, .pImageInfo = &dii};
   vkUpdateDescriptorSets(device, 1, &w, 0, NULL);
   for (uint32_t i = 0; i < size; ++i) ((uint8_t *)bytes)[i] = 7;
   VkCommandBufferAllocateInfo const cbai = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = commands, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1};
   VkCommandBuffer cb;
   MUST(vkAllocateCommandBuffers(device, &cbai, &cb));
   VkCommandBufferBeginInfo const begin = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
   MUST(vkBeginCommandBuffer(cb, &begin));
   VkClearValue const clears[2] = {{.color = {.float32 = {1, 1, 1, 1}}}, {.color = {.float32 = {1, 1, 1, 1}}}};
   VkRenderPassBeginInfo const rbi = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, .renderPass = pass, .framebuffer = fb, .renderArea = {{0, 0}, {W, H}}, .clearValueCount = 2, .pClearValues = clears};
   int32_t const which = 40;
   vkCmdBeginRenderPass(cb, &rbi, VK_SUBPASS_CONTENTS_INLINE);
   vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, writer);
   vkCmdPushConstants(cb, layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, 4, &which);
   vkCmdDraw(cb, 3, 1, 0, 0);
   vkCmdNextSubpass(cb, VK_SUBPASS_CONTENTS_INLINE);
   vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, reader);
   vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &set, 0, NULL);
   vkCmdDraw(cb, 3, 1, 0, 0);
   vkCmdEndRenderPass(cb);
   wait_for_all(cb);
   VkBufferImageCopy const out = {.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .imageExtent = {W, H, 1}};
   vkCmdCopyImageToBuffer(cb, images[1].image, VK_IMAGE_LAYOUT_GENERAL, buffer, 1, &out);
   wait_for_all(cb);
   MUST(vkEndCommandBuffer(cb));
   VkFenceCreateInfo const fci = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
   VkFence fence;
   MUST(vkCreateFence(device, &fci, NULL, &fence));
   VkSubmitInfo const si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cb};
   MUST(vkQueueSubmit(queue, 1, &si, fence));
   VkResult const done = vkWaitForFences(device, 1, &fence, VK_TRUE, 10000000000ull);
   if (done != VK_SUCCESS) { printf("FAIL  it isn't finished after 10 s (%d)\n", done); return 2; }
   int wrong = 0;
   for (int y = 0; y < H; ++y)
      for (int x = 0; x < W; ++x) {
         /* Drawn: x, y, 41, 255; written as blue, red, green, alpha. */
         int const want[4] = {which + 1, x, y, 255};
         uint8_t const * got = bytes[0][y][x];
         if ((got[0] != want[0] || got[1] != want[1] || got[2] != want[2] || got[3] != want[3]) && ++wrong <= 6) printf("      %d,%d: %d %d %d %d, not %d %d %d %d\n", x, y, got[0], got[1], got[2], got[3], want[0], want[1], want[2], want[3]);
      }
   printf("%s  %d of %d pixels wrong\n", wrong ? "FAIL" : "ok  ", wrong, W * H);
   printf(wrong ? "FAILED\n" : "PASSED\n");
   return wrong != 0;
}
