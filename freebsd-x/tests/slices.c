/* Tries copies between a 3D picture's slices and an array's layers on the card (Vulkan 1.1, from
 * VK_KHR_maintenance1): 4x2 with three slices or layers, every pixel different.
 *   1. slices 1 and 2 into layers 0 and 1;   2. layers 1 and 2 into slices 0 and 1.
 *   cc -o slices slices.c -I/usr/local/include -L/usr/local/lib -lvulkan
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>

#define MUST(call) do { VkResult r_ = (call); if (r_ != VK_SUCCESS) { printf("FAIL  %s = %d\n", #call, r_); return 2; } } while (0)
enum { W = 4, H = 2, D = 3, ONE = W * H, ALL = ONE * D };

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
   char const * const instance_extensions[] = {"VK_KHR_device_group_creation"};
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
   if (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU && getenv("TRY_ON_CPU") == NULL) { printf("FAIL  that is not the card\n"); return 2; }
   float const priority = 1.0f;
   VkDeviceQueueCreateInfo const qci = {.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueCount = 1, .pQueuePriorities = &priority};
   char const * const device_extensions[] = {"VK_KHR_device_group"};
   VkDeviceCreateInfo const dci = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qci, .enabledExtensionCount = 1, .ppEnabledExtensionNames = device_extensions};
   VkDevice device;
   MUST(vkCreateDevice(physical, &dci, NULL, &device));
   VkQueue queue;
   vkGetDeviceQueue(device, 0, 0, &queue);

   /* In the buffer: the source, then what each of the two copies left (all layers or slices). */
   VkDeviceSize const size = 4 * ALL * 3;
   VkBufferCreateInfo const bci = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = size, .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT};
   VkBuffer buffer;
   MUST(vkCreateBuffer(device, &bci, NULL, &buffer));
   VkMemoryRequirements req;
   vkGetBufferMemoryRequirements(device, buffer, &req);
   VkMemoryAllocateInfo mai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = req.size, .memoryTypeIndex = memory_type(physical, req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)};
   VkDeviceMemory memory;
   MUST(vkAllocateMemory(device, &mai, NULL, &memory));
   MUST(vkBindBufferMemory(device, buffer, memory, 0));
   uint32_t * words;
   MUST(vkMapMemory(device, memory, 0, size, 0, (void **)&words));
   for (uint32_t i = 0; i < ALL * 3; ++i) words[i] = i < ALL ? 0xff000000u + 0x010101u * (i + 1) : 7;

   /* 0: 3D, source; 1: array, copied to; 2: array, source; 3: 3D, copied to. */
   VkImage images[4];
   for (int i = 0; i < 4; ++i) {
      int const is_3d = i == 0 || i == 3;
      VkImageCreateInfo const imi = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = is_3d ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D, .format = VK_FORMAT_R8G8B8A8_UNORM, .extent = {W, H, is_3d ? D : 1}, .mipLevels = 1, .arrayLayers = is_3d ? 1 : D, .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT};
      MUST(vkCreateImage(device, &imi, NULL, &images[i]));
      vkGetImageMemoryRequirements(device, images[i], &req);
      mai.allocationSize = req.size;
      mai.memoryTypeIndex = memory_type(physical, req.memoryTypeBits, 0);
      VkDeviceMemory image_memory;
      MUST(vkAllocateMemory(device, &mai, NULL, &image_memory));
      MUST(vkBindImageMemory(device, images[i], image_memory, 0));
   }

   VkCommandPoolCreateInfo const pci = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
   VkCommandPool pool;
   MUST(vkCreateCommandPool(device, &pci, NULL, &pool));
   VkCommandBufferAllocateInfo const cai = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = pool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1};
   VkCommandBuffer cb;
   MUST(vkAllocateCommandBuffers(device, &cai, &cb));
   VkCommandBufferBeginInfo const begin = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
   MUST(vkBeginCommandBuffer(cb, &begin));
   VkImageMemoryBarrier to_general[4];
   for (int i = 0; i < 4; ++i)
      to_general[i] = (VkImageMemoryBarrier){.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT, .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_GENERAL, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = images[i], .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, VK_REMAINING_ARRAY_LAYERS}};
   vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 4, to_general);
   VkMemoryBarrier const then = {.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT};
#define THEN() vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &then, 0, NULL, 0, NULL)
   VkClearColorValue const black = {.float32 = {0, 0, 0, 0}};
   VkImageSubresourceRange const whole_3d = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}, whole_array = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, D};
   vkCmdClearColorImage(cb, images[1], VK_IMAGE_LAYOUT_GENERAL, &black, 1, &whole_array);
   vkCmdClearColorImage(cb, images[3], VK_IMAGE_LAYOUT_GENERAL, &black, 1, &whole_3d);
   VkBufferImageCopy in_3d = {.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .imageExtent = {W, H, D}};
   VkBufferImageCopy in_array = {.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, D}, .imageExtent = {W, H, 1}};
   vkCmdCopyBufferToImage(cb, buffer, images[0], VK_IMAGE_LAYOUT_GENERAL, 1, &in_3d);
   vkCmdCopyBufferToImage(cb, buffer, images[2], VK_IMAGE_LAYOUT_GENERAL, 1, &in_array);
   THEN();
   VkImageCopy const to_layers = {.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .srcOffset = {0, 0, 1}, .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 2}, .extent = {W, H, 2}};
   vkCmdCopyImage(cb, images[0], VK_IMAGE_LAYOUT_GENERAL, images[1], VK_IMAGE_LAYOUT_GENERAL, 1, &to_layers);
   VkImageCopy const to_slices = {.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 2}, .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .extent = {W, H, 2}};
   vkCmdCopyImage(cb, images[2], VK_IMAGE_LAYOUT_GENERAL, images[3], VK_IMAGE_LAYOUT_GENERAL, 1, &to_slices);
   THEN();
   in_array.bufferOffset = 4 * ALL;
   vkCmdCopyImageToBuffer(cb, images[1], VK_IMAGE_LAYOUT_GENERAL, buffer, 1, &in_array);
   in_3d.bufferOffset = 4 * ALL * 2;
   vkCmdCopyImageToBuffer(cb, images[3], VK_IMAGE_LAYOUT_GENERAL, buffer, 1, &in_3d);
   MUST(vkEndCommandBuffer(cb));
   VkSubmitInfo const submit = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cb};
   MUST(vkQueueSubmit(queue, 1, &submit, VK_NULL_HANDLE));
   MUST(vkQueueWaitIdle(queue));

   int failures = 0;
   for (int copy = 0; copy < 2; ++copy) {
      for (int z = 0; z < D; ++z) {
         int wrong = 0;
         uint32_t const * got = words + ALL * (copy + 1) + ONE * z;
         for (int i = 0; i < ONE; ++i) wrong += got[i] != (z < 2 ? words[ONE * (z + 1) + i] : 0u);
         printf("%s  %s %d: %s (first pixel %08x, %d of %d wrong)\n", wrong ? "FAIL" : "ok  ", copy ? "slice" : "layer", z, z < 2 ? (copy ? "from the next layer" : "from the next slice") : "left as cleared", got[0], wrong, ONE);
         failures += wrong != 0;
      }
   }
   printf(failures ? "FAILED: %d\n" : "all passed\n", failures);
   return failures != 0;
}
