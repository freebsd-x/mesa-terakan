/* Tries gathering through views with each of the 1296 swizzles, constants among them, of pictures
 * with 4, 2 and 1 components: one draw of one pixel for each, with what each component gave.
 * SHOW=1 prints everything that was gathered. EVERY=n takes only every n-th swizzle.
 * Of each gathering, all four texels are looked at, or with ONE=1, only one is used in the shader.
 *   glslangValidator -V --vn vert_code -o swizzles_vert.h swizzles.vert   (and frag)
 *   cc -o swizzles swizzles.c -I/usr/local/include -L/usr/local/lib -lvulkan
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>
#include "swizzles_vert.h"
#include "swizzles_frag.h"

#define MUST(call) do { VkResult r_ = (call); if (r_ != VK_SUCCESS) { printf("FAIL  %s = %d\n", #call, r_); return 2; } } while (0)
enum { SWIZZLES = 6 * 6 * 6 * 6, FORMATS = 3, W = SWIZZLES, H = FORMATS, PIXELS = W * H };
static VkFormat const formats[FORMATS] = {VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R8G8_UNORM, VK_FORMAT_R8_UNORM};
static char const names[6] = "01rgba";
/* What the components hold, and 0 and 1. */
static uint32_t const held[FORMATS][6] = {{0, 255, 10, 20, 30, 40}, {0, 255, 10, 20, 0, 255}, {0, 255, 10, 0, 0, 255}};

static uint32_t selected(uint32_t swizzle, uint32_t component)
{
   for (; component < 3; ++component) swizzle /= 6;
   return swizzle % 6;
}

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
   uint32_t const every = getenv("EVERY") != NULL ? (uint32_t)atoi(getenv("EVERY")) : 1;
   float const priority = 1.0f;
   VkDeviceQueueCreateInfo const qci = {.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueCount = 1, .pQueuePriorities = &priority};
   VkDeviceCreateInfo const dci = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qci};
   VkDevice device;
   MUST(vkCreateDevice(physical, &dci, NULL, &device));
   VkQueue queue;
   vkGetDeviceQueue(device, 0, 0, &queue);

   VkFormat const format = VK_FORMAT_R32G32B32A32_UINT;
   VkImageCreateInfo const imi = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = format, .extent = {W, H, 1}, .mipLevels = 1, .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT};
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

   VkBufferCreateInfo const bci = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = PIXELS * 16, .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT};
   VkBuffer buffer;
   MUST(vkCreateBuffer(device, &bci, NULL, &buffer));
   vkGetBufferMemoryRequirements(device, buffer, &req);
   mai.allocationSize = req.size;
   mai.memoryTypeIndex = memory_type(physical, req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
   VkDeviceMemory buffer_memory;
   MUST(vkAllocateMemory(device, &mai, NULL, &buffer_memory));
   MUST(vkBindBufferMemory(device, buffer, buffer_memory, 0));
   uint32_t * words;
   MUST(vkMapMemory(device, buffer_memory, 0, PIXELS * 16, 0, (void **)&words));

   /* The pictures gathered from, and a view and a descriptor set for each swizzle. */
   VkSamplerCreateInfo const sai = {.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE};
   VkSampler sampler;
   MUST(vkCreateSampler(device, &sai, NULL, &sampler));
   VkDescriptorSetLayoutBinding const slot = {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, NULL};
   VkDescriptorSetLayoutCreateInfo const sli = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 1, .pBindings = &slot};
   VkDescriptorSetLayout set_layout;
   MUST(vkCreateDescriptorSetLayout(device, &sli, NULL, &set_layout));
   VkDescriptorPoolSize const size = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, PIXELS};
   VkDescriptorPoolCreateInfo const dpi = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = PIXELS, .poolSizeCount = 1, .pPoolSizes = &size};
   VkDescriptorPool descriptors;
   MUST(vkCreateDescriptorPool(device, &dpi, NULL, &descriptors));
   static VkDescriptorSet sets[PIXELS];
   VkImage pictures[FORMATS];
   for (uint32_t f = 0; f < FORMATS; ++f) {
      VkImageCreateInfo const pii = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = formats[f], .extent = {4, 4, 1}, .mipLevels = 1, .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT};
      MUST(vkCreateImage(device, &pii, NULL, &pictures[f]));
      vkGetImageMemoryRequirements(device, pictures[f], &req);
      mai.allocationSize = req.size;
      mai.memoryTypeIndex = memory_type(physical, req.memoryTypeBits, 0);
      VkDeviceMemory picture_memory;
      MUST(vkAllocateMemory(device, &mai, NULL, &picture_memory));
      MUST(vkBindImageMemory(device, pictures[f], picture_memory, 0));
      for (uint32_t i = 0; i < SWIZZLES; ++i) {
         static VkComponentSwizzle const swizzles[6] = {VK_COMPONENT_SWIZZLE_ZERO, VK_COMPONENT_SWIZZLE_ONE, VK_COMPONENT_SWIZZLE_R, VK_COMPONENT_SWIZZLE_G, VK_COMPONENT_SWIZZLE_B, VK_COMPONENT_SWIZZLE_A};
         VkImageViewCreateInfo const pvi = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = pictures[f], .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = formats[f], .components = {swizzles[selected(i, 0)], swizzles[selected(i, 1)], swizzles[selected(i, 2)], swizzles[selected(i, 3)]}, .subresourceRange = whole};
         VkDescriptorImageInfo info = {sampler, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
         MUST(vkCreateImageView(device, &pvi, NULL, &info.imageView));
         VkDescriptorSetAllocateInfo const sai2 = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = descriptors, .descriptorSetCount = 1, .pSetLayouts = &set_layout};
         MUST(vkAllocateDescriptorSets(device, &sai2, &sets[f * W + i]));
         VkWriteDescriptorSet const write = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = sets[f * W + i], .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &info};
         vkUpdateDescriptorSets(device, 1, &write, 0, NULL);
      }
   }

   VkAttachmentDescription const attachment = {.format = format, .samples = VK_SAMPLE_COUNT_1_BIT, .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = VK_ATTACHMENT_STORE_OP_STORE, .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE, .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE, .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED, .finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL};
   VkAttachmentReference const ref = {0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
   VkSubpassDescription const subpass = {.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS, .colorAttachmentCount = 1, .pColorAttachments = &ref};
   VkRenderPassCreateInfo const rpi = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, .attachmentCount = 1, .pAttachments = &attachment, .subpassCount = 1, .pSubpasses = &subpass};
   VkRenderPass pass;
   MUST(vkCreateRenderPass(device, &rpi, NULL, &pass));
   VkFramebufferCreateInfo const fbi = {.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, .renderPass = pass, .attachmentCount = 1, .pAttachments = &view, .width = W, .height = H, .layers = 1};
   VkFramebuffer framebuffer;
   MUST(vkCreateFramebuffer(device, &fbi, NULL, &framebuffer));

   VkShaderModuleCreateInfo smi = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = sizeof(vert_code), .pCode = vert_code};
   VkShaderModule vert, frag;
   MUST(vkCreateShaderModule(device, &smi, NULL, &vert));
   smi.codeSize = sizeof(frag_code);
   smi.pCode = frag_code;
   MUST(vkCreateShaderModule(device, &smi, NULL, &frag));
   VkPipelineLayoutCreateInfo const pli = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &set_layout};
   VkPipelineLayout layout;
   MUST(vkCreatePipelineLayout(device, &pli, NULL, &layout));
   uint32_t const one = getenv("ONE") != NULL;
   VkSpecializationMapEntry const entry = {0, 0, 4};
   VkSpecializationInfo const special = {1, &entry, 4, &one};
   VkPipelineShaderStageCreateInfo const stages[2] = {
      {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = vert, .pName = "main"},
      {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = frag, .pName = "main", .pSpecializationInfo = &special}};
   VkPipelineVertexInputStateCreateInfo const vi = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
   VkPipelineInputAssemblyStateCreateInfo const ia = {.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
   VkViewport const viewport = {0, 0, W, H, 0, 1};
   VkRect2D const scissor = {{0, 0}, {W, H}};
   VkPipelineViewportStateCreateInfo const vp = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, .viewportCount = 1, .pViewports = &viewport, .scissorCount = 1, .pScissors = &scissor};
   VkPipelineRasterizationStateCreateInfo const rs = {.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, .polygonMode = VK_POLYGON_MODE_FILL, .cullMode = VK_CULL_MODE_NONE, .lineWidth = 1.0f};
   VkPipelineMultisampleStateCreateInfo const ms = {.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT};
   VkPipelineColorBlendAttachmentState const blend = {.colorWriteMask = 0xf};
   VkPipelineColorBlendStateCreateInfo const cbs = {.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, .attachmentCount = 1, .pAttachments = &blend};
   VkDynamicState const dynamic = VK_DYNAMIC_STATE_SCISSOR;
   VkPipelineDynamicStateCreateInfo const ds = {.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, .dynamicStateCount = 1, .pDynamicStates = &dynamic};
   VkGraphicsPipelineCreateInfo const gpi = {.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .stageCount = 2, .pStages = stages, .pVertexInputState = &vi, .pInputAssemblyState = &ia, .pViewportState = &vp, .pRasterizationState = &rs, .pMultisampleState = &ms, .pColorBlendState = &cbs, .pDynamicState = &ds, .layout = layout, .renderPass = pass};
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
   for (uint32_t f = 0; f < FORMATS; ++f) {
      VkImageMemoryBarrier barrier = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = pictures[f], .subresourceRange = whole};
      vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &barrier);
      VkClearColorValue const colour = {.float32 = {10 / 255.0f, 20 / 255.0f, 30 / 255.0f, 40 / 255.0f}};
      vkCmdClearColorImage(cb, pictures[f], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &colour, 1, &whole);
      barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
      barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
      barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
      barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
      vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, NULL, 0, NULL, 1, &barrier);
   }
   VkClearValue const clear = {.color = {.uint32 = {7, 7, 7, 7}}};
   VkRenderPassBeginInfo const rbi = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, .renderPass = pass, .framebuffer = framebuffer, .renderArea = scissor, .clearValueCount = 1, .pClearValues = &clear};
   vkCmdBeginRenderPass(cb, &rbi, VK_SUBPASS_CONTENTS_INLINE);
   vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
   for (uint32_t i = 0; i < PIXELS; i += every) {
      VkRect2D const pixel = {{(int32_t)(i % W), (int32_t)(i / W)}, {1, 1}};
      vkCmdSetScissor(cb, 0, 1, &pixel);
      vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &sets[i], 0, NULL);
      vkCmdDraw(cb, 3, 1, 0, 0);
   }
   vkCmdEndRenderPass(cb);
   VkBufferImageCopy const region = {.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .imageExtent = {W, H, 1}};
   vkCmdCopyImageToBuffer(cb, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buffer, 1, &region);
   MUST(vkEndCommandBuffer(cb));
   VkSubmitInfo const submit = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cb};
   MUST(vkQueueSubmit(queue, 1, &submit, VK_NULL_HANDLE));
   MUST(vkQueueWaitIdle(queue));

   int failures = 0;
   for (uint32_t f = 0; f < FORMATS; ++f) {
      int wrong = 0;
      for (uint32_t i = (every - f * W % every) % every; i < SWIZZLES; i += every) {
         uint32_t const * const texels = &words[4 * (f * W + i)];
         uint32_t got[4];
         /* 999 if the texels, which are all the same, aren't. */
         for (uint32_t c = 0; c < 4; ++c) got[c] = texels[c] == (texels[c] & 0xff) * 0x01010101u ? texels[c] & 0xff : 999;
         uint32_t want[4], differs = 0;
         for (uint32_t c = 0; c < 4; ++c) {
            want[c] = held[f][selected(i, c)];
            differs |= got[c] != want[c];
         }
         if (getenv("SHOW") != NULL || (differs && wrong < 8))
            printf("%s  %u components, %c%c%c%c: %u %u %u %u (wanted %u %u %u %u)\n", differs ? "FAIL" : "ok  ", 4 >> f, names[selected(i, 0)], names[selected(i, 1)], names[selected(i, 2)], names[selected(i, 3)], got[0], got[1], got[2], got[3], want[0], want[1], want[2], want[3]);
         wrong += differs != 0;
      }
      if (wrong == 0) printf("ok    %u components\n", 4 >> f);
      else printf("      %u components: %d of %d swizzles wrong\n", 4 >> f, wrong, SWIZZLES);
      failures += wrong != 0;
   }
   printf(failures ? "FAILED: %d\n" : "all passed\n", failures);
   return failures != 0;
}
