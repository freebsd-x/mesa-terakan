/* Tries vkCmdCopyImage between multisampled depth and stencil images on the card (Vulkan 1.0). Every
 * sample of every pixel of the source has another depth, and every sample and column band another
 * stencil; the destination is cleared, a part of the source is copied to another place in it, and
 * each of its samples is then drawn to a plain image by texelFetch, and read.
 *   cc -o depths depths.c -I/usr/local/include -L/usr/local/lib -lvulkan
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <vulkan/vulkan.h>
#include "samples_vert.h"
#include "depths_write_frag.h"
#include "depths_read_frag.h"
#include "depths_stencil_frag.h"
#include "shared_comp.h"

#define MUST(call) do { VkResult r_ = (call); if (r_ != VK_SUCCESS) { printf("FAIL  %s = %d\n", #call, r_); return 2; } } while (0)
enum { W = 24, H = 20, SX = 3, SY = 1, DX = 9, DY = 6, CW = 11, CH = 10, CLEAR = 40000, CLEAR_STENCIL = 200, BAND = 3 };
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

static int make_image(struct image * out, VkFormat format, VkSampleCountFlagBits samples, VkImageAspectFlags aspects, VkImageView * stencil)
{
   VkImageCreateInfo const ici = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = format, .extent = {W, H, 1}, .mipLevels = 1, .arrayLayers = 1, .samples = samples, .tiling = VK_IMAGE_TILING_OPTIMAL,
      .usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | (aspects == VK_IMAGE_ASPECT_COLOR_BIT ? VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT : VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT)};
   MUST(vkCreateImage(device, &ici, NULL, &out->image));
   VkMemoryRequirements req;
   vkGetImageMemoryRequirements(device, out->image, &req);
   VkMemoryAllocateInfo const mai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = req.size, .memoryTypeIndex = memory_type(req.memoryTypeBits, 0)};
   VkDeviceMemory memory;
   MUST(vkAllocateMemory(device, &mai, NULL, &memory));
   MUST(vkBindImageMemory(device, out->image, memory, 0));
   VkImageViewCreateInfo vci = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = out->image, .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = format, .subresourceRange = {aspects & ~VK_IMAGE_ASPECT_STENCIL_BIT, 0, 1, 0, 1}};
   MUST(vkCreateImageView(device, &vci, NULL, &out->view));
   if (stencil != NULL && (aspects & VK_IMAGE_ASPECT_STENCIL_BIT)) {
      vci.subresourceRange.aspectMask = VK_IMAGE_ASPECT_STENCIL_BIT;
      MUST(vkCreateImageView(device, &vci, NULL, stencil));
   }
   return 0;
}

static int make_pass(VkRenderPass * out, VkSampleCountFlagBits samples, VkAttachmentLoadOp load)
{
   VkAttachmentDescription const a = {.format = FORMAT, .samples = samples, .loadOp = load, .storeOp = VK_ATTACHMENT_STORE_OP_STORE, .initialLayout = VK_IMAGE_LAYOUT_GENERAL, .finalLayout = VK_IMAGE_LAYOUT_GENERAL};
   VkAttachmentReference const ref = {0, VK_IMAGE_LAYOUT_GENERAL};
   VkSubpassDescription const sub = {.colorAttachmentCount = 1, .pColorAttachments = &ref};
   VkRenderPassCreateInfo const rpci = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, .attachmentCount = 1, .pAttachments = &a, .subpassCount = 1, .pSubpasses = &sub};
   MUST(vkCreateRenderPass(device, &rpci, NULL, out));
   return 0;
}

static int make_depth_pass(VkRenderPass * out, VkFormat format, VkSampleCountFlagBits samples)
{
   VkAttachmentDescription const a = {.format = format, .samples = samples, .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = VK_ATTACHMENT_STORE_OP_STORE, .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .stencilStoreOp = VK_ATTACHMENT_STORE_OP_STORE, .initialLayout = VK_IMAGE_LAYOUT_GENERAL, .finalLayout = VK_IMAGE_LAYOUT_GENERAL};
   VkAttachmentReference const ref = {0, VK_IMAGE_LAYOUT_GENERAL};
   VkSubpassDescription const sub = {.pDepthStencilAttachment = &ref};
   VkRenderPassCreateInfo const rpci = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, .attachmentCount = 1, .pAttachments = &a, .subpassCount = 1, .pSubpasses = &sub};
   MUST(vkCreateRenderPass(device, &rpci, NULL, out));
   return 0;
}

static int make_framebuffer(VkFramebuffer * out, VkRenderPass pass, VkImageView view)
{
   VkFramebufferCreateInfo const fci = {.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, .renderPass = pass, .attachmentCount = 1, .pAttachments = &view, .width = W, .height = H, .layers = 1};
   MUST(vkCreateFramebuffer(device, &fci, NULL, out));
   return 0;
}

static int make_module(VkShaderModule * out, uint32_t const * code, size_t size)
{
   VkShaderModuleCreateInfo const smci = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = size, .pCode = code};
   MUST(vkCreateShaderModule(device, &smci, NULL, out));
   return 0;
}

static int make_pipeline(VkPipeline * out, VkPipelineLayout layout, VkRenderPass pass, VkShaderModule vert, VkShaderModule frag, VkSampleCountFlagBits samples, VkSampleMask mask, int depth)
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
   VkPipelineMultisampleStateCreateInfo const ms = {.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, .rasterizationSamples = samples, .pSampleMask = &mask};
   VkStencilOpState const op = {.failOp = VK_STENCIL_OP_REPLACE, .passOp = VK_STENCIL_OP_REPLACE, .depthFailOp = VK_STENCIL_OP_REPLACE, .compareOp = VK_COMPARE_OP_ALWAYS, .compareMask = 0xff, .writeMask = 0xff};
   VkPipelineDepthStencilStateCreateInfo const ds = {.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO, .depthTestEnable = depth, .depthWriteEnable = depth, .depthCompareOp = VK_COMPARE_OP_ALWAYS, .stencilTestEnable = depth, .front = op, .back = op};
   VkDynamicState const states[2] = {VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_STENCIL_REFERENCE};
   VkPipelineDynamicStateCreateInfo const dyn = {.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, .dynamicStateCount = 2, .pDynamicStates = states};
   VkPipelineColorBlendAttachmentState const ba = {.colorWriteMask = 0xf};
   VkPipelineColorBlendStateCreateInfo const cb = {.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, .attachmentCount = !depth, .pAttachments = &ba};
   VkGraphicsPipelineCreateInfo const gp = {.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .stageCount = 2, .pStages = stages, .pVertexInputState = &vi, .pInputAssemblyState = &ia, .pViewportState = &vp, .pRasterizationState = &rs, .pMultisampleState = &ms, .pColorBlendState = &cb, .pDepthStencilState = &ds, .pDynamicState = &dyn, .layout = layout, .renderPass = pass};
   MUST(vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &gp, NULL, out));
   return 0;
}

static void wait_for_all(VkCommandBuffer cb)
{
   VkMemoryBarrier const b = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT, .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT};
   vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &b, 0, NULL, 0, NULL);
}

/* Of one image by its aspects, as programs do it, so the driver has to know what its copies wrote. */
static void wait_for_copy(VkCommandBuffer cb, VkImage image, VkImageAspectFlags aspects)
{
   VkImageMemoryBarrier const b = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .dstAccessMask = VK_ACCESS_SHADER_READ_BIT, .oldLayout = VK_IMAGE_LAYOUT_GENERAL, .newLayout = VK_IMAGE_LAYOUT_GENERAL, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = image, .subresourceRange = {aspects, 0, 1, 0, 1}};
   vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, NULL, 0, NULL, 1, &b);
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

   VkDeviceSize const size = 4 * W * H * 8 * 2;
   VkBufferCreateInfo const bci = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = size, .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT};
   VkBuffer buffer;
   MUST(vkCreateBuffer(device, &bci, NULL, &buffer));
   VkMemoryRequirements req;
   vkGetBufferMemoryRequirements(device, buffer, &req);
   VkMemoryAllocateInfo const mai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = req.size, .memoryTypeIndex = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)};
   VkDeviceMemory memory;
   MUST(vkAllocateMemory(device, &mai, NULL, &memory));
   MUST(vkBindBufferMemory(device, buffer, memory, 0));
   uint8_t (*bytes)[8][H][W][4];
   MUST(vkMapMemory(device, memory, 0, size, 0, (void **)&bytes));

   VkShaderModule vert, write, read, read_stencil;
   if (make_module(&vert, samples_vert, sizeof(samples_vert)) || make_module(&write, depths_write_frag, sizeof(depths_write_frag)) || make_module(&read, depths_read_frag, sizeof(depths_read_frag)) || make_module(&read_stencil, depths_stencil_frag, sizeof(depths_stencil_frag))) return 2;
   VkDescriptorSetLayoutBinding const bind = {.binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT};
   VkDescriptorSetLayoutCreateInfo const slci = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 1, .pBindings = &bind};
   VkDescriptorSetLayout set_layout;
   MUST(vkCreateDescriptorSetLayout(device, &slci, NULL, &set_layout));
   VkPushConstantRange const push = {VK_SHADER_STAGE_FRAGMENT_BIT, 0, 4};
   VkPipelineLayoutCreateInfo const plci = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &set_layout, .pushConstantRangeCount = 1, .pPushConstantRanges = &push};
   VkPipelineLayout layout;
   MUST(vkCreatePipelineLayout(device, &plci, NULL, &layout));
   VkDescriptorPoolSize const ps = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 24};
   VkDescriptorPoolCreateInfo const dpci = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 24, .poolSizeCount = 1, .pPoolSizes = &ps};
   VkDescriptorPool pool;
   MUST(vkCreateDescriptorPool(device, &dpci, NULL, &pool));
   VkSamplerCreateInfo const sci = {.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
   VkSampler sampler;
   MUST(vkCreateSampler(device, &sci, NULL, &sampler));
   VkCommandPoolCreateInfo const cpci = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
   VkCommandPool commands;
   MUST(vkCreateCommandPool(device, &cpci, NULL, &commands));

   VkRenderPass plain_pass;
   if (make_pass(&plain_pass, VK_SAMPLE_COUNT_1_BIT, VK_ATTACHMENT_LOAD_OP_DONT_CARE)) return 2;
   VkPipeline reader[2];
   if (make_pipeline(&reader[0], layout, plain_pass, vert, read, VK_SAMPLE_COUNT_1_BIT, ~0u, 0) || make_pipeline(&reader[1], layout, plain_pass, vert, read_stencil, VK_SAMPLE_COUNT_1_BIT, ~0u, 0)) return 2;
   /* A compute program, run just before each copy: the storage buffer it has bound mustn't be taken for
    * a picture to draw to. */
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

   static struct { VkFormat format; char const * name; int stencil; } const formats[] = {{VK_FORMAT_D16_UNORM, "D16", 0}, {VK_FORMAT_X8_D24_UNORM_PACK32, "D24", 0}, {VK_FORMAT_D32_SFLOAT, "D32F", 0}, {VK_FORMAT_D24_UNORM_S8_UINT, "D24 S8", 1}, {VK_FORMAT_D32_SFLOAT_S8_UINT, "D32F S8", 1}};
   int failed = 0;
   for (int f = 0; f < 5; ++f) {
      VkFormat const format = formats[f].format;
      int const planes = 1 + formats[f].stencil;
      VkImageAspectFlags const aspects = VK_IMAGE_ASPECT_DEPTH_BIT | (formats[f].stencil ? VK_IMAGE_ASPECT_STENCIL_BIT : 0);
      VkImageFormatProperties offered;
      if (vkGetPhysicalDeviceImageFormatProperties(physical, format, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, 0, &offered) != VK_SUCCESS) { printf("      %s isn't offered\n", formats[f].name); continue; }
      for (uint32_t samples = 2; samples <= 8; samples *= 2) {
         if (!(offered.sampleCounts & samples)) { printf("      %s, %u samples: not offered\n", formats[f].name, samples); continue; }
         for (uint32_t i = 0; i < size; ++i) ((uint8_t *)bytes)[i] = 7;
         struct image src, dst, plain[2][8];
         VkImageView stencil = VK_NULL_HANDLE;
         if (make_image(&src, format, samples, aspects, NULL) || make_image(&dst, format, samples, aspects, &stencil)) return 2;
         VkRenderPass pass;
         VkFramebuffer fb, fb_dst, plain_fb[2][8];
         VkPipeline writer[8];
         /* A depth and stencil attachment's view has both aspects. */
         VkImageView both[2];
         for (int i = 0; i < 2; ++i) {
            VkImageViewCreateInfo const vci = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = i ? dst.image : src.image, .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = format, .subresourceRange = {aspects, 0, 1, 0, 1}};
            MUST(vkCreateImageView(device, &vci, NULL, &both[i]));
         }
         if (make_depth_pass(&pass, format, samples) || make_framebuffer(&fb, pass, both[0]) || make_framebuffer(&fb_dst, pass, both[1])) return 2;
         for (uint32_t s = 0; s < samples; ++s) {
            if (make_pipeline(&writer[s], layout, pass, vert, write, samples, 1u << s, 1)) return 2;
            for (int p = 0; p < planes; ++p)
               if (make_image(&plain[p][s], FORMAT, VK_SAMPLE_COUNT_1_BIT, VK_IMAGE_ASPECT_COLOR_BIT, NULL) || make_framebuffer(&plain_fb[p][s], plain_pass, plain[p][s].view)) return 2;
         }
         VkDescriptorSet set[2];
         for (int p = 0; p < planes; ++p) {
            VkDescriptorSetAllocateInfo const dsai = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = pool, .descriptorSetCount = 1, .pSetLayouts = &set_layout};
            MUST(vkAllocateDescriptorSets(device, &dsai, &set[p]));
            VkDescriptorImageInfo const dii = {sampler, p ? stencil : dst.view, VK_IMAGE_LAYOUT_GENERAL};
            VkWriteDescriptorSet const w = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set[p], .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &dii};
            vkUpdateDescriptorSets(device, 1, &w, 0, NULL);
         }
         VkCommandBufferAllocateInfo const cbai = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = commands, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1};
         VkCommandBuffer cb;
         MUST(vkAllocateCommandBuffers(device, &cbai, &cb));
         VkCommandBufferBeginInfo const begin = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
         MUST(vkBeginCommandBuffer(cb, &begin));
         for (uint32_t i = 0; i < 2 + planes * samples; ++i) {
            VkImageMemoryBarrier const to = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT, .newLayout = VK_IMAGE_LAYOUT_GENERAL, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = i == 0 ? src.image : i == 1 ? dst.image : plain[(i - 2) / samples][(i - 2) % samples].image, .subresourceRange = {i < 2 ? aspects : VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
            vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0, NULL, 1, &to);
         }
         VkClearValue const clear = {.depthStencil = {CLEAR / 65535.0f, CLEAR_STENCIL}};
         VkRenderPassBeginInfo rbi = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, .renderPass = pass, .framebuffer = fb_dst, .renderArea = {{0, 0}, {W, H}}, .clearValueCount = 1, .pClearValues = &clear};
         vkCmdBeginRenderPass(cb, &rbi, VK_SUBPASS_CONTENTS_INLINE);
         vkCmdEndRenderPass(cb);
         rbi.framebuffer = fb;
         vkCmdBeginRenderPass(cb, &rbi, VK_SUBPASS_CONTENTS_INLINE);
         for (int32_t s = 0; s < (int32_t)samples; ++s) {
            vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, writer[s]);
            vkCmdPushConstants(cb, layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, 4, &s);
            for (int32_t band = 0; band < W / BAND; ++band) {
               VkRect2D const part = {{band * BAND, 0}, {BAND, H}};
               vkCmdSetScissor(cb, 0, 1, &part);
               vkCmdSetStencilReference(cb, VK_STENCIL_FACE_FRONT_AND_BACK, s * 16 + band + 1);
               vkCmdDraw(cb, 3, 1, 0, 0);
            }
         }
         vkCmdEndRenderPass(cb);
         wait_for_all(cb);
         /* A draw to a color picture, so there is one to go back to, and the compute program. */
         VkRect2D const all = {{0, 0}, {W, H}};
         int32_t const first = 0;
         rbi.renderPass = plain_pass;
         rbi.framebuffer = plain_fb[0][0];
         vkCmdBeginRenderPass(cb, &rbi, VK_SUBPASS_CONTENTS_INLINE);
         vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, reader[0]);
         vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &set[0], 0, NULL);
         vkCmdPushConstants(cb, layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, 4, &first);
         vkCmdSetScissor(cb, 0, 1, &all);
         vkCmdDraw(cb, 3, 1, 0, 0);
         vkCmdEndRenderPass(cb);
         wait_for_all(cb);
         vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, dispatcher);
         vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, compute_layout, 0, 1, &storage_set, 0, NULL);
         vkCmdDispatch(cb, 3, 1, 1);
         wait_for_all(cb);
         VkImageSubresourceLayers const layers = {aspects, 0, 0, 1};
         VkImageCopy const copy = {.srcSubresource = layers, .srcOffset = {SX, SY, 0}, .dstSubresource = layers, .dstOffset = {DX, DY, 0}, .extent = {CW, CH, 1}};
         vkCmdCopyImage(cb, src.image, VK_IMAGE_LAYOUT_GENERAL, dst.image, VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
         wait_for_copy(cb, dst.image, aspects);
         VkRect2D const whole = {{0, 0}, {W, H}};
         vkCmdSetScissor(cb, 0, 1, &whole);
         vkCmdSetStencilReference(cb, VK_STENCIL_FACE_FRONT_AND_BACK, 0);
         for (int p = 0; p < planes; ++p)
            for (int32_t s = 0; s < (int32_t)samples; ++s) {
               rbi.renderPass = plain_pass;
               rbi.framebuffer = plain_fb[p][s];
               vkCmdBeginRenderPass(cb, &rbi, VK_SUBPASS_CONTENTS_INLINE);
               vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, reader[p]);
               vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &set[p], 0, NULL);
               vkCmdPushConstants(cb, layout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, 4, &s);
               vkCmdDraw(cb, 3, 1, 0, 0);
               vkCmdEndRenderPass(cb);
            }
         wait_for_all(cb);
         for (int p = 0; p < planes; ++p)
            for (uint32_t s = 0; s < samples; ++s) {
               VkBufferImageCopy const out = {.bufferOffset = 4 * W * H * (8 * p + s), .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .imageExtent = {W, H, 1}};
               vkCmdCopyImageToBuffer(cb, plain[p][s].image, VK_IMAGE_LAYOUT_GENERAL, buffer, 1, &out);
            }
         wait_for_all(cb);
         MUST(vkEndCommandBuffer(cb));
         VkFenceCreateInfo const fci = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
         VkFence fence;
         MUST(vkCreateFence(device, &fci, NULL, &fence));
         VkSubmitInfo const si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cb};
         MUST(vkQueueSubmit(queue, 1, &si, fence));
         VkResult const done = vkWaitForFences(device, 1, &fence, VK_TRUE, 10000000000ull);
         if (done != VK_SUCCESS) { printf("FAIL  %s, %u samples: it isn't finished after 10 s (%d)\n", formats[f].name, samples, done); return 2; }
         int wrong[2] = {0, 0};
         for (int p = 0; p < planes; ++p)
            for (int s = 0; s < (int)samples; ++s)
               for (int y = 0; y < H; ++y)
                  for (int x = 0; x < W; ++x) {
                     int const in = x >= DX && x < DX + CW && y >= DY && y < DY + CH;
                     int const sx = x - DX + SX, sy = y - DY + SY;
                     int const want = p ? (in ? s * 16 + sx / BAND + 1 : CLEAR_STENCIL) : (in ? s * 1024 + sy * 32 + sx + 1 : CLEAR);
                     int const got = bytes[p][s][y][x][0] | bytes[p][s][y][x][1] << 8;
                     if (got != want && ++wrong[p] <= 4) printf("      %s of sample %d at %d,%d: %d, not %d\n", p ? "stencil" : "depth", s, x, y, got, want);
                  }
         printf("%s  %s, %u samples: of %d, %d depths and %d stencils wrong\n", wrong[0] || wrong[1] ? "FAIL" : "ok  ", formats[f].name, samples, (int)samples * W * H, wrong[0], wrong[1]);
         failed += wrong[0] != 0 || wrong[1] != 0;
      }
   }
   printf(failed ? "FAILED\n" : "PASSED\n");
   return failed != 0;
}
