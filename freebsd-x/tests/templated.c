/* Tries the descriptor commands of Vulkan 1.1 on the card: the draws of sized.c, with the buffer
 * given to the set through an update template (its data not at the start of what is passed), and
 * vkGetDescriptorSetLayoutSupport asked about that layout and about one far too large.
 *   cc -o templated templated.c -I/usr/local/include -L/usr/local/lib -lvulkan
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>
#include "sized_vert.h"
#include "sized_frag.h"

#define MUST(call) do { VkResult r_ = (call); if (r_ != VK_SUCCESS) { printf("FAIL  %s = %d\n", #call, r_); return 2; } } while (0)
enum { W = 8, DWORDS = 7 };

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
   printf("device: %s\n", props.deviceName);
   /* (TRY_ON_CPU=1: the try itself, checked against a software driver.) */
   if (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU && getenv("TRY_ON_CPU") == NULL) { printf("FAIL  that is not the card\n"); return 2; }
   float const priority = 1.0f;
   VkDeviceQueueCreateInfo const qci = {.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueCount = 1, .pQueuePriorities = &priority};
   char const * const device_extensions[] = {"VK_KHR_descriptor_update_template", "VK_KHR_maintenance3"};
   VkDeviceCreateInfo const dci = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qci, .enabledExtensionCount = 2, .ppEnabledExtensionNames = device_extensions};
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
   VkBufferCreateInfo const sbi = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = DWORDS * 4, .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT};
   VkBuffer storage;
   MUST(vkCreateBuffer(device, &sbi, NULL, &storage));
   vkGetBufferMemoryRequirements(device, storage, &req);
   mai.allocationSize = req.size;
   mai.memoryTypeIndex = memory_type(physical, req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
   VkDeviceMemory storage_memory;
   MUST(vkAllocateMemory(device, &mai, NULL, &storage_memory));
   MUST(vkBindBufferMemory(device, storage, storage_memory, 0));
   VkDescriptorSetLayoutBinding const binding = {.binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_VERTEX_BIT};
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
   VkDescriptorBufferInfo const whole_buffer = {storage, 0, VK_WHOLE_SIZE};
   PFN_vkCreateDescriptorUpdateTemplateKHR const create_template = (PFN_vkCreateDescriptorUpdateTemplateKHR)vkGetDeviceProcAddr(device, "vkCreateDescriptorUpdateTemplateKHR");
   PFN_vkUpdateDescriptorSetWithTemplateKHR const update_with_template = (PFN_vkUpdateDescriptorSetWithTemplateKHR)vkGetDeviceProcAddr(device, "vkUpdateDescriptorSetWithTemplateKHR");
   PFN_vkGetDescriptorSetLayoutSupportKHR const get_support = (PFN_vkGetDescriptorSetLayoutSupportKHR)vkGetDeviceProcAddr(device, "vkGetDescriptorSetLayoutSupportKHR");
   if (create_template == NULL || update_with_template == NULL || get_support == NULL) { printf("FAIL  the driver lacks one of the commands\n"); return 2; }
   struct { uint64_t before[3]; VkDescriptorBufferInfo info; } const data = {.before = {~0ull, ~0ull, ~0ull}, .info = whole_buffer};
   VkDescriptorUpdateTemplateEntry const entry = {.dstBinding = 0, .dstArrayElement = 0, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .offset = sizeof(data.before), .stride = sizeof(VkDescriptorBufferInfo)};
   VkDescriptorUpdateTemplateCreateInfo const tci = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_UPDATE_TEMPLATE_CREATE_INFO, .descriptorUpdateEntryCount = 1, .pDescriptorUpdateEntries = &entry, .templateType = VK_DESCRIPTOR_UPDATE_TEMPLATE_TYPE_DESCRIPTOR_SET, .descriptorSetLayout = set_layout};
   VkDescriptorUpdateTemplate update_template;
   MUST(create_template(device, &tci, NULL, &update_template));
   update_with_template(device, set, update_template, &data);
   int failures = 0;
   VkDescriptorSetLayoutSupport support = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_SUPPORT};
   get_support(device, &sli, &support);
   printf("%s  the layout in use is said to be supported: %d\n", support.supported ? "ok  " : "FAIL", support.supported);
   failures += !support.supported;
   if (props.deviceType != VK_PHYSICAL_DEVICE_TYPE_CPU) {
      /* (More storage buffers in one stage than the card has places for; a software driver may well take them.) */
      VkDescriptorSetLayoutBinding const many = {.binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .descriptorCount = 200, .stageFlags = VK_SHADER_STAGE_VERTEX_BIT};
      VkDescriptorSetLayoutCreateInfo const mli = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 1, .pBindings = &many};
      support.supported = VK_TRUE;
      get_support(device, &mli, &support);
      printf("%s  200 storage buffers in a vertex shader are said not to be: %d\n", !support.supported ? "ok  " : "FAIL", support.supported);
      failures += support.supported != 0;
   }
   VkPipelineLayoutCreateInfo const pli = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &set_layout};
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
   vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &set, 0, NULL);
   vkCmdDraw(cb, 6, 2, 0, 0);    /* instances 0, 1 */
   vkCmdDraw(cb, 6, 2, 0, 5);    /* instances 5, 6 */
   vkCmdDraw(cb, 6, 1, 6, 3);    /* instance 3, and the first vertex not 0 */
   vkCmdEndRenderPass(cb);
   VkBufferImageCopy const region = {.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .imageExtent = {W, 1, 1}};
   vkCmdCopyImageToBuffer(cb, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buffer, 1, &region);
   MUST(vkEndCommandBuffer(cb));
   VkSubmitInfo const submit = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cb};
   MUST(vkQueueSubmit(queue, 1, &submit, VK_NULL_HANDLE));
   MUST(vkQueueWaitIdle(queue));

   unsigned char * pixels;
   MUST(vkMapMemory(device, buffer_memory, 0, W * 4, 0, (void **)&pixels));
   /* Column: which instance drew it (-1: left as cleared). */
   static int const want[W] = {0, 1, -1, 3, -1, 5, 6, -1};
   for (int x = 0; x < W; ++x) {
      unsigned char const * p = pixels + 4 * x;
      int const drawn = p[1] == DWORDS && p[2] == 0, cleared = p[1] == 0 && p[2] == 255;
      int const ok = want[x] < 0 ? cleared : drawn && p[0] == want[x];
      printf("%s  column %d: %3d %3d %3d %3d  (%s)\n", ok ? "ok  " : "FAIL", x, p[0], p[1], p[2], p[3], want[x] < 0 ? "nothing drawn" : "its instance in red, 7 in green");
      failures += !ok;
   }
   printf(failures ? "FAILED: %d\n" : "all passed\n", failures);
   return failures != 0;
}
