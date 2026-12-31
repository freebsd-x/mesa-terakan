/* Tries VkEvent on the card: from the host, and from command buffers. Draws nothing.
 *   cc -o events events.c -I/usr/local/include -L/usr/local/lib -lvulkan
 *   VK_DRIVER_FILES=<the driver's .json> ./events
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>

static int failures;
#define CHECK(what, is_so) do { int ok_ = (is_so); printf("%s  %s\n", ok_ ? "ok  " : "FAIL", what); fflush(stdout); if (!ok_) ++failures; } while (0)
#define MUST(call) do { VkResult r_ = (call); if (r_ != VK_SUCCESS) { printf("FAIL  %s = %d\n", #call, r_); return 2; } } while (0)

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
   printf("device: %s, Vulkan %u.%u.%u\n", props.deviceName, VK_API_VERSION_MAJOR(props.apiVersion), VK_API_VERSION_MINOR(props.apiVersion), VK_API_VERSION_PATCH(props.apiVersion));
   if (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU) { printf("FAIL  that is not the card\n"); return 2; }

   float const priority = 1.0f;
   VkDeviceQueueCreateInfo const qci = {.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueFamilyIndex = 0, .queueCount = 1, .pQueuePriorities = &priority};
   VkDeviceCreateInfo const dci = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qci};
   VkDevice device;
   MUST(vkCreateDevice(physical, &dci, NULL, &device));
   VkQueue queue;
   vkGetDeviceQueue(device, 0, 0, &queue);
   VkCommandPoolCreateInfo const pci = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, .queueFamilyIndex = 0};
   VkCommandPool pool;
   MUST(vkCreateCommandPool(device, &pci, NULL, &pool));
   VkCommandBufferAllocateInfo const cai = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = pool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1};
   VkCommandBuffer cb;
   MUST(vkAllocateCommandBuffers(device, &cai, &cb));
   VkCommandBufferBeginInfo const begin = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
   VkSubmitInfo const submit = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cb};
   VkPipelineStageFlags const end = VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, start = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;

   VkEventCreateInfo const eci = {.sType = VK_STRUCTURE_TYPE_EVENT_CREATE_INFO};
   VkEvent a, b;
   MUST(vkCreateEvent(device, &eci, NULL, &a));
   MUST(vkCreateEvent(device, &eci, NULL, &b));

   CHECK("a new event is reset", vkGetEventStatus(device, a) == VK_EVENT_RESET);
   MUST(vkSetEvent(device, a));
   CHECK("set from the host", vkGetEventStatus(device, a) == VK_EVENT_SET);
   CHECK("the other is untouched", vkGetEventStatus(device, b) == VK_EVENT_RESET);
   MUST(vkResetEvent(device, a));
   CHECK("reset from the host", vkGetEventStatus(device, a) == VK_EVENT_RESET);

   MUST(vkBeginCommandBuffer(cb, &begin));
   vkCmdSetEvent(cb, a, end);
   MUST(vkEndCommandBuffer(cb));
   CHECK("recorded, not yet given to the card: still reset", vkGetEventStatus(device, a) == VK_EVENT_RESET);
   MUST(vkQueueSubmit(queue, 1, &submit, VK_NULL_HANDLE));
   MUST(vkQueueWaitIdle(queue));
   CHECK("set by the card", vkGetEventStatus(device, a) == VK_EVENT_SET);
   CHECK("the other is untouched", vkGetEventStatus(device, b) == VK_EVENT_RESET);

   MUST(vkSetEvent(device, b));
   MUST(vkBeginCommandBuffer(cb, &begin));
   vkCmdWaitEvents(cb, 1, &a, end, start, 0, NULL, 0, NULL, 0, NULL);
   vkCmdResetEvent(cb, a, end);
   vkCmdResetEvent(cb, b, end);
   vkCmdSetEvent(cb, b, end);
   MUST(vkEndCommandBuffer(cb));
   MUST(vkQueueSubmit(queue, 1, &submit, VK_NULL_HANDLE));
   MUST(vkQueueWaitIdle(queue));
   CHECK("waited for, then reset by the card", vkGetEventStatus(device, a) == VK_EVENT_RESET);
   CHECK("reset and set again in one buffer: set", vkGetEventStatus(device, b) == VK_EVENT_SET);

   for (int i = 0; i < 200 && !failures; ++i) {
      MUST(vkBeginCommandBuffer(cb, &begin));
      if (i & 1) vkCmdResetEvent(cb, a, end); else vkCmdSetEvent(cb, a, end);
      MUST(vkEndCommandBuffer(cb));
      MUST(vkQueueSubmit(queue, 1, &submit, VK_NULL_HANDLE));
      MUST(vkQueueWaitIdle(queue));
      if (vkGetEventStatus(device, a) != ((i & 1) ? VK_EVENT_RESET : VK_EVENT_SET)) { printf("FAIL  round %d\n", i); ++failures; }
   }
   CHECK("200 rounds of set and reset", failures == 0);

   vkDestroyEvent(device, a, NULL);
   vkDestroyEvent(device, b, NULL);
   vkDestroyEvent(device, VK_NULL_HANDLE, NULL);
   vkDestroyCommandPool(device, pool, NULL);
   vkDestroyDevice(device, NULL);
   vkDestroyInstance(instance, NULL);
   printf(failures ? "FAILED: %d\n" : "all passed\n", failures);
   return failures != 0;
}
