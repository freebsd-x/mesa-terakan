/* Tries barriers that name only what a copy has written, a depth image or a buffer, on the card
 * (Vulkan 1.0): numbers go from a buffer to a depth image, to another one, to a buffer on the card,
 * to a third depth image and back, with a barrier for that one image or buffer after each copy.
 *   cc -o flushes flushes.c -I/usr/local/include -L/usr/local/lib -lvulkan
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <vulkan/vulkan.h>

#define MUST(call) do { VkResult r_ = (call); if (r_ != VK_SUCCESS) { printf("FAIL  %s = %d\n", #call, r_); return 2; } } while (0)
enum { W = 64, H = 64 };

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

/* After a copy, before the next. */
static void wait_for_image(VkCommandBuffer cb, VkImage image, VkImageLayout from)
{
   VkImageMemoryBarrier const b = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .srcAccessMask = from == VK_IMAGE_LAYOUT_UNDEFINED ? 0 : VK_ACCESS_TRANSFER_WRITE_BIT, .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT, .oldLayout = from, .newLayout = VK_IMAGE_LAYOUT_GENERAL, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = image, .subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1}};
   vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &b);
}

static void wait_for_buffer(VkCommandBuffer cb, VkBuffer buffer, VkPipelineStageFlags stage, VkAccessFlags access)
{
   VkBufferMemoryBarrier const b = {.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .dstAccessMask = access, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .buffer = buffer, .size = VK_WHOLE_SIZE};
   vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, stage, 0, 0, NULL, 1, &b, 0, NULL);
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

   VkDeviceSize const size = 4 * W * H * 2;
   VkBufferCreateInfo const bci = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = size, .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT};
   VkBuffer buffer;
   MUST(vkCreateBuffer(device, &bci, NULL, &buffer));
   VkMemoryRequirements req;
   vkGetBufferMemoryRequirements(device, buffer, &req);
   VkMemoryAllocateInfo const mai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = req.size, .memoryTypeIndex = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)};
   VkDeviceMemory memory;
   MUST(vkAllocateMemory(device, &mai, NULL, &memory));
   MUST(vkBindBufferMemory(device, buffer, memory, 0));
   float (*numbers)[H][W];
   MUST(vkMapMemory(device, memory, 0, size, 0, (void **)&numbers));

   for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) { numbers[0][y][x] = (float)(y * W + x + 1) / (W * H + 1); numbers[1][y][x] = 7; }
   VkBuffer middle;
   MUST(vkCreateBuffer(device, &bci, NULL, &middle));
   vkGetBufferMemoryRequirements(device, middle, &req);
   VkMemoryAllocateInfo const mmai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = req.size, .memoryTypeIndex = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)};
   VkDeviceMemory middle_memory;
   MUST(vkAllocateMemory(device, &mmai, NULL, &middle_memory));
   MUST(vkBindBufferMemory(device, middle, middle_memory, 0));
   VkImage images[3];
   for (int i = 0; i < 3; ++i) {
      VkImageCreateInfo const ic = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = VK_FORMAT_D32_SFLOAT, .extent = {W, H, 1}, .mipLevels = 1, .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT};
      MUST(vkCreateImage(device, &ic, NULL, &images[i]));
      vkGetImageMemoryRequirements(device, images[i], &req);
      VkMemoryAllocateInfo const imai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = req.size, .memoryTypeIndex = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)};
      VkDeviceMemory image_memory;
      MUST(vkAllocateMemory(device, &imai, NULL, &image_memory));
      MUST(vkBindImageMemory(device, images[i], image_memory, 0));
   }
   VkCommandPoolCreateInfo const cpci = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
   VkCommandPool commands;
   MUST(vkCreateCommandPool(device, &cpci, NULL, &commands));
   VkCommandBufferAllocateInfo const cbai = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = commands, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1};
   VkCommandBuffer cb;
   MUST(vkAllocateCommandBuffers(device, &cbai, &cb));
   VkCommandBufferBeginInfo const begin = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
   MUST(vkBeginCommandBuffer(cb, &begin));
   for (int i = 0; i < 3; ++i) wait_for_image(cb, images[i], VK_IMAGE_LAYOUT_UNDEFINED);
   VkImageSubresourceLayers const layers = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, 1};
   VkBufferImageCopy const whole = {.imageSubresource = layers, .imageExtent = {W, H, 1}};
   VkImageCopy const copy = {.srcSubresource = layers, .dstSubresource = layers, .extent = {W, H, 1}};
   vkCmdCopyBufferToImage(cb, buffer, images[0], VK_IMAGE_LAYOUT_GENERAL, 1, &whole);
   wait_for_image(cb, images[0], VK_IMAGE_LAYOUT_GENERAL);
   vkCmdCopyImage(cb, images[0], VK_IMAGE_LAYOUT_GENERAL, images[1], VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
   wait_for_image(cb, images[1], VK_IMAGE_LAYOUT_GENERAL);
   vkCmdCopyImageToBuffer(cb, images[1], VK_IMAGE_LAYOUT_GENERAL, middle, 1, &whole);
   wait_for_buffer(cb, middle, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_READ_BIT);
   vkCmdCopyBufferToImage(cb, middle, images[2], VK_IMAGE_LAYOUT_GENERAL, 1, &whole);
   wait_for_image(cb, images[2], VK_IMAGE_LAYOUT_GENERAL);
   VkBufferImageCopy const back = {.bufferOffset = 4 * W * H, .imageSubresource = layers, .imageExtent = {W, H, 1}};
   vkCmdCopyImageToBuffer(cb, images[2], VK_IMAGE_LAYOUT_GENERAL, buffer, 1, &back);
   wait_for_buffer(cb, buffer, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_HOST_READ_BIT);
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
      for (int x = 0; x < W; ++x)
         if (numbers[1][y][x] != numbers[0][y][x] && ++wrong <= 6) printf("      %d,%d: %g, not %g\n", x, y, numbers[1][y][x], numbers[0][y][x]);
   printf("%s  %d of %d depths wrong\n", wrong ? "FAIL" : "ok  ", wrong, W * H);
   printf(wrong ? "FAILED\n" : "PASSED\n");
   return wrong != 0;
}
