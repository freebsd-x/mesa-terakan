/* Tries storage images of every format that shaderStorageImageExtendedFormats asks for, and of the
 * others, written and read without saying the format in the shader
 * (shaderStorageImageReadWithoutFormat, shaderStorageImageWriteWithoutFormat): what the copied bytes
 * hold, what the run that wrote them reads, and what a later run reads. Needs compute.
 *   for k in 0 1 2; do glslangValidator -V --quiet -DKIND=$k --vn formats_write_$k -o formats_write_$k.h formats.comp
 *   glslangValidator -V --quiet -DKIND=$k -DREAD --vn formats_read_$k -o formats_read_$k.h formats.comp; done
 *   cc -o formats formats.c -I/usr/local/include -L/usr/local/lib -lvulkan -lm
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>
#include "formats_write_0.h"
#include "formats_write_1.h"
#include "formats_write_2.h"
#include "formats_read_0.h"
#include "formats_read_1.h"
#include "formats_read_2.h"

#define MUST(call) do { VkResult r_ = (call); if (r_ != VK_SUCCESS) { printf("FAIL  %s = %d\n", #call, r_); return 2; } } while (0)
enum { W = 16, H = 4, TEXELS = W * H, RAW = TEXELS * 16, SEEN = TEXELS * 16, ONE = RAW + 2 * SEEN };
enum type { UNORM, SNORM, SFLOAT, UFLOAT, UINT, SINT };
#define F(x) VK_FORMAT_##x, #x
static struct { VkFormat format; char const * name; enum type type; int bits[4]; } const formats[] = {
   {F(R16G16_SFLOAT), SFLOAT, {16, 16}}, {F(B10G11R11_UFLOAT_PACK32), UFLOAT, {11, 11, 10}}, {F(R16_SFLOAT), SFLOAT, {16}},
   {F(R16G16B16A16_UNORM), UNORM, {16, 16, 16, 16}}, {F(A2B10G10R10_UNORM_PACK32), UNORM, {10, 10, 10, 2}}, {F(R16G16_UNORM), UNORM, {16, 16}},
   {F(R8G8_UNORM), UNORM, {8, 8}}, {F(R16_UNORM), UNORM, {16}}, {F(R8_UNORM), UNORM, {8}},
   {F(R16G16B16A16_SNORM), SNORM, {16, 16, 16, 16}}, {F(R16G16_SNORM), SNORM, {16, 16}}, {F(R8G8_SNORM), SNORM, {8, 8}}, {F(R16_SNORM), SNORM, {16}}, {F(R8_SNORM), SNORM, {8}},
   {F(R16G16_SINT), SINT, {16, 16}}, {F(R8G8_SINT), SINT, {8, 8}}, {F(R16_SINT), SINT, {16}}, {F(R8_SINT), SINT, {8}},
   {F(A2B10G10R10_UINT_PACK32), UINT, {10, 10, 10, 2}}, {F(R16G16_UINT), UINT, {16, 16}}, {F(R8G8_UINT), UINT, {8, 8}}, {F(R16_UINT), UINT, {16}}, {F(R8_UINT), UINT, {8}},
   /* Those that every driver has. */
   {F(R8G8B8A8_UNORM), UNORM, {8, 8, 8, 8}}, {F(R8G8B8A8_SNORM), SNORM, {8, 8, 8, 8}}, {F(R8G8B8A8_UINT), UINT, {8, 8, 8, 8}}, {F(R8G8B8A8_SINT), SINT, {8, 8, 8, 8}},
   {F(R16G16B16A16_SFLOAT), SFLOAT, {16, 16, 16, 16}}, {F(R16G16B16A16_UINT), UINT, {16, 16, 16, 16}}, {F(R16G16B16A16_SINT), SINT, {16, 16, 16, 16}},
   {F(R32_SFLOAT), SFLOAT, {32}}, {F(R32_UINT), UINT, {32}}, {F(R32_SINT), SINT, {32}}, {F(R32G32_SFLOAT), SFLOAT, {32, 32}}, {F(R32G32_UINT), UINT, {32, 32}}, {F(R32G32_SINT), SINT, {32, 32}},
   {F(R32G32B32A32_SFLOAT), SFLOAT, {32, 32, 32, 32}}, {F(R32G32B32A32_UINT), UINT, {32, 32, 32, 32}}, {F(R32G32B32A32_SINT), SINT, {32, 32, 32, 32}}};
enum { N = sizeof(formats) / sizeof(formats[0]) };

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

/* What a channel's bits mean. */
static double meaning(enum type type, int bits, uint32_t raw)
{
   int32_t const with_sign = (int32_t)(raw << (32 - bits)) >> (32 - bits);
   switch (type) {
   case UNORM: return raw / (double)((1u << bits) - 1);
   case SNORM: return fmax(with_sign / (double)((1u << (bits - 1)) - 1), -1.0);
   case UINT: return raw;
   case SINT: return with_sign;
   default: break;
   }
   if (bits == 32) { float f; memcpy(&f, &raw, 4); return f; }
   int const fraction = bits == 16 ? 10 : bits - 5;
   double const f = (raw & ((1u << fraction) - 1)) / (double)(1u << fraction);
   int const e = raw >> fraction & 31;
   double const size = e == 0 ? ldexp(f, -14) : ldexp(1 + f, e - 15);
   return bits == 16 && raw >> 15 ? -size : size;
}

/* What the shader writes. */
static double written(enum type type, int x, int y, int c)
{
   int const n = (x + y * 5 + c * 3) % 16;
   switch (type) {
   case UNORM: return n / 15.0;
   case SNORM: return n / 7.5 - 1.0;
   case SFLOAT: return n * 0.75 - 4.0;
   case UFLOAT: return n * 0.75;
   case UINT: return c == 3 ? (n + y) & 3 : n * 8 + y;
   default: return n * 8 - 64 + y;
   }
}

static int make_pipeline(VkPipeline * out, VkPipelineLayout layout, uint32_t const * code, size_t size)
{
   VkShaderModuleCreateInfo const smci = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = size, .pCode = code};
   VkShaderModule module;
   MUST(vkCreateShaderModule(device, &smci, NULL, &module));
   VkComputePipelineCreateInfo const cp = {.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = module, .pName = "main"}, .layout = layout};
   MUST(vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &cp, NULL, out));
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
   VkQueueFamilyProperties family;
   n = 1;
   vkGetPhysicalDeviceQueueFamilyProperties(physical, &n, &family);
   if (!(family.queueFlags & VK_QUEUE_COMPUTE_BIT)) { printf("FAIL  compute isn't offered\n"); return 2; }
   VkPhysicalDeviceFeatures can;
   vkGetPhysicalDeviceFeatures(physical, &can);
   if (!can.shaderStorageImageExtendedFormats || !can.shaderStorageImageReadWithoutFormat || !can.shaderStorageImageWriteWithoutFormat) { printf("FAIL  the features aren't offered\n"); return 2; }
   VkPhysicalDeviceFeatures const enabled = {.shaderStorageImageExtendedFormats = VK_TRUE, .shaderStorageImageReadWithoutFormat = VK_TRUE, .shaderStorageImageWriteWithoutFormat = VK_TRUE};
   float const priority = 1.0f;
   VkDeviceQueueCreateInfo const qci = {.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueCount = 1, .pQueuePriorities = &priority};
   VkDeviceCreateInfo const dci = {.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qci, .pEnabledFeatures = &enabled};
   MUST(vkCreateDevice(physical, &dci, NULL, &device));
   VkQueue queue;
   vkGetDeviceQueue(device, 0, 0, &queue);

   /* For each format the bytes of the image, what the writing run read, and what the later one read. */
   VkDeviceSize const size = (VkDeviceSize)ONE * N;
   VkBufferCreateInfo const bci = {.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = size, .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT};
   VkBuffer buffer;
   MUST(vkCreateBuffer(device, &bci, NULL, &buffer));
   VkMemoryRequirements req;
   vkGetBufferMemoryRequirements(device, buffer, &req);
   VkMemoryAllocateInfo const mai = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = req.size, .memoryTypeIndex = memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)};
   VkDeviceMemory memory;
   MUST(vkAllocateMemory(device, &mai, NULL, &memory));
   MUST(vkBindBufferMemory(device, buffer, memory, 0));
   uint8_t * bytes;
   MUST(vkMapMemory(device, memory, 0, size, 0, (void **)&bytes));
   memset(bytes, 77, size);

   VkDescriptorSetLayoutBinding const binds[2] = {{.binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT}, {.binding = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT}};
   VkDescriptorSetLayoutCreateInfo const slci = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 2, .pBindings = binds};
   VkDescriptorSetLayout set_layout;
   MUST(vkCreateDescriptorSetLayout(device, &slci, NULL, &set_layout));
   VkPushConstantRange const push = {VK_SHADER_STAGE_COMPUTE_BIT, 0, 4};
   VkPipelineLayoutCreateInfo const plci = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &set_layout, .pushConstantRangeCount = 1, .pPushConstantRanges = &push};
   VkPipelineLayout layout;
   MUST(vkCreatePipelineLayout(device, &plci, NULL, &layout));
   VkPipeline pipelines[3][2];
   if (make_pipeline(&pipelines[0][0], layout, formats_write_0, sizeof(formats_write_0)) || make_pipeline(&pipelines[0][1], layout, formats_read_0, sizeof(formats_read_0)) ||
       make_pipeline(&pipelines[1][0], layout, formats_write_1, sizeof(formats_write_1)) || make_pipeline(&pipelines[1][1], layout, formats_read_1, sizeof(formats_read_1)) ||
       make_pipeline(&pipelines[2][0], layout, formats_write_2, sizeof(formats_write_2)) || make_pipeline(&pipelines[2][1], layout, formats_read_2, sizeof(formats_read_2))) return 2;
   VkDescriptorPoolSize const ps[2] = {{VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 2 * N}, {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2 * N}};
   VkDescriptorPoolCreateInfo const dpci = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 2 * N, .poolSizeCount = 2, .pPoolSizes = ps};
   VkDescriptorPool pool;
   MUST(vkCreateDescriptorPool(device, &dpci, NULL, &pool));
   VkCommandPoolCreateInfo const cpci = {.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
   VkCommandPool commands;
   MUST(vkCreateCommandPool(device, &cpci, NULL, &commands));
   VkCommandBufferAllocateInfo const cbai = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = commands, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1};
   VkCommandBuffer cb;
   MUST(vkAllocateCommandBuffers(device, &cbai, &cb));
   VkCommandBufferBeginInfo const begin = {.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
   MUST(vkBeginCommandBuffer(cb, &begin));

   int failed = 0, offered[N];
   for (int f = 0; f < N; ++f) {
      VkFormatProperties fp;
      vkGetPhysicalDeviceFormatProperties(physical, formats[f].format, &fp);
      offered[f] = (fp.optimalTilingFeatures & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT) != 0;
      if (!offered[f]) { printf("FAIL  %s isn't offered\n", formats[f].name); ++failed; continue; }
      VkImageCreateInfo const ic = {.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = formats[f].format, .extent = {W, H, 1}, .mipLevels = 1, .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_STORAGE_BIT};
      VkImage image;
      MUST(vkCreateImage(device, &ic, NULL, &image));
      vkGetImageMemoryRequirements(device, image, &req);
      VkMemoryAllocateInfo const ma = {.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = req.size, .memoryTypeIndex = memory_type(req.memoryTypeBits, 0)};
      VkDeviceMemory im;
      MUST(vkAllocateMemory(device, &ma, NULL, &im));
      MUST(vkBindImageMemory(device, image, im, 0));
      VkImageSubresourceRange const range = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
      VkImageViewCreateInfo const vci = {.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = image, .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = formats[f].format, .subresourceRange = range};
      VkImageView view;
      MUST(vkCreateImageView(device, &vci, NULL, &view));
      VkImageMemoryBarrier const to = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT, .newLayout = VK_IMAGE_LAYOUT_GENERAL, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = image, .subresourceRange = range};
      vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0, NULL, 1, &to);
      enum type const t = formats[f].type;
      int32_t const value_range = t <= UFLOAT ? (int32_t)t : 0;
      for (int pass = 0; pass < 2; ++pass) {
         VkDescriptorSetAllocateInfo const dsai = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = pool, .descriptorSetCount = 1, .pSetLayouts = &set_layout};
         VkDescriptorSet set;
         MUST(vkAllocateDescriptorSets(device, &dsai, &set));
         VkDescriptorImageInfo const dii = {VK_NULL_HANDLE, view, VK_IMAGE_LAYOUT_GENERAL};
         VkDescriptorBufferInfo const dbi = {buffer, (VkDeviceSize)ONE * f + RAW + SEEN * pass, SEEN};
         VkWriteDescriptorSet const w[2] = {{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = 0, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, .pImageInfo = &dii}, {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = 1, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &dbi}};
         vkUpdateDescriptorSets(device, 2, w, 0, NULL);
         vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipelines[t == UINT ? 1 : t == SINT ? 2 : 0][pass]);
         vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &set, 0, NULL);
         vkCmdPushConstants(cb, layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, 4, &value_range);
         vkCmdDispatch(cb, W / 8, H / 4, 1);
         wait_for_all(cb);
      }
      VkBufferImageCopy const out = {.bufferOffset = (VkDeviceSize)ONE * f, .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .imageExtent = {W, H, 1}};
      vkCmdCopyImageToBuffer(cb, image, VK_IMAGE_LAYOUT_GENERAL, buffer, 1, &out);
      wait_for_all(cb);
   }
   MUST(vkEndCommandBuffer(cb));
   VkFenceCreateInfo const fci = {.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
   VkFence fence;
   MUST(vkCreateFence(device, &fci, NULL, &fence));
   VkSubmitInfo const si = {.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cb};
   MUST(vkQueueSubmit(queue, 1, &si, fence));
   VkResult const done = vkWaitForFences(device, 1, &fence, VK_TRUE, 10000000000ull);
   if (done != VK_SUCCESS) { printf("FAIL  it isn't finished after 10 s (%d)\n", done); return 2; }

   for (int f = 0; f < N; ++f) {
      if (!offered[f]) continue;
      enum type const t = formats[f].type;
      int const * const bits = formats[f].bits;
      int const texel_bytes = (bits[0] + bits[1] + bits[2] + bits[3]) / 8;
      int wrong[3] = {0}, said = 0;
      static char const * const where[3] = {"stored", "read at once", "read later"};
      for (int i = 0; i < TEXELS; ++i) {
         uint8_t texel[16] = {0};
         memcpy(texel, bytes + (size_t)ONE * f + (size_t)i * texel_bytes, texel_bytes);
         int at = 0;
         for (int c = 0; c < 4; ++c) {
            int const b = bits[c];
            double stored = c == 3;   /* (what a channel that isn't there reads as) */
            if (b) {
               uint32_t raw = 0;
               for (int k = 0; k < b; ++k) raw |= (uint32_t)(texel[(at + k) / 8] >> (at + k) % 8 & 1) << k;
               at += b;
               stored = meaning(t, b, raw);
               double const want = written(t, i % W, i / W, c);
               double const step = t == UNORM ? 1.01 / ((1u << b) - 1) : t == SNORM ? 1.01 / ((1u << (b - 1)) - 1) : t == SFLOAT || t == UFLOAT ? (b < 16 ? 0.26 : 0.01) : 0;
               if (!(fabs(stored - want) <= step)) { ++wrong[0]; if (said++ < 4) printf("      %s, channel %d of %d,%d: %g, not %g\n", where[0], c, i % W, i / W, stored, want); }
            }
            for (int pass = 0; pass < 2; ++pass) {
               uint32_t seen;
               memcpy(&seen, bytes + (size_t)ONE * f + RAW + SEEN * pass + (size_t)i * 16 + c * 4, 4);
               float as_float;
               memcpy(&as_float, &seen, 4);
               double const got = t == UINT ? (double)seen : t == SINT ? (double)(int32_t)seen : as_float;
               if (!(fabs(got - stored) <= 1e-5)) { ++wrong[1 + pass]; if (said++ < 4) printf("      %s, channel %d of %d,%d: %g, not %g\n", where[1 + pass], c, i % W, i / W, got, stored); }
            }
         }
      }
      int const bad = wrong[0] || wrong[1] || wrong[2];
      printf("%s  %s: stored %d, read at once %d, read later %d wrong\n", bad ? "FAIL" : "ok  ", formats[f].name, wrong[0], wrong[1], wrong[2]);
      failed += bad;
   }
   printf(failed ? "FAILED\n" : "PASSED\n");
   return failed != 0;
}
