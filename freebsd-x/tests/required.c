/* Compares what the device offers with what Vulkan 1.0 requires of every device: the formats (section
 * "Required Format Support"), the limits ("Limit Requirements"), sample counts and the one feature.
 * Draws nothing.
 *   cc -o required required.c -I/usr/local/include -L/usr/local/lib -lvulkan
 */
#include <stdio.h>
#include <string.h>
#include <vulkan/vulkan.h>

enum {
   S = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT, L = VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT, I = VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT,
   IA = VK_FORMAT_FEATURE_STORAGE_IMAGE_ATOMIC_BIT, C = VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT, B = VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT,
   D = VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT, BS = VK_FORMAT_FEATURE_BLIT_SRC_BIT, BD = VK_FORMAT_FEATURE_BLIT_DST_BIT,
   V = VK_FORMAT_FEATURE_VERTEX_BUFFER_BIT, UT = VK_FORMAT_FEATURE_UNIFORM_TEXEL_BUFFER_BIT, ST = VK_FORMAT_FEATURE_STORAGE_TEXEL_BUFFER_BIT, STA = VK_FORMAT_FEATURE_STORAGE_TEXEL_BUFFER_ATOMIC_BIT,
   TEX = S | BS, TEXL = S | BS | L, RT = C | BD, RTB = C | BD | B,
};
#define F(name, image, buffer) {VK_FORMAT_##name, #name, image, buffer}
static struct { VkFormat format; char const * name; VkFormatFeatureFlags image, buffer; } const formats[] = {
   F(B4G4R4A4_UNORM_PACK16, TEXL, 0), F(R5G6B5_UNORM_PACK16, TEXL | RTB, 0), F(A1R5G5B5_UNORM_PACK16, TEXL | RTB, 0),
   F(R8_UNORM, TEXL | RTB, V | UT), F(R8_SNORM, TEXL, V | UT), F(R8_UINT, TEX | RT, V | UT), F(R8_SINT, TEX | RT, V | UT),
   F(R8G8_UNORM, TEXL | RTB, V | UT), F(R8G8_SNORM, TEXL, V | UT), F(R8G8_UINT, TEX | RT, V | UT), F(R8G8_SINT, TEX | RT, V | UT),
   F(R8G8B8A8_UNORM, TEXL | RTB | I, V | UT | ST), F(R8G8B8A8_SNORM, TEXL | I, V | UT | ST), F(R8G8B8A8_UINT, TEX | RT | I, V | UT | ST), F(R8G8B8A8_SINT, TEX | RT | I, V | UT | ST), F(R8G8B8A8_SRGB, TEXL | RTB, 0),
   F(B8G8R8A8_UNORM, TEXL | RTB, V | UT), F(B8G8R8A8_SRGB, TEXL | RTB, 0),
   F(A8B8G8R8_UNORM_PACK32, TEXL | RTB, V | UT | ST), F(A8B8G8R8_SNORM_PACK32, TEXL, V | UT | ST), F(A8B8G8R8_UINT_PACK32, TEX | RT, V | UT | ST), F(A8B8G8R8_SINT_PACK32, TEX | RT, V | UT | ST), F(A8B8G8R8_SRGB_PACK32, TEXL | RTB, 0),
   F(A2B10G10R10_UNORM_PACK32, TEXL | RTB, V | UT), F(A2B10G10R10_UINT_PACK32, TEX | RT, UT),
   F(R16_UNORM, 0, V), F(R16_SNORM, 0, V), F(R16_UINT, TEX | RT, V | UT), F(R16_SINT, TEX | RT, V | UT), F(R16_SFLOAT, TEXL | RTB, V | UT),
   F(R16G16_UNORM, 0, V), F(R16G16_SNORM, 0, V), F(R16G16_UINT, TEX | RT, V | UT), F(R16G16_SINT, TEX | RT, V | UT), F(R16G16_SFLOAT, TEXL | RTB, V | UT),
   F(R16G16B16A16_UNORM, 0, V), F(R16G16B16A16_SNORM, 0, V), F(R16G16B16A16_UINT, TEX | RT | I, V | UT | ST), F(R16G16B16A16_SINT, TEX | RT | I, V | UT | ST), F(R16G16B16A16_SFLOAT, TEXL | RTB | I, V | UT | ST),
   F(R32_UINT, TEX | RT | I | IA, V | UT | ST | STA), F(R32_SINT, TEX | RT | I | IA, V | UT | ST | STA), F(R32_SFLOAT, TEX | RT | I, V | UT | ST),
   F(R32G32_UINT, TEX | RT | I, V | UT | ST), F(R32G32_SINT, TEX | RT | I, V | UT | ST), F(R32G32_SFLOAT, TEX | RT | I, V | UT | ST),
   F(R32G32B32_UINT, 0, V), F(R32G32B32_SINT, 0, V), F(R32G32B32_SFLOAT, 0, V),
   F(R32G32B32A32_UINT, TEX | RT | I, V | UT | ST), F(R32G32B32A32_SINT, TEX | RT | I, V | UT | ST), F(R32G32B32A32_SFLOAT, TEX | RT | I, V | UT | ST),
   F(B10G11R11_UFLOAT_PACK32, TEXL, UT), F(E5B9G9R9_UFLOAT_PACK32, TEXL, 0),
   F(D16_UNORM, TEX | D, 0), F(D32_SFLOAT, TEX, 0),
};
static int failed;
static void say(int ok, char const * what, double has, double wants) { if (!ok) { printf("FAIL  %s: %g, required %g\n", what, has, wants); ++failed; } }

int main(void)
{
   VkApplicationInfo const app = {.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_0};
   VkInstanceCreateInfo const ici = {.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &app};
   VkInstance instance;
   VkPhysicalDevice dev;
   uint32_t n = 1;
   if (vkCreateInstance(&ici, NULL, &instance) != VK_SUCCESS || vkEnumeratePhysicalDevices(instance, &n, &dev) < 0 || n == 0) { printf("FAIL  no device\n"); return 2; }
   VkPhysicalDeviceProperties p;
   VkPhysicalDeviceFeatures f;
   vkGetPhysicalDeviceProperties(dev, &p);
   vkGetPhysicalDeviceFeatures(dev, &f);
   printf("device: %s\n", p.deviceName);
   for (size_t i = 0; i < sizeof(formats) / sizeof(formats[0]); ++i) {
      VkFormatProperties fp;
      vkGetPhysicalDeviceFormatProperties(dev, formats[i].format, &fp);
      VkFormatFeatureFlags const image = formats[i].image & ~fp.optimalTilingFeatures, buffer = formats[i].buffer & ~fp.bufferFeatures;
      if (image || buffer) { printf("FAIL  %s lacks image features 0x%x, buffer features 0x%x\n", formats[i].name, image, buffer); ++failed; }
   }
   static VkFormat const either[3][2] = {{VK_FORMAT_X8_D24_UNORM_PACK32, VK_FORMAT_D32_SFLOAT}, {VK_FORMAT_D24_UNORM_S8_UINT, VK_FORMAT_D32_SFLOAT_S8_UINT}};
   for (int i = 0; i < 2; ++i) {
      VkFormatProperties a, b;
      vkGetPhysicalDeviceFormatProperties(dev, either[i][0], &a);
      vkGetPhysicalDeviceFormatProperties(dev, either[i][1], &b);
      say(((a.optimalTilingFeatures | b.optimalTilingFeatures) & D) != 0, i ? "a depth and stencil attachment format" : "a 24 or 32 bit depth attachment format", 0, 1);
   }
   /* One family of compressed formats has to be there in full. */
   int bc = 1;
   for (VkFormat x = VK_FORMAT_BC1_RGB_UNORM_BLOCK; x <= VK_FORMAT_BC7_SRGB_BLOCK; ++x) {
      VkFormatProperties fp;
      vkGetPhysicalDeviceFormatProperties(dev, x, &fp);
      if (TEXL & ~fp.optimalTilingFeatures) { bc = 0; if (f.textureCompressionBC) { printf("FAIL  BC format %d lacks 0x%x\n", x, TEXL & ~fp.optimalTilingFeatures); ++failed; } }
   }
   say((bc && f.textureCompressionBC) || f.textureCompressionETC2 || f.textureCompressionASTC_LDR, "a family of compressed formats", 0, 1);
   say(f.robustBufferAccess, "robustBufferAccess", f.robustBufferAccess, 1);

   VkPhysicalDeviceLimits const l = p.limits;
#define LEAST(field, least) say((double)l.field >= (double)(least), #field, (double)l.field, (double)(least))
#define MOST(field, most) say((double)l.field <= (double)(most), #field " (at most)", (double)l.field, (double)(most))
#define ALL(field, bits) say((l.field & (bits)) == (bits), #field, l.field, bits)
   LEAST(maxImageDimension1D, 4096); LEAST(maxImageDimension2D, 4096); LEAST(maxImageDimension3D, 256); LEAST(maxImageDimensionCube, 4096); LEAST(maxImageArrayLayers, 256);
   LEAST(maxTexelBufferElements, 65536); LEAST(maxUniformBufferRange, 16384); LEAST(maxStorageBufferRange, 1 << 27); LEAST(maxPushConstantsSize, 128);
   LEAST(maxMemoryAllocationCount, 4096); LEAST(maxSamplerAllocationCount, 4000); MOST(bufferImageGranularity, 131072); LEAST(maxBoundDescriptorSets, 4);
   LEAST(maxPerStageDescriptorSamplers, 16); LEAST(maxPerStageDescriptorUniformBuffers, 12); LEAST(maxPerStageDescriptorStorageBuffers, 4); LEAST(maxPerStageDescriptorSampledImages, 16); LEAST(maxPerStageDescriptorStorageImages, 4); LEAST(maxPerStageDescriptorInputAttachments, 4); LEAST(maxPerStageResources, 128 < 16 + 12 + 4 + 16 + 4 + 4 + l.maxColorAttachments ? 128 : l.maxPerStageDescriptorUniformBuffers + l.maxPerStageDescriptorStorageBuffers + l.maxPerStageDescriptorSampledImages + l.maxPerStageDescriptorStorageImages + l.maxPerStageDescriptorInputAttachments + l.maxColorAttachments < 128 ? l.maxPerStageDescriptorUniformBuffers + l.maxPerStageDescriptorStorageBuffers + l.maxPerStageDescriptorSampledImages + l.maxPerStageDescriptorStorageImages + l.maxPerStageDescriptorInputAttachments + l.maxColorAttachments : 128);
   int const stages = 3 + f.geometryShader + 2 * f.tessellationShader;   /* vertex, fragment, compute, and what else is offered */
   LEAST(maxDescriptorSetSamplers, 16 * stages); LEAST(maxDescriptorSetUniformBuffers, 12 * stages); LEAST(maxDescriptorSetUniformBuffersDynamic, 8); LEAST(maxDescriptorSetStorageBuffers, 4 * stages); LEAST(maxDescriptorSetStorageBuffersDynamic, 4); LEAST(maxDescriptorSetSampledImages, 16 * stages); LEAST(maxDescriptorSetStorageImages, 4 * stages); LEAST(maxDescriptorSetInputAttachments, 4);
   LEAST(maxVertexInputAttributes, 16); LEAST(maxVertexInputBindings, 16); LEAST(maxVertexInputAttributeOffset, 2047); LEAST(maxVertexInputBindingStride, 2048); LEAST(maxVertexOutputComponents, 64);
   if (f.tessellationShader) { LEAST(maxTessellationGenerationLevel, 64); LEAST(maxTessellationPatchSize, 32); LEAST(maxTessellationControlPerVertexInputComponents, 64); LEAST(maxTessellationControlPerVertexOutputComponents, 64); LEAST(maxTessellationControlPerPatchOutputComponents, 120); LEAST(maxTessellationControlTotalOutputComponents, 2048); LEAST(maxTessellationEvaluationInputComponents, 64); LEAST(maxTessellationEvaluationOutputComponents, 64); }
   if (f.geometryShader) { LEAST(maxGeometryShaderInvocations, 32); LEAST(maxGeometryInputComponents, 64); LEAST(maxGeometryOutputComponents, 64); LEAST(maxGeometryOutputVertices, 256); LEAST(maxGeometryTotalOutputComponents, 1024); }
   LEAST(maxFragmentInputComponents, 64); LEAST(maxFragmentOutputAttachments, 4); if (f.dualSrcBlend) LEAST(maxFragmentDualSrcAttachments, 1); LEAST(maxFragmentCombinedOutputResources, 4);
   LEAST(maxComputeSharedMemorySize, 16384); for (int i = 0; i < 3; ++i) { LEAST(maxComputeWorkGroupCount[i], 65535); LEAST(maxComputeWorkGroupSize[i], i == 2 ? 64 : 128); } LEAST(maxComputeWorkGroupInvocations, 128);
   LEAST(subPixelPrecisionBits, 4); LEAST(subTexelPrecisionBits, 4); LEAST(mipmapPrecisionBits, 4); LEAST(maxDrawIndexedIndexValue, f.fullDrawIndexUint32 ? 4294967295.0 : (1 << 24) - 1); LEAST(maxDrawIndirectCount, f.multiDrawIndirect ? 65535 : 1); LEAST(maxSamplerLodBias, 2); LEAST(maxSamplerAnisotropy, f.samplerAnisotropy ? 16 : 1);
   LEAST(maxViewports, f.multiViewport ? 16 : 1); LEAST(maxViewportDimensions[0], 4096); LEAST(maxViewportDimensions[1], 4096); MOST(viewportBoundsRange[0], -2.0 * l.maxViewportDimensions[0]); LEAST(viewportBoundsRange[1], 2.0 * l.maxViewportDimensions[0] - 1);
   MOST(minMemoryMapAlignment, 1 << 30); LEAST(minMemoryMapAlignment, 64); MOST(minTexelBufferOffsetAlignment, 256); MOST(minUniformBufferOffsetAlignment, 256); MOST(minStorageBufferOffsetAlignment, 256);
   MOST(minTexelOffset, -8); LEAST(maxTexelOffset, 7); if (f.shaderImageGatherExtended) { MOST(minTexelGatherOffset, -8); LEAST(maxTexelGatherOffset, 7); } if (f.sampleRateShading) { MOST(minInterpolationOffset, -0.5); LEAST(maxInterpolationOffset, 0.4375); LEAST(subPixelInterpolationOffsetBits, 4); }
   LEAST(maxFramebufferWidth, 4096); LEAST(maxFramebufferHeight, 4096); LEAST(maxFramebufferLayers, 256);
   int const counts = VK_SAMPLE_COUNT_1_BIT | VK_SAMPLE_COUNT_4_BIT;
   ALL(framebufferColorSampleCounts, counts); ALL(framebufferDepthSampleCounts, counts); ALL(framebufferStencilSampleCounts, counts); ALL(framebufferNoAttachmentsSampleCounts, counts); ALL(sampledImageColorSampleCounts, counts); ALL(sampledImageIntegerSampleCounts, 1); ALL(sampledImageDepthSampleCounts, counts); ALL(sampledImageStencilSampleCounts, counts); ALL(storageImageSampleCounts, f.shaderStorageImageMultisample ? counts : 1);
   LEAST(maxColorAttachments, 4); LEAST(maxSampleMaskWords, 1); if (f.shaderClipDistance) LEAST(maxClipDistances, 8); if (f.shaderCullDistance) LEAST(maxCullDistances, 8); if (f.shaderCullDistance) LEAST(maxCombinedClipAndCullDistances, 8); LEAST(discreteQueuePriorities, 2);
   MOST(pointSizeRange[0], 1); LEAST(pointSizeRange[1], f.largePoints ? 64 - l.pointSizeGranularity : 1); MOST(lineWidthRange[0], 1); LEAST(lineWidthRange[1], f.wideLines ? 8 - l.lineWidthGranularity : 1); MOST(nonCoherentAtomSize, 256);
   /* The image format limits of the formats that have to be attachments. */
   VkImageFormatProperties ip;
   if (vkGetPhysicalDeviceImageFormatProperties(dev, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, 0, &ip) != VK_SUCCESS) { printf("FAIL  R8G8B8A8_UNORM can't be drawn to and sampled\n"); ++failed; }
   else { say(ip.maxResourceSize >= 1u << 31, "maxResourceSize", (double)ip.maxResourceSize, 2147483648.0); say((ip.sampleCounts & 5) == 5, "samples of R8G8B8A8_UNORM", ip.sampleCounts, 5); }
   VkPhysicalDeviceMemoryProperties m;
   vkGetPhysicalDeviceMemoryProperties(dev, &m);
   int coherent = 0, local = 0;
   for (uint32_t i = 0; i < m.memoryTypeCount; ++i) { coherent |= (m.memoryTypes[i].propertyFlags & 6) == 6; local |= m.memoryTypes[i].propertyFlags & 1; }
   say(coherent, "a host visible and coherent memory type", 0, 1); say(local, "a device local memory type", 0, 1);
   printf("optional features:");
   VkBool32 const * const has = (VkBool32 const *)&f;
   int count = 0;
   for (size_t i = 0; i < sizeof(f) / 4; ++i) count += has[i] != 0;
   printf(" %d of %zu\n", count, sizeof(f) / 4);
   printf(failed ? "%d FAILED\n" : "PASSED\n", failed);
   return failed != 0;
}
