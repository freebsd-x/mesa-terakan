/* Tries vkCmdClearDepthStencilImage on the card (Vulkan 1.0): each depth and stencil format, for images
 * that can be drawn to as a depth buffer and for ones that can't, with two sizes (mip levels) and three
 * layers. All is cleared; then one level of one layer again, to other values; then the depth alone and
 * the stencil alone of other parts. Those that can be drawn to are then cleared by a render pass for each
 * layer of the first level, one after the other, as shadow maps are, and of the second, where it is only
 * the left part, so that the rest must stay. Every byte is copied to a buffer and looked at.
 *   cc -o clears clears.c -I/usr/local/include -L/usr/local/lib -lvulkan -lm
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>

#define MUST(call) do { VkResult r_ = (call); if (r_ != VK_SUCCESS) { printf("FAIL  %s = %d\n", #call, r_); return 2; } } while (0)
enum { W = 20, H = 12, LEVELS = 2, LAYERS = 3, LEFT = 3, PART = 2048, SIZE = PART * LEVELS * LAYERS * 2 };
#define D VK_IMAGE_ASPECT_DEPTH_BIT
#define S VK_IMAGE_ASPECT_STENCIL_BIT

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

static VkDeviceSize place(int level, int layer, int stencil) { return (VkDeviceSize)PART * (((stencil ? LEVELS : 0) + level) * LAYERS + layer); }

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

   VkBufferCreateInfo const bci = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = SIZE, .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT};
   VkBuffer buffer;
   MUST(vkCreateBuffer(device, &bci, NULL, &buffer));
   VkMemoryRequirements req;
   vkGetBufferMemoryRequirements(device, buffer, &req);
   VkMemoryAllocateInfo mai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = req.size, .memoryTypeIndex = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)};
   VkDeviceMemory memory;
   MUST(vkAllocateMemory(device, &mai, NULL, &memory));
   MUST(vkBindBufferMemory(device, buffer, memory, 0));
   uint8_t * bytes;
   MUST(vkMapMemory(device, memory, 0, SIZE, 0, (void **)&bytes));
   VkCommandPoolCreateInfo const cpci = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
   VkCommandPool commands;
   MUST(vkCreateCommandPool(device, &cpci, NULL, &commands));

   static struct { char const * name; VkFormat format; VkImageAspectFlags aspects; int bits; } const formats[] = {
      {"D16", VK_FORMAT_D16_UNORM, D, 16}, {"X8_D24", VK_FORMAT_X8_D24_UNORM_PACK32, D, 24}, {"D32", VK_FORMAT_D32_SFLOAT, D, 32},
      {"S8", VK_FORMAT_S8_UINT, S, 0}, {"D16_S8", VK_FORMAT_D16_UNORM_S8_UINT, D | S, 16}, {"D24_S8", VK_FORMAT_D24_UNORM_S8_UINT, D | S, 24}, {"D32_S8", VK_FORMAT_D32_SFLOAT_S8_UINT, D | S, 32}};
   int failures = 0, tried = 0;
   for (unsigned f = 0; f < sizeof(formats) / sizeof(formats[0]); ++f) for (int drawable = 1; drawable >= 0; --drawable) {
      VkImageAspectFlags const aspects = formats[f].aspects;
      VkImageUsageFlags const usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | (drawable ? VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT : 0);
      VkImageFormatProperties can;
      if (vkGetPhysicalDeviceImageFormatProperties(physical, formats[f].format, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL, usage, 0, &can) != VK_SUCCESS) { printf("--    %s, %s: not offered\n", formats[f].name, drawable ? "a depth buffer" : "only copied"); continue; }
      VkImageCreateInfo const imi = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = formats[f].format, .extent = {W, H, 1}, .mipLevels = LEVELS, .arrayLayers = LAYERS, .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = usage};
      VkImage image;
      MUST(vkCreateImage(device, &imi, NULL, &image));
      vkGetImageMemoryRequirements(device, image, &req);
      mai.allocationSize = req.size;
      mai.memoryTypeIndex = memory_type(req.memoryTypeBits, 0);
      VkDeviceMemory image_memory;
      MUST(vkAllocateMemory(device, &mai, NULL, &image_memory));
      MUST(vkBindImageMemory(device, image, image_memory, 0));
      memset(bytes, 0xEE, SIZE);

      VkCommandBufferAllocateInfo const cai = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = commands, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1};
      VkCommandBuffer cb;
      MUST(vkAllocateCommandBuffers(device, &cai, &cb));
      VkCommandBufferBeginInfo const begin = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
      MUST(vkBeginCommandBuffer(cb, &begin));
      VkImageMemoryBarrier b = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = image, .subresourceRange = {aspects, 0, LEVELS, 0, LAYERS}};
      vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &b);
      b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
      b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
      /* What each part is to hold in the end. */
      VkClearDepthStencilValue want[LEVELS][LAYERS];
      struct { VkClearDepthStencilValue value; VkImageAspectFlags aspects; uint32_t ranges; VkImageSubresourceRange range[2]; } const steps[] = {
         {{0.25f, 17}, D | S, 1, {{0, 0, VK_REMAINING_MIP_LEVELS, 0, VK_REMAINING_ARRAY_LAYERS}}},
         {{0.8f, 200}, D | S, 1, {{0, 1, 1, 1, 1}}},
         {{1.0f, 99}, D, 2, {{0, 0, 1, 0, 1}, {0, 1, 1, 2, 1}}},
         {{0.5f, 255}, S, 1, {{0, 0, 1, 0, 2}}}};
      for (unsigned s = 0; s < sizeof(steps) / sizeof(steps[0]); ++s) {
         VkImageAspectFlags const of = steps[s].aspects & aspects;
         if (of == 0) continue;
         VkImageSubresourceRange ranges[2];
         for (uint32_t i = 0; i < steps[s].ranges; ++i) {
            ranges[i] = steps[s].range[i];
            ranges[i].aspectMask = of;
            for (uint32_t level = ranges[i].baseMipLevel; level < LEVELS && level - ranges[i].baseMipLevel < ranges[i].levelCount; ++level)
               for (uint32_t layer = ranges[i].baseArrayLayer; layer < LAYERS && layer - ranges[i].baseArrayLayer < ranges[i].layerCount; ++layer) {
                  if (of & D) want[level][layer].depth = steps[s].value.depth;
                  if (of & S) want[level][layer].stencil = steps[s].value.stencil;
               }
         }
         vkCmdClearDepthStencilImage(cb, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &steps[s].value, steps[s].ranges, ranges);
         vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &b);
      }
      VkRenderPass pass = VK_NULL_HANDLE;
      VkImageView views[LEVELS * LAYERS] = {VK_NULL_HANDLE};
      VkFramebuffer framebuffers[LEVELS * LAYERS] = {VK_NULL_HANDLE};
      VkClearDepthStencilValue left[LAYERS];   /* of the second level */
      if (drawable) {
         VkAttachmentDescription const a = {.format = formats[f].format, .samples = VK_SAMPLE_COUNT_1_BIT, .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = VK_ATTACHMENT_STORE_OP_STORE, .stencilLoadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .stencilStoreOp = VK_ATTACHMENT_STORE_OP_STORE, .initialLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, .finalLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL};
         VkAttachmentReference const ref = {0, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
         VkSubpassDescription const sub = {.pDepthStencilAttachment = &ref};
         VkPipelineStageFlags const tests = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
         VkAccessFlags const use = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
         VkSubpassDependency const around[2] = {{VK_SUBPASS_EXTERNAL, 0, VK_PIPELINE_STAGE_TRANSFER_BIT, tests, VK_ACCESS_TRANSFER_WRITE_BIT, use, 0}, {0, VK_SUBPASS_EXTERNAL, tests, VK_PIPELINE_STAGE_TRANSFER_BIT, use, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT, 0}};
         VkRenderPassCreateInfo const rpci = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO, .attachmentCount = 1, .pAttachments = &a, .subpassCount = 1, .pSubpasses = &sub, .dependencyCount = 2, .pDependencies = around};
         MUST(vkCreateRenderPass(device, &rpci, NULL, &pass));
         for (uint32_t k = 0; k < LEVELS * LAYERS; ++k) {
            uint32_t const level = k / LAYERS, layer = k % LAYERS, w = W >> level, h = H >> level;
            VkImageViewCreateInfo const vci = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = image, .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = formats[f].format, .subresourceRange = {aspects, level, 1, layer, 1}};
            MUST(vkCreateImageView(device, &vci, NULL, &views[k]));
            VkFramebufferCreateInfo const fci = {.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO, .renderPass = pass, .attachmentCount = 1, .pAttachments = &views[k], .width = w, .height = h, .layers = 1};
            MUST(vkCreateFramebuffer(device, &fci, NULL, &framebuffers[k]));
            VkClearValue const value = {.depthStencil = {0.125f * (float)(k + 1), 31 + k}};
            if (level == 0) want[0][layer] = value.depthStencil; else left[layer] = value.depthStencil;
            VkRenderPassBeginInfo const rbi = {.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, .renderPass = pass, .framebuffer = framebuffers[k], .renderArea = {{0, 0}, {level == 0 ? w : LEFT, h}}, .clearValueCount = 1, .pClearValues = &value};
            vkCmdBeginRenderPass(cb, &rbi, VK_SUBPASS_CONTENTS_INLINE);
            vkCmdEndRenderPass(cb);
         }
      }
      b.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
      b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
      vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &b);
      for (int stencil = 0; stencil < 2; ++stencil) if (aspects & (stencil ? S : D))
         for (int level = 0; level < LEVELS; ++level) for (int layer = 0; layer < LAYERS; ++layer) {
            VkBufferImageCopy const region = {.bufferOffset = place(level, layer, stencil), .imageSubresource = {stencil ? S : D, level, layer, 1}, .imageExtent = {W >> level, H >> level, 1}};
            vkCmdCopyImageToBuffer(cb, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, buffer, 1, &region);
         }
      VkMemoryBarrier const to_host = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT};
      vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &to_host, 0, NULL, 0, NULL);
      MUST(vkEndCommandBuffer(cb));
      VkSubmitInfo const submit = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cb};
      MUST(vkQueueSubmit(queue, 1, &submit, VK_NULL_HANDLE));
      MUST(vkQueueWaitIdle(queue));

      int wrong = 0;
      for (int stencil = 0; stencil < 2; ++stencil) if (aspects & (stencil ? S : D))
         for (int level = 0; level < LEVELS; ++level) for (int layer = 0; layer < LAYERS; ++layer) {
            uint8_t const * const from = bytes + place(level, layer, stencil);
            int bad = 0;
            double first = 0, first_wanted = 0;
            for (int i = 0; i < (W >> level) * (H >> level); ++i) {
               VkClearDepthStencilValue const here = drawable && level == 1 && i % (W >> level) < LEFT ? left[layer] : want[level][layer];
               double got, wanted = stencil ? here.stencil : here.depth;
               if (stencil) got = from[i];
               else if (formats[f].bits == 16) { uint16_t v; memcpy(&v, from + 2 * i, 2); got = v / 65535.0; }
               else if (formats[f].bits == 24) { uint32_t v; memcpy(&v, from + 4 * i, 4); got = (v & 0xffffff) / 16777215.0; }
               else { float v; memcpy(&v, from + 4 * i, 4); got = v; }
               if (!(fabs(got - wanted) <= (stencil ? 0 : formats[f].bits == 16 ? 1.0 / 65535 : 1e-6)) && bad++ == 0) { first = got; first_wanted = wanted; }
            }
            if (bad) printf("FAIL  %s, %s: %s, level %d, layer %d: %d wrong, the first %g (wanted %g)\n", formats[f].name, drawable ? "a depth buffer" : "only copied", stencil ? "stencil" : "depth", level, layer, bad, first, first_wanted);
            wrong += bad != 0;
         }
      if (!wrong) printf("ok    %s, %s\n", formats[f].name, drawable ? "a depth buffer" : "only copied");
      failures += wrong;
      ++tried;
      vkFreeCommandBuffers(device, commands, 1, &cb);
      for (uint32_t k = 0; k < LEVELS * LAYERS; ++k) {
         vkDestroyFramebuffer(device, framebuffers[k], NULL);
         vkDestroyImageView(device, views[k], NULL);
      }
      vkDestroyRenderPass(device, pass, NULL);
      vkDestroyImage(device, image, NULL);
      vkFreeMemory(device, image_memory, NULL);
   }
   if (failures || tried == 0) printf("FAILED: %d\n", failures); else printf("PASSED (%d)\n", tried);
   return failures != 0 || tried == 0;
}
