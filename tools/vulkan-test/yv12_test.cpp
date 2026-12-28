// A video frame in the format YV12 as a texture, the way an app uses it: Android's allocator makes the buffer, the program fills it, and a
// shader reads its colours through Vulkan. A wrong row length of the two colour planes gives wrong colours or ends the program.
//   yv12_test SHADER.spv
// Runs in the whole system (tools/qemu_selinux_test.py), with the allocator and the driver that are in use there.
#define VK_USE_PLATFORM_ANDROID_KHR
#include <android/hardware_buffer.h>
#include <vulkan/vulkan.h>

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {

[[noreturn]] void fail(const char* format, ...) {
    va_list args;
    va_start(args, format);
    printf("FAILED: ");
    vprintf(format, args);
    printf("\n");
    exit(1);
}

void ok(VkResult result, const char* what) {
    if (result != VK_SUCCESS) fail("%s: VkResult %d", what, result);
}

constexpr uint32_t kYv12 = 0x32315659;  // HAL_PIXEL_FORMAT_YV12
constexpr uint32_t kSide = 8;           // the shader reads 8 x 8 points

struct Colour { uint8_t y, u, v; };
// the frame is 8 x 8 fields; neighbours differ in all three values, so a shifted row or swapped planes show
Colour field(uint32_t x, uint32_t y) {
    return {uint8_t(60 + 20 * ((x + 3 * y) % 8)), uint8_t(98 + 12 * ((3 * x + y) % 6)), uint8_t(98 + 12 * ((x + 2 * y) % 5))};
}

struct Gpu {
    VkInstance instance;
    VkPhysicalDevice chip;
    VkDevice device;
    VkQueue queue;
    std::vector<uint32_t> shader;
};

uint32_t memory_kind(const Gpu& gpu, uint32_t allowed, VkMemoryPropertyFlags wanted) {
    VkPhysicalDeviceMemoryProperties kinds;
    vkGetPhysicalDeviceMemoryProperties(gpu.chip, &kinds);
    for (uint32_t i = 0; i < kinds.memoryTypeCount; i++) {
        if (allowed >> i & 1 && (kinds.memoryTypes[i].propertyFlags & wanted) == wanted) return i;
    }
    fail("no fitting memory in %#x", allowed);
}

void frame(const Gpu& gpu, uint32_t width, uint32_t height) {
    AHardwareBuffer_Desc want{.width = width, .height = height, .layers = 1, .format = kYv12,
                              .usage = AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN | AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE};
    AHardwareBuffer* buffer;
    if (int e = AHardwareBuffer_allocate(&want, &buffer)) fail("%ux%u: AHardwareBuffer_allocate %d", width, height, e);
    AHardwareBuffer_Planes planes{};
    if (int e = AHardwareBuffer_lockPlanes(buffer, AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN, -1, nullptr, &planes)) fail("lockPlanes %d", e);
    if (planes.planeCount != 3) fail("%u planes", planes.planeCount);
    uint32_t luma = planes.planes[0].rowStride, chroma = planes.planes[1].rowStride;
    printf("%ux%u: rows of %u, %u and %u bytes\n", width, height, luma, chroma, planes.planes[2].rowStride);
    // graphics.h, HAL_PIXEL_FORMAT_YV12: c_stride = ALIGN(stride / 2, 16)
    if (luma % 16 || luma < width || chroma != (luma / 2 + 15) / 16 * 16 || planes.planes[2].rowStride != chroma) fail("not Android's layout");
    for (uint32_t y = 0; y < height; y++) {
        for (uint32_t x = 0; x < width; x++) {
            Colour c = field(x * kSide / width, y * kSide / height);
            auto at = [&](int plane, uint32_t px, uint32_t py) -> uint8_t& {
                auto& p = planes.planes[plane];
                return static_cast<uint8_t*>(p.data)[py * p.rowStride + px * p.pixelStride];
            };
            at(0, x, y) = c.y;
            if (x % 2 == 0 && y % 2 == 0) at(1, x / 2, y / 2) = c.u, at(2, x / 2, y / 2) = c.v;
        }
    }
    if (AHardwareBuffer_unlock(buffer, nullptr)) fail("unlock");

#define DEVICE(name) auto name = reinterpret_cast<PFN_##name>(vkGetDeviceProcAddr(gpu.device, #name)); if (!name) fail("no " #name)
    DEVICE(vkGetAndroidHardwareBufferPropertiesANDROID);
    DEVICE(vkCreateSamplerYcbcrConversion);
    VkAndroidHardwareBufferFormatPropertiesANDROID format{.sType = VK_STRUCTURE_TYPE_ANDROID_HARDWARE_BUFFER_FORMAT_PROPERTIES_ANDROID};
    VkAndroidHardwareBufferPropertiesANDROID about{.sType = VK_STRUCTURE_TYPE_ANDROID_HARDWARE_BUFFER_PROPERTIES_ANDROID, .pNext = &format};
    ok(vkGetAndroidHardwareBufferPropertiesANDROID(gpu.device, buffer, &about), "vkGetAndroidHardwareBufferPropertiesANDROID");
    printf("  format %d, external %#llx, %llu bytes\n", format.format, (unsigned long long)format.externalFormat, (unsigned long long)about.allocationSize);
    if (!format.externalFormat) fail("the driver does not know the format");

    VkExternalFormatANDROID external{.sType = VK_STRUCTURE_TYPE_EXTERNAL_FORMAT_ANDROID, .externalFormat = format.externalFormat};
    VkSamplerYcbcrConversionCreateInfo conversion_info{
        .sType = VK_STRUCTURE_TYPE_SAMPLER_YCBCR_CONVERSION_CREATE_INFO, .pNext = &external,
        .ycbcrModel = VK_SAMPLER_YCBCR_MODEL_CONVERSION_YCBCR_601, .ycbcrRange = VK_SAMPLER_YCBCR_RANGE_ITU_FULL,
        .components = format.samplerYcbcrConversionComponents,
        .xChromaOffset = format.suggestedXChromaOffset, .yChromaOffset = format.suggestedYChromaOffset, .chromaFilter = VK_FILTER_NEAREST};
    VkSamplerYcbcrConversion conversion;
    ok(vkCreateSamplerYcbcrConversion(gpu.device, &conversion_info, nullptr, &conversion), "vkCreateSamplerYcbcrConversion");
    VkSamplerYcbcrConversionInfo use{.sType = VK_STRUCTURE_TYPE_SAMPLER_YCBCR_CONVERSION_INFO, .conversion = conversion};
    VkSamplerCreateInfo sampler_info{.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, .pNext = &use,
                                     .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                                     .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE};
    VkSampler sampler;
    ok(vkCreateSampler(gpu.device, &sampler_info, nullptr, &sampler), "vkCreateSampler");

    VkExternalMemoryImageCreateInfo from{.sType = VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO, .pNext = &external,
                                         .handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_ANDROID_HARDWARE_BUFFER_BIT_ANDROID};
    VkImageCreateInfo image_info{.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .pNext = &from, .imageType = VK_IMAGE_TYPE_2D,
                                 .extent = {width, height, 1}, .mipLevels = 1, .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT,
                                 .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = VK_IMAGE_USAGE_SAMPLED_BIT};
    VkImage image;
    ok(vkCreateImage(gpu.device, &image_info, nullptr, &image), "vkCreateImage");
    VkMemoryDedicatedAllocateInfo only{.sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO, .image = image};
    VkImportAndroidHardwareBufferInfoANDROID import{.sType = VK_STRUCTURE_TYPE_IMPORT_ANDROID_HARDWARE_BUFFER_INFO_ANDROID, .pNext = &only, .buffer = buffer};
    VkMemoryAllocateInfo image_memory_info{.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .pNext = &import, .allocationSize = about.allocationSize,
                                           .memoryTypeIndex = memory_kind(gpu, about.memoryTypeBits, 0)};
    VkDeviceMemory image_memory;
    ok(vkAllocateMemory(gpu.device, &image_memory_info, nullptr, &image_memory), "taking the frame into the driver");
    ok(vkBindImageMemory(gpu.device, image, image_memory, 0), "vkBindImageMemory");
    VkImageSubresourceRange whole{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VkImageViewCreateInfo view_info{.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .pNext = &use, .image = image,
                                    .viewType = VK_IMAGE_VIEW_TYPE_2D, .subresourceRange = whole};
    VkImageView view;
    ok(vkCreateImageView(gpu.device, &view_info, nullptr, &view), "vkCreateImageView");

    VkBufferCreateInfo result_info{.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = kSide * kSide * 16, .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT};
    VkBuffer result;
    ok(vkCreateBuffer(gpu.device, &result_info, nullptr, &result), "vkCreateBuffer");
    VkMemoryRequirements needs;
    vkGetBufferMemoryRequirements(gpu.device, result, &needs);
    VkMemoryAllocateInfo result_memory_info{.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = needs.size,
        .memoryTypeIndex = memory_kind(gpu, needs.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT)};
    VkDeviceMemory result_memory;
    ok(vkAllocateMemory(gpu.device, &result_memory_info, nullptr, &result_memory), "vkAllocateMemory");
    ok(vkBindBufferMemory(gpu.device, result, result_memory, 0), "vkBindBufferMemory");
    void* mapped;
    ok(vkMapMemory(gpu.device, result_memory, 0, VK_WHOLE_SIZE, 0, &mapped), "vkMapMemory");

    VkDescriptorSetLayoutBinding bindings[] = {
        {.binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT, .pImmutableSamplers = &sampler},
        {.binding = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT}};
    VkDescriptorSetLayoutCreateInfo set_layout_info{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 2, .pBindings = bindings};
    VkDescriptorSetLayout set_layout;
    ok(vkCreateDescriptorSetLayout(gpu.device, &set_layout_info, nullptr, &set_layout), "vkCreateDescriptorSetLayout");
    VkPipelineLayoutCreateInfo layout_info{.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &set_layout};
    VkPipelineLayout layout;
    ok(vkCreatePipelineLayout(gpu.device, &layout_info, nullptr, &layout), "vkCreatePipelineLayout");
    VkShaderModuleCreateInfo shader_info{.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = gpu.shader.size() * 4, .pCode = gpu.shader.data()};
    VkShaderModule shader;
    ok(vkCreateShaderModule(gpu.device, &shader_info, nullptr, &shader), "vkCreateShaderModule");
    VkComputePipelineCreateInfo pipeline_info{.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
        .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = shader, .pName = "main"},
        .layout = layout};
    VkPipeline pipeline;
    ok(vkCreateComputePipelines(gpu.device, VK_NULL_HANDLE, 1, &pipeline_info, nullptr, &pipeline), "vkCreateComputePipelines");
    VkDescriptorPoolSize sizes[] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 4}, {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1}};
    VkDescriptorPoolCreateInfo sets_info{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 1, .poolSizeCount = 2, .pPoolSizes = sizes};
    VkDescriptorPool sets;
    ok(vkCreateDescriptorPool(gpu.device, &sets_info, nullptr, &sets), "vkCreateDescriptorPool");
    VkDescriptorSetAllocateInfo set_info{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = sets, .descriptorSetCount = 1, .pSetLayouts = &set_layout};
    VkDescriptorSet set;
    ok(vkAllocateDescriptorSets(gpu.device, &set_info, &set), "vkAllocateDescriptorSets");
    VkDescriptorImageInfo texture{sampler, view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorBufferInfo words{result, 0, VK_WHOLE_SIZE};
    VkWriteDescriptorSet writes[] = {
        {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = 0, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &texture},
        {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = 1, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &words}};
    vkUpdateDescriptorSets(gpu.device, 2, writes, 0, nullptr);

    VkCommandPoolCreateInfo pool_info{.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    VkCommandPool pool;
    ok(vkCreateCommandPool(gpu.device, &pool_info, nullptr, &pool), "vkCreateCommandPool");
    VkCommandBufferAllocateInfo commands_info{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = pool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1};
    VkCommandBuffer commands;
    ok(vkAllocateCommandBuffers(gpu.device, &commands_info, &commands), "vkAllocateCommandBuffers");
    VkCommandBufferBeginInfo begin{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    ok(vkBeginCommandBuffer(commands, &begin), "vkBeginCommandBuffer");
    VkImageMemoryBarrier take{.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .dstAccessMask = VK_ACCESS_SHADER_READ_BIT,
                              .oldLayout = VK_IMAGE_LAYOUT_GENERAL, .newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                              .srcQueueFamilyIndex = VK_QUEUE_FAMILY_EXTERNAL, .dstQueueFamilyIndex = 0, .image = image, .subresourceRange = whole};
    vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &take);
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_COMPUTE, layout, 0, 1, &set, 0, nullptr);
    vkCmdDispatch(commands, 1, 1, 1);
    ok(vkEndCommandBuffer(commands), "vkEndCommandBuffer");
    VkSubmitInfo submit{.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &commands};
    ok(vkQueueSubmit(gpu.queue, 1, &submit, VK_NULL_HANDLE), "vkQueueSubmit");
    ok(vkQueueWaitIdle(gpu.queue), "vkQueueWaitIdle");

    auto* seen = static_cast<const float*>(mapped);
    int wrong = 0;
    for (uint32_t i = 0; i < kSide * kSide; i++) {
        Colour c = field(i % kSide, i / kSide);
        float y = c.y / 255.f, u = (c.u - 128) / 255.f, v = (c.v - 128) / 255.f;
        float rgb[] = {y + 1.402f * v, y - 0.344136f * u - 0.714136f * v, y + 1.772f * u};
        for (int k = 0; k < 3; k++) {
            if (std::fabs(seen[4 * i + k] - rgb[k]) < 0.02f) continue;
            if (!wrong++) printf("  field %u,%u colour %d: %.3f instead of %.3f\n", i % kSide, i / kSide, k, seen[4 * i + k], rgb[k]);
        }
    }
    if (wrong) fail("%d of %u colours are wrong", wrong, 3 * kSide * kSide);
    printf("  all colours right\n");
    AHardwareBuffer_release(buffer);
}

}  // namespace

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IOLBF, 0);
    if (argc != 2) fail("usage: yv12_test SHADER.spv");
    Gpu gpu{};
    FILE* file = fopen(argv[1], "rb");
    gpu.shader.resize(16384);
    gpu.shader.resize(file ? fread(gpu.shader.data(), 4, gpu.shader.size(), file) : 0);
    if (gpu.shader.empty()) fail("no shader");
    VkApplicationInfo application{.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_1};
    VkInstanceCreateInfo instance_info{.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &application};
    ok(vkCreateInstance(&instance_info, nullptr, &gpu.instance), "vkCreateInstance");
    uint32_t one = 1;
    VkResult r = vkEnumeratePhysicalDevices(gpu.instance, &one, &gpu.chip);
    if ((r != VK_SUCCESS && r != VK_INCOMPLETE) || !one) fail("no Vulkan device");
    VkPhysicalDeviceProperties about;
    vkGetPhysicalDeviceProperties(gpu.chip, &about);
    printf("device: %s\n", about.deviceName);
    const char* extensions[] = {"VK_ANDROID_external_memory_android_hardware_buffer", "VK_EXT_queue_family_foreign"};
    VkPhysicalDeviceSamplerYcbcrConversionFeatures ycbcr{.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SAMPLER_YCBCR_CONVERSION_FEATURES, .samplerYcbcrConversion = VK_TRUE};
    float priority = 1;
    VkDeviceQueueCreateInfo queue_info{.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueCount = 1, .pQueuePriorities = &priority};
    VkDeviceCreateInfo device_info{.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .pNext = &ycbcr, .queueCreateInfoCount = 1, .pQueueCreateInfos = &queue_info,
                                   .enabledExtensionCount = 2, .ppEnabledExtensionNames = extensions};
    ok(vkCreateDevice(gpu.chip, &device_info, nullptr, &gpu.device), "vkCreateDevice");
    vkGetDeviceQueue(gpu.device, 0, 0, &gpu.queue);
    // widths of real videos; 854 and 426 do not end on a round number
    for (auto [w, h] : {std::pair{640u, 480u}, {854u, 480u}, {426u, 240u}, {1280u, 720u}, {1920u, 1080u}}) frame(gpu, w, h);
    printf("YV12 WORKS\n");
}
