// The GPU: Vulkan 1.3 with dynamic rendering. Everything is drawn into one image of our own, which
// is then blitted to the window, or read back, so headless and windowed frames are the same pixels.
#define VK_USE_PLATFORM_WAYLAND_KHR
#include "bee_gpu.h"
#include "bee.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FRAMES BEE_FRAMES
#define UI_STRIDE 80 // 20 floats: rect, uv, colour, clip, shape
#define FORMAT BEE_FORMAT

static VkInstance inst; static VkPhysicalDevice phys; static VkDevice dev; static VkQueue queue; static uint32_t family;
static VkSurfaceKHR surface; static VkSwapchainKHR chain; static VkImage chain_img[8]; static uint32_t chain_n; static VkExtent2D chain_size;
static VkSemaphore done_sem[8];
static VkCommandPool pool; static VkCommandBuffer cmd[FRAMES]; static VkFence fence[FRAMES]; static VkSemaphore got_sem[FRAMES];
static unsigned turn; static VkPhysicalDeviceMemoryProperties mem;
static VkQueryPool queries; static float ns_per_tick; static uint64_t tick_mask; static bool timed[FRAMES]; static float gpu_ms;
static char device_name[VK_MAX_PHYSICAL_DEVICE_NAME_SIZE];
typedef BeeBuf Buf; typedef BeeImg Img;
static const BeeContent *content;
static Buf ui_buf[FRAMES], shot; static Img target, atlas, images[2]; static uint32_t image_w[2], image_h[2]; static VkSampler smooth; static int tw, th;
static unsigned frame_no; // frames submitted
static VkDescriptorSetLayout dsl; static VkDescriptorPool dpool; static VkDescriptorSet dset; static VkSampler sampler;
static VkPipelineLayout layout; static VkPipeline ui_pipe;
static bool lost;
static BeeGpu gpu;
const BeeGpu *bee_gpu(void) { gpu.dev = dev; gpu.phys = phys; return dev && !lost ? &gpu : 0; }
void bee_set_content(const BeeContent *c) { content = c; }
uint32_t bee_frames(void) { return frame_no; }

bool bee_ok(VkResult r, const char *what) {
    if (r >= 0) return true;
    fprintf(stderr, "beeui: %s failed (%d)\n", what, r);
    if (r == VK_ERROR_DEVICE_LOST) lost = true;
    return false;
}
#define OK(x) bee_ok((x), #x)
#define TRY(x) do { if (!OK(x)) return false; } while (0)

static int mem_type(uint32_t bits, VkMemoryPropertyFlags want) {
    for (uint32_t i = 0; i < mem.memoryTypeCount; i++) if ((bits >> i & 1) && (mem.memoryTypes[i].propertyFlags & want) == want) return (int)i;
    return -1;
}
void bee_buf_free(Buf *b) { vkDestroyBuffer(dev, b->b, 0); vkFreeMemory(dev, b->m, 0); *b = (Buf){}; }
bool bee_buf_new(Buf *b, VkDeviceSize size, VkBufferUsageFlags use, bool read) {
    *b = (Buf){.size = size};
    if (!OK(vkCreateBuffer(dev, &(VkBufferCreateInfo){.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = size, .usage = use}, 0, &b->b))) { *b = (Buf){}; return false; }
    VkMemoryRequirements q; vkGetBufferMemoryRequirements(dev, b->b, &q);
    VkMemoryPropertyFlags host = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    int first = mem_type(q.memoryTypeBits, host | (read ? VK_MEMORY_PROPERTY_HOST_CACHED_BIT : VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)), then = mem_type(q.memoryTypeBits, host);
    int types[2] = {first, then};
    for (int k = 0; k < 2 && !b->m; k++)
        if (types[k] >= 0) vkAllocateMemory(dev, &(VkMemoryAllocateInfo){.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .pNext = use & VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT ? &(VkMemoryAllocateFlagsInfo){.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO, .flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT} : 0, .allocationSize = q.size, .memoryTypeIndex = (uint32_t)types[k]}, 0, &b->m);
    if (!b->m || !OK(vkBindBufferMemory(dev, b->b, b->m, 0)) || !OK(vkMapMemory(dev, b->m, 0, size, 0, &b->p))) { bee_buf_free(b); return false; }
    return true;
}
void bee_img_free(Img *i) { vkDestroyImageView(dev, i->v, 0); vkDestroyImage(dev, i->i, 0); vkFreeMemory(dev, i->m, 0); *i = (Img){}; }
bool bee_img_new(Img *i, int w, int h, VkFormat f, VkImageUsageFlags use, VkSampleCountFlagBits s) {
    *i = (Img){};
    TRY(vkCreateImage(dev, &(VkImageCreateInfo){.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = f, .extent = {(uint32_t)w, (uint32_t)h, 1}, .mipLevels = 1, .arrayLayers = 1, .samples = s, .usage = use}, 0, &i->i));
    VkMemoryRequirements q; vkGetImageMemoryRequirements(dev, i->i, &q);
    int t = mem_type(q.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT); if (t < 0) return false;
    TRY(vkAllocateMemory(dev, &(VkMemoryAllocateInfo){.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = q.size, .memoryTypeIndex = (uint32_t)t}, 0, &i->m));
    TRY(vkBindImageMemory(dev, i->i, i->m, 0));
    TRY(vkCreateImageView(dev, &(VkImageViewCreateInfo){.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = i->i, .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = f, .subresourceRange = {f == VK_FORMAT_D32_SFLOAT ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}}, 0, &i->v));
    return true;
}
void bee_barrier(VkCommandBuffer c, VkImage i, VkImageAspectFlags a, VkImageLayout from, VkImageLayout to, VkPipelineStageFlags2 s0, VkAccessFlags2 a0, VkPipelineStageFlags2 s1, VkAccessFlags2 a1) {
    VkImageMemoryBarrier2 b = {.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2, .srcStageMask = s0, .srcAccessMask = a0, .dstStageMask = s1, .dstAccessMask = a1, .oldLayout = from, .newLayout = to, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = i, .subresourceRange = {a, 0, 1, 0, 1}};
    vkCmdPipelineBarrier2(c, &(VkDependencyInfo){.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .imageMemoryBarrierCount = 1, .pImageMemoryBarriers = &b});
}

static const uint32_t ui_vs[] = {
#include "window/ui.vert.inc"
};
static const uint32_t ui_fs[] = {
#include "window/ui.frag.inc"
};
VkShaderModule bee_shader(const uint32_t *code, size_t n) {
    VkShaderModule m = 0;
    OK(vkCreateShaderModule(dev, &(VkShaderModuleCreateInfo){.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = n, .pCode = code}, 0, &m));
    return m;
}
static bool pipeline(VkPipeline *out, const uint32_t *vs, size_t vn, const uint32_t *fs, size_t fn, const VkPipelineVertexInputStateCreateInfo *in, VkPrimitiveTopology topo) {
    VkShaderModule v = bee_shader(vs, vn), f = bee_shader(fs, fn);
    VkPipelineShaderStageCreateInfo st[2] = {
        {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = v, .pName = "main"},
        {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = f, .pName = "main"}};
    VkFormat fmt = FORMAT;
    VkDynamicState dyn[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineColorBlendAttachmentState at = {.blendEnable = VK_TRUE, .srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA, .dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, .srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE, .dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA, .colorWriteMask = 15};
    VkPipelineRenderingCreateInfo ri = {.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO, .colorAttachmentCount = 1, .pColorAttachmentFormats = &fmt, .depthAttachmentFormat = VK_FORMAT_UNDEFINED};
    VkResult r = vkCreateGraphicsPipelines(dev, 0, 1, &(VkGraphicsPipelineCreateInfo){
        .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .pNext = &ri, .stageCount = 2, .pStages = st, .pVertexInputState = in,
        .pInputAssemblyState = &(VkPipelineInputAssemblyStateCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, .topology = topo},
        .pViewportState = &(VkPipelineViewportStateCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, .viewportCount = 1, .scissorCount = 1},
        .pRasterizationState = &(VkPipelineRasterizationStateCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, .cullMode = 0, .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE, .lineWidth = 1},
        .pMultisampleState = &(VkPipelineMultisampleStateCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT},
        .pDepthStencilState = &(VkPipelineDepthStencilStateCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO},
        .pColorBlendState = &(VkPipelineColorBlendStateCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, .attachmentCount = 1, .pAttachments = &at},
        .pDynamicState = &(VkPipelineDynamicStateCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, .dynamicStateCount = 2, .pDynamicStates = dyn},
        .layout = layout}, 0, out);
    vkDestroyShaderModule(dev, v, 0); vkDestroyShaderModule(dev, f, 0);
    return bee_ok(r, "a pipeline");
}

static bool chain_new(void) {
    if (bee_headless) return true;
    VkSurfaceCapabilitiesKHR c; TRY(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(phys, surface, &c));
    uint32_t n = 64; VkSurfaceFormatKHR f[64]; TRY(vkGetPhysicalDeviceSurfaceFormatsKHR(phys, surface, &n, f));
    if (!n) return false;
    VkSurfaceFormatKHR pick = f[0];
    for (uint32_t i = 0; i < n; i++) if ((f[i].format == VK_FORMAT_B8G8R8A8_UNORM || f[i].format == VK_FORMAT_R8G8B8A8_UNORM) && f[i].colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) { pick = f[i]; break; }
    n = 16; VkPresentModeKHR m[16]; vkGetPhysicalDeviceSurfacePresentModesKHR(phys, surface, &n, m);
    VkPresentModeKHR mode = VK_PRESENT_MODE_FIFO_KHR; // frame callbacks pace us, so mailbox never tears nor spins
    for (uint32_t i = 0; i < n; i++) if (m[i] == VK_PRESENT_MODE_MAILBOX_KHR) mode = m[i];
    chain_size = (VkExtent2D){(uint32_t)bee_pw, (uint32_t)bee_ph};
    uint32_t want = c.minImageCount < 3 ? 3 : c.minImageCount;
    if (c.maxImageCount && want > c.maxImageCount) want = c.maxImageCount;
    VkSwapchainKHR old = chain;
    VkCompositeAlphaFlagBitsKHR alpha = c.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR ? VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR : VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR;
    VkResult r = vkCreateSwapchainKHR(dev, &(VkSwapchainCreateInfoKHR){.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR, .surface = surface, .minImageCount = want, .imageFormat = pick.format, .imageColorSpace = pick.colorSpace, .imageExtent = chain_size, .imageArrayLayers = 1, .imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT, .preTransform = c.currentTransform, .compositeAlpha = alpha, .presentMode = mode, .clipped = VK_TRUE, .oldSwapchain = old}, 0, &chain);
    if (old) vkDestroySwapchainKHR(dev, old, 0);
    if (!bee_ok(r, "the swapchain")) { chain = 0; return false; }
    chain_n = 8;
    return vkGetSwapchainImagesKHR(dev, chain, &chain_n, chain_img) == VK_SUCCESS; // more than 8 is refused
}
static bool resize(void) {
    if (tw == bee_pw && th == bee_ph && (bee_headless || (chain && chain_size.width == (uint32_t)bee_pw && chain_size.height == (uint32_t)bee_ph))) return true;
    vkDeviceWaitIdle(dev);
    bee_img_free(&target); tw = th = 0;
    if (!bee_img_new(&target, bee_pw, bee_ph, FORMAT, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_SAMPLE_COUNT_1_BIT)) return false;
    if (!chain_new()) return false;
    tw = bee_pw; th = bee_ph;
    return true;
}

int32_t bee_image(uint32_t which, const uint8_t *rgb, size_t n, uint32_t w, uint32_t h);
bool gpu_open(void) {
    const char *ie[] = {VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_WAYLAND_SURFACE_EXTENSION_NAME}, *de[8]; uint32_t den = 0;
    const char *layer = "VK_LAYER_KHRONOS_validation"; uint32_t layers = 0;
    if (getenv("BEE_VALIDATE")) { VkLayerProperties l[64]; uint32_t n = 64; vkEnumerateInstanceLayerProperties(&n, l); for (uint32_t i = 0; i < n; i++) if (!strcmp(l[i].layerName, layer)) layers = 1; if (!layers) fprintf(stderr, "beeui: BEE_VALIDATE is set, but the validation layer isn't installed\n"); }
    TRY(vkCreateInstance(&(VkInstanceCreateInfo){.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pApplicationInfo = &(VkApplicationInfo){.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .pApplicationName = "BeeUi", .apiVersion = VK_API_VERSION_1_3}, .enabledLayerCount = layers, .ppEnabledLayerNames = &layer, .enabledExtensionCount = bee_headless ? 0 : 2, .ppEnabledExtensionNames = ie}, 0, &inst));
    if (!bee_headless) TRY(vkCreateWaylandSurfaceKHR(inst, &(VkWaylandSurfaceCreateInfoKHR){.sType = VK_STRUCTURE_TYPE_WAYLAND_SURFACE_CREATE_INFO_KHR, .display = bee_display, .surface = bee_surface}, 0, &surface));
    VkPhysicalDevice all[16]; uint32_t n = 16; vkEnumeratePhysicalDevices(inst, &n, all);
    int best = -1;
    for (uint32_t i = 0; i < n; i++) {
        VkPhysicalDeviceProperties p; vkGetPhysicalDeviceProperties(all[i], &p);
        if (p.apiVersion < VK_API_VERSION_1_3) continue;
        VkPhysicalDeviceVulkan12Features f12 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
        VkPhysicalDeviceVulkan13Features f13 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES, .pNext = &f12};
        VkPhysicalDeviceFeatures2 f2 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &f13}; vkGetPhysicalDeviceFeatures2(all[i], &f2);
        if (!f13.dynamicRendering || !f13.synchronization2 || !f13.shaderDemoteToHelperInvocation) continue;
        // So that content can have many pictures at once. Every GPU for a desktop with Vulkan 1.3 has it.
        if (!f12.shaderSampledImageArrayNonUniformIndexing || !f12.descriptorBindingPartiallyBound || !f12.descriptorBindingSampledImageUpdateAfterBind) continue;
        VkQueueFamilyProperties q[16]; uint32_t qn = 16; vkGetPhysicalDeviceQueueFamilyProperties(all[i], &qn, q);
        for (uint32_t k = 0; k < qn; k++) {
            VkBool32 can = bee_headless; if (!bee_headless) vkGetPhysicalDeviceSurfaceSupportKHR(all[i], k, surface, &can);
            if ((q[k].queueFlags & (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT)) != (VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT) || !can) continue;
            int score = p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 3 : p.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 2 : 1;
            const char *want = getenv("BEE_GPU"); if (want && strstr(p.deviceName, want)) score += 10;
            if (score > best) { best = score; phys = all[i]; family = k; ns_per_tick = q[k].timestampValidBits ? p.limits.timestampPeriod : 0; tick_mask = q[k].timestampValidBits >= 64 ? UINT64_MAX : (1ull << q[k].timestampValidBits) - 1; memcpy(device_name, p.deviceName, sizeof device_name); }
            break;
        }
    }
    gpu.card = best % 10 == 3;
    if (best < 0) { fprintf(stderr, "beeui: no GPU with Vulkan 1.3\n"); return false; }
    vkGetPhysicalDeviceMemoryProperties(phys, &mem);
    float one = 1;
    // What content may use, wherever the GPU has it: bee_gpu() says what was turned on.
    VkPhysicalDeviceFeatures have; vkGetPhysicalDeviceFeatures(phys, &have);
    VkPhysicalDeviceFeatures want_features = {.robustBufferAccess = VK_TRUE, .multiDrawIndirect = have.multiDrawIndirect, .drawIndirectFirstInstance = have.drawIndirectFirstInstance, .geometryShader = have.geometryShader, .wideLines = have.wideLines, .shaderFloat64 = have.shaderFloat64};
    gpu.features = want_features;
    if (!bee_headless) de[den++] = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
    // Ray hardware, where there is any.
    const char *re[3] = {VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME, VK_KHR_RAY_QUERY_EXTENSION_NAME, VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME}; int found = 0;
    uint32_t en = 0; vkEnumerateDeviceExtensionProperties(phys, 0, &en, 0);
    VkExtensionProperties *ep = calloc(en + 1, sizeof *ep);
    bool piped = false;
    if (ep && vkEnumerateDeviceExtensionProperties(phys, 0, &en, ep) >= 0) for (uint32_t i = 0; i < en; i++) {
        for (int k = 0; k < 3; k++) found += !strcmp(ep[i].extensionName, re[k]);
        piped = piped || !strcmp(ep[i].extensionName, VK_KHR_RAY_TRACING_PIPELINE_EXTENSION_NAME);
    }
    free(ep);
    VkPhysicalDeviceRayQueryFeaturesKHR rq = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR};
    VkPhysicalDeviceAccelerationStructureFeaturesKHR as = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR, .pNext = &rq};
    if (found == 3) {
        VkPhysicalDeviceVulkan12Features h12 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, .pNext = &as};
        vkGetPhysicalDeviceFeatures2(phys, &(VkPhysicalDeviceFeatures2){.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &h12});
        gpu.rays = rq.rayQuery && as.accelerationStructure && h12.bufferDeviceAddress && !getenv("BEE_NO_RAYS");
        rq = (VkPhysicalDeviceRayQueryFeaturesKHR){.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR, .rayQuery = VK_TRUE};
        as = (VkPhysicalDeviceAccelerationStructureFeaturesKHR){.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR, .pNext = &rq, .accelerationStructure = VK_TRUE};
    }
    if (gpu.rays) for (int k = 0; k < 3; k++) de[den++] = re[k];
    // And pipelines for shaders that follow rays, where it has them.
    VkPhysicalDeviceRayTracingPipelineFeaturesKHR rp = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_FEATURES_KHR};
    if (gpu.rays && piped) {
        vkGetPhysicalDeviceFeatures2(phys, &(VkPhysicalDeviceFeatures2){.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &rp});
        gpu.ray_pipes = rp.rayTracingPipeline;
        rp = (VkPhysicalDeviceRayTracingPipelineFeaturesKHR){.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_FEATURES_KHR, .rayTracingPipeline = VK_TRUE};
    }
    if (gpu.ray_pipes) { de[den++] = VK_KHR_RAY_TRACING_PIPELINE_EXTENSION_NAME; rq.pNext = &rp; }
    VkPhysicalDeviceVulkan12Features f12 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, .pNext = gpu.rays ? &as : 0, .bufferDeviceAddress = gpu.rays, .shaderSampledImageArrayNonUniformIndexing = VK_TRUE, .descriptorBindingPartiallyBound = VK_TRUE, .descriptorBindingSampledImageUpdateAfterBind = VK_TRUE};
    VkPhysicalDeviceVulkan13Features f13 = {.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES, .dynamicRendering = VK_TRUE, .synchronization2 = VK_TRUE, .shaderDemoteToHelperInvocation = VK_TRUE, .pNext = &f12};
    TRY(vkCreateDevice(phys, &(VkDeviceCreateInfo){.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .pNext = &f13, .queueCreateInfoCount = 1, .pQueueCreateInfos = &(VkDeviceQueueCreateInfo){.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueFamilyIndex = family, .queueCount = 1, .pQueuePriorities = &one}, .enabledExtensionCount = den, .ppEnabledExtensionNames = de, .pEnabledFeatures = &want_features}, 0, &dev));
    vkGetDeviceQueue(dev, family, 0, &queue);
    TRY(vkCreateCommandPool(dev, &(VkCommandPoolCreateInfo){.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, .queueFamilyIndex = family}, 0, &pool));
    TRY(vkAllocateCommandBuffers(dev, &(VkCommandBufferAllocateInfo){.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = pool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = FRAMES}, cmd));
    for (int i = 0; i < 8; i++) TRY(vkCreateSemaphore(dev, &(VkSemaphoreCreateInfo){.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO}, 0, &done_sem[i]));
    for (int i = 0; i < FRAMES; i++) {
        TRY(vkCreateSemaphore(dev, &(VkSemaphoreCreateInfo){.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO}, 0, &got_sem[i]));
        TRY(vkCreateFence(dev, &(VkFenceCreateInfo){.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, .flags = VK_FENCE_CREATE_SIGNALED_BIT}, 0, &fence[i]));
    }
    TRY(vkCreateQueryPool(dev, &(VkQueryPoolCreateInfo){.sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, .queryType = VK_QUERY_TYPE_TIMESTAMP, .queryCount = 2 * FRAMES}, 0, &queries));
    TRY(vkCreateSampler(dev, &(VkSamplerCreateInfo){.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE}, 0, &sampler)); // nearest: glyphs sit on whole pixels
    TRY(vkCreateSampler(dev, &(VkSamplerCreateInfo){.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, .magFilter = VK_FILTER_LINEAR, .minFilter = VK_FILTER_LINEAR, .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE}, 0, &smooth));
    TRY(vkCreateDescriptorSetLayout(dev, &(VkDescriptorSetLayoutCreateInfo){.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 3, .pBindings = (VkDescriptorSetLayoutBinding[]){{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, 0}, {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, 0}, {2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, 0}}}, 0, &dsl));
    TRY(vkCreateDescriptorPool(dev, &(VkDescriptorPoolCreateInfo){.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 1, .poolSizeCount = 1, .pPoolSizes = &(VkDescriptorPoolSize){VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 3}}, 0, &dpool));
    TRY(vkAllocateDescriptorSets(dev, &(VkDescriptorSetAllocateInfo){.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = dpool, .descriptorSetCount = 1, .pSetLayouts = &dsl}, &dset));
    TRY(vkCreatePipelineLayout(dev, &(VkPipelineLayoutCreateInfo){.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &dsl, .pushConstantRangeCount = 1, .pPushConstantRanges = &(VkPushConstantRange){VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 128}}, 0, &layout));
    VkVertexInputAttributeDescription ua[5]; for (uint32_t i = 0; i < 5; i++) ua[i] = (VkVertexInputAttributeDescription){i, 0, VK_FORMAT_R32G32B32A32_SFLOAT, i * 16};
    VkPipelineVertexInputStateCreateInfo none = {.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO}, ui = none;
    ui.vertexBindingDescriptionCount = 1;
    ui.pVertexBindingDescriptions = &(VkVertexInputBindingDescription){0, UI_STRIDE, VK_VERTEX_INPUT_RATE_INSTANCE}; ui.vertexAttributeDescriptionCount = 5; ui.pVertexAttributeDescriptions = ua;
    for (uint32_t i = 0; i < 2; i++) if (bee_image(i, (uint8_t[3]){0}, 3, 1, 1) != 1) return false; // so that there is always one
    return pipeline(&ui_pipe, ui_vs, sizeof ui_vs, ui_fs, sizeof ui_fs, &ui, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP);
}

// One run on the queue that is waited for (uploads and read-backs, never in a frame).
static bool now_begin(VkCommandBuffer *c) {
    TRY(vkAllocateCommandBuffers(dev, &(VkCommandBufferAllocateInfo){.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = pool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1}, c));
    TRY(vkBeginCommandBuffer(*c, &(VkCommandBufferBeginInfo){.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT}));
    return true;
}
static bool now_end(VkCommandBuffer c) {
    vkEndCommandBuffer(c);
    bool r = OK(vkQueueSubmit(queue, 1, &(VkSubmitInfo){.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &c}, 0)) && OK(vkQueueWaitIdle(queue));
    vkFreeCommandBuffers(dev, pool, 1, &c);
    return r;
}

// The glyphs: w * h bytes of coverage. 1 fine; 0 try again; -1 the GPU is lost.
int32_t bee_atlas(const uint8_t *px, size_t n, uint32_t w, uint32_t h) {
    if (!dev || !w || !h || w > 8192 || h > 8192 || n != (size_t)w * h) return 0;
    vkDeviceWaitIdle(dev);
    Buf s; VkCommandBuffer c;
    if (!bee_buf_new(&s, n, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, false)) return 0;
    memcpy(s.p, px, n);
    bee_img_free(&atlas);
    bool r = bee_img_new(&atlas, (int)w, (int)h, VK_FORMAT_R8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_SAMPLE_COUNT_1_BIT) && now_begin(&c);
    if (r) {
        bee_barrier(c, atlas.i, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 0, 0, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
        vkCmdCopyBufferToImage(c, s.b, atlas.i, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &(VkBufferImageCopy){.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .imageExtent = {w, h, 1}});
        bee_barrier(c, atlas.i, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
        r = now_end(c);
        vkUpdateDescriptorSets(dev, 1, &(VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = dset, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &(VkDescriptorImageInfo){sampler, atlas.v, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}}, 0, 0);
    }
    bee_buf_free(&s);
    if (!r) bee_img_free(&atlas); // and bee_draw draws nothing until there is one
    return lost ? -1 : r;
}

// One of the two images that the UI can show (mode 3), 0 or 1: w * h * 3 bytes of RGB, as a screen has them. As bee_atlas.
int32_t bee_image(uint32_t which, const uint8_t *rgb, size_t n, uint32_t w, uint32_t h) {
    if (!dev || which > 1 || !w || !h || w > 16384 || h > 16384 || n != (size_t)w * h * 3) return 0;
    Buf s; VkCommandBuffer c; Img *image = &images[which];
    if (!bee_buf_new(&s, (size_t)w * h * 4, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, false)) return 0;
    uint32_t *p = s.p;
    for (size_t i = 0; i < (size_t)w * h; i++) p[i] = rgb[i * 3] | (uint32_t)rgb[i * 3 + 1] << 8 | (uint32_t)rgb[i * 3 + 2] << 16 | 0xff000000u;
    const VkImageAspectFlags a = VK_IMAGE_ASPECT_COLOR_BIT; const VkPipelineStageFlags2 fs = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, copy = VK_PIPELINE_STAGE_2_COPY_BIT;
    bool new = !image->v || image_w[which] != w || image_h[which] != h, r = true;
    if (new) { // the one that is shown stays until there is another
        Img i;
        r = bee_img_new(&i, (int)w, (int)h, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_SAMPLE_COUNT_1_BIT);
        if (!r) bee_img_free(&i);
        if (r) { vkDeviceWaitIdle(dev); bee_img_free(image); *image = i; image_w[which] = w; image_h[which] = h; }
    }
    if (r) r = now_begin(&c);
    if (r) {
        bee_barrier(c, image->i, a, new ? VK_IMAGE_LAYOUT_UNDEFINED : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, new ? 0 : fs, 0, copy, VK_ACCESS_2_TRANSFER_WRITE_BIT);
        vkCmdCopyBufferToImage(c, s.b, image->i, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &(VkBufferImageCopy){.imageSubresource = {a, 0, 0, 1}, .imageExtent = {w, h, 1}});
        bee_barrier(c, image->i, a, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, copy, VK_ACCESS_2_TRANSFER_WRITE_BIT, fs, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
        r = now_end(c);
        if (new) vkUpdateDescriptorSets(dev, 1, &(VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = dset, .dstBinding = 1 + which, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &(VkDescriptorImageInfo){smooth, image->v, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}}, 0, 0);
    }
    bee_buf_free(&s);
    return lost ? -1 : r;
}

// Parts of an image that is there already: `at` has x, y, w and h of each, and `rgb` their pixels one after the other. As bee_atlas.
int32_t bee_image_parts(uint32_t which, const uint32_t *at, size_t many, const uint8_t *rgb, size_t bytes) {
    if (!dev || which > 1 || !images[which].v || !many || many % 4 || many > 1 << 20) return 0;
    const size_t n = many / 4; size_t sum = 0;
    for (size_t i = 0; i < n; i++) {
        const uint32_t *a = at + i * 4;
        if (!a[2] || !a[3] || a[2] > image_w[which] || a[3] > image_h[which] || a[0] > image_w[which] - a[2] || a[1] > image_h[which] - a[3]) return 0;
        sum += (size_t)a[2] * a[3];
    }
    if (sum * 3 != bytes) return 0;
    Buf s; VkCommandBuffer c;
    VkBufferImageCopy *to = calloc(n, sizeof *to);
    if (!to) return 0;
    if (!bee_buf_new(&s, sum * 4, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, false)) { free(to); return 0; }
    uint32_t *p = s.p;
    for (size_t i = 0; i < sum; i++) p[i] = rgb[i * 3] | (uint32_t)rgb[i * 3 + 1] << 8 | (uint32_t)rgb[i * 3 + 2] << 16 | 0xff000000u;
    const VkImageAspectFlags a = VK_IMAGE_ASPECT_COLOR_BIT; const VkPipelineStageFlags2 fs = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, copy = VK_PIPELINE_STAGE_2_COPY_BIT;
    sum = 0;
    for (size_t i = 0; i < n; i++) {
        const uint32_t *q = at + i * 4;
        to[i] = (VkBufferImageCopy){.bufferOffset = sum * 4, .imageSubresource = {a, 0, 0, 1}, .imageOffset = {(int32_t)q[0], (int32_t)q[1], 0}, .imageExtent = {q[2], q[3], 1}};
        sum += (size_t)q[2] * q[3];
    }
    bool r = now_begin(&c);
    if (r) {
        bee_barrier(c, images[which].i, a, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, fs, 0, copy, VK_ACCESS_2_TRANSFER_WRITE_BIT);
        vkCmdCopyBufferToImage(c, s.b, images[which].i, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, (uint32_t)n, to);
        bee_barrier(c, images[which].i, a, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, copy, VK_ACCESS_2_TRANSFER_WRITE_BIT, fs, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
        r = now_end(c);
    }
    bee_buf_free(&s); free(to);
    return lost ? -1 : r;
}

// clear: 4 floats, the colour where no content is. ui: 20 floats a shape.
// 1 drawn; 0 try again later; -1 the GPU is lost.
int32_t bee_draw(const float *clear, size_t clear_n, const float *ui, size_t ui_n) {
    if (lost || !dev) return -1;
    if (clear_n != 4 || ui_n % 20 || ui_n / 20 > 1u << 22 || !atlas.v) return 0;
    if (!resize()) return lost ? -1 : 0;
    unsigned f = turn;
    VkResult waited = vkWaitForFences(dev, 1, &fence[f], VK_TRUE, 1000000000ull);
    if (waited == VK_TIMEOUT) return 0; // the GPU still uses what this frame would write
    if (!bee_ok(waited, "waiting for the GPU")) return -1;
    if (timed[f] && ns_per_tick > 0) { uint64_t t[2]; if (vkGetQueryPoolResults(dev, queries, f * 2, 2, sizeof t, t, 8, VK_QUERY_RESULT_64_BIT) == VK_SUCCESS) gpu_ms = (float)((t[1] - t[0]) & tick_mask) * ns_per_tick * 1e-6f; }
    if (ui_n && ui_buf[f].size < ui_n * 4) { bee_buf_free(&ui_buf[f]); if (!bee_buf_new(&ui_buf[f], ui_n * 8, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, false)) return 0; }
    if (ui_n) memcpy(ui_buf[f].p, ui, ui_n * 4);
    if (content && !content->prepare(tw, th, f)) return lost ? -1 : 0;
    uint32_t img = 0;
    if (!bee_headless) {
        VkResult r = vkAcquireNextImageKHR(dev, chain, 1000000000ull, got_sem[f], 0, &img);
        if (r == VK_ERROR_OUT_OF_DATE_KHR) { chain_size.width = 0; return 0; }
        if (r == VK_TIMEOUT || r == VK_NOT_READY) return 0;
        if (!bee_ok(r, "acquiring an image")) return -1;
    }
    vkResetFences(dev, 1, &fence[f]);
    VkCommandBuffer c = cmd[f];
    vkResetCommandBuffer(c, 0);
    if (!OK(vkBeginCommandBuffer(c, &(VkCommandBufferBeginInfo){.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT}))) return -1;
    vkCmdResetQueryPool(c, queries, f * 2, 2);
    if (tick_mask) vkCmdWriteTimestamp2(c, VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT, queries, f * 2);
    const VkPipelineStageFlags2 cs = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT;
    const VkAccessFlags2 cw = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT;
    // The frames in flight share this image, so each waits for what the last one did to it.
    bee_barrier(c, target.i, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, cs | VK_PIPELINE_STAGE_2_BLIT_BIT | VK_PIPELINE_STAGE_2_COPY_BIT, cw, cs, cw);
    if (content) {
        content->record(c, target.v, clear, f);
        bee_barrier(c, target.i, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, cs, cw, cs, cw);
    }
    VkRect2D whole = {.extent = {(uint32_t)tw, (uint32_t)th}};
    VkRenderingAttachmentInfo ua = {.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, .imageView = target.v, .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, .loadOp = content ? VK_ATTACHMENT_LOAD_OP_LOAD : VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = VK_ATTACHMENT_STORE_OP_STORE};
    memcpy(ua.clearValue.color.float32, clear, 16);
    vkCmdBeginRendering(c, &(VkRenderingInfo){.sType = VK_STRUCTURE_TYPE_RENDERING_INFO, .renderArea = whole, .layerCount = 1, .colorAttachmentCount = 1, .pColorAttachments = &ua});
    if (ui_n) {
        vkCmdSetViewport(c, 0, 1, &(VkViewport){0, 0, (float)tw, (float)th, 0, 1}); vkCmdSetScissor(c, 0, 1, &whole);
        vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, ui_pipe);
        vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_GRAPHICS, layout, 0, 1, &dset, 0, 0);
        vkCmdPushConstants(c, layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 8, (float[]){(float)tw, (float)th});
        vkCmdBindVertexBuffers(c, 0, 1, &ui_buf[f].b, &(VkDeviceSize){0});
        vkCmdDraw(c, 4, (uint32_t)(ui_n / 20), 0, 0);
    }
    vkCmdEndRendering(c);
    bee_barrier(c, target.i, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, cs, cw, VK_PIPELINE_STAGE_2_BLIT_BIT | VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
    if (!bee_headless) {
        bee_barrier(c, chain_img[img], VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_PIPELINE_STAGE_2_BLIT_BIT, 0, VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT);
        VkImageSubresourceLayers l = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        vkCmdBlitImage(c, target.i, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, chain_img[img], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &(VkImageBlit){.srcSubresource = l, .srcOffsets = {{0}, {tw, th, 1}}, .dstSubresource = l, .dstOffsets = {{0}, {(int)chain_size.width, (int)chain_size.height, 1}}}, VK_FILTER_NEAREST);
        bee_barrier(c, chain_img[img], VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_PIPELINE_STAGE_2_BLIT_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, 0, 0);
    }
    if (tick_mask) vkCmdWriteTimestamp2(c, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, queries, f * 2 + 1);
    if (!OK(vkEndCommandBuffer(c))) return -1;
    VkSemaphoreSubmitInfo wait = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO, .semaphore = got_sem[f], .stageMask = VK_PIPELINE_STAGE_2_BLIT_BIT}, sig = {.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO, .semaphore = done_sem[img], .stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT};
    if (!OK(vkQueueSubmit2(queue, 1, &(VkSubmitInfo2){.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2, .waitSemaphoreInfoCount = !bee_headless, .pWaitSemaphoreInfos = &wait, .commandBufferInfoCount = 1, .pCommandBufferInfos = &(VkCommandBufferSubmitInfo){.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO, .commandBuffer = c}, .signalSemaphoreInfoCount = !bee_headless, .pSignalSemaphoreInfos = &sig}, fence[f]))) return -1;
    timed[f] = true; frame_no++; turn = (turn + 1) % FRAMES;
    if (!bee_headless) {
        bee_frame_requested();
        VkResult r = vkQueuePresentKHR(queue, &(VkPresentInfoKHR){.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, .waitSemaphoreCount = 1, .pWaitSemaphores = &done_sem[img], .swapchainCount = 1, .pSwapchains = &chain, .pImageIndices = &img});
        if (r == VK_ERROR_OUT_OF_DATE_KHR) { chain_size.width = 0; bee_frame_dropped(); return 0; }
        if (!bee_ok(r, "presenting")) return -1;
    }
    return 1;
}

// Between frames, when none can be shown: only what the content works at. As bee_draw.
int32_t bee_work(void) {
    if (lost || !dev) return -1;
    if (!content || !content->work) return 0;
    const unsigned f = turn;
    VkResult waited = vkWaitForFences(dev, 1, &fence[f], VK_TRUE, 1000000000ull);
    if (waited == VK_TIMEOUT) return 0;
    if (!bee_ok(waited, "waiting for the GPU")) return -1;
    vkResetCommandBuffer(cmd[f], 0);
    if (!OK(vkBeginCommandBuffer(cmd[f], &(VkCommandBufferBeginInfo){.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT}))) return -1;
    content->work(cmd[f], f);
    if (!OK(vkEndCommandBuffer(cmd[f]))) return -1;
    vkResetFences(dev, 1, &fence[f]);
    if (!OK(vkQueueSubmit2(queue, 1, &(VkSubmitInfo2){.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2, .commandBufferInfoCount = 1, .pCommandBufferInfos = &(VkCommandBufferSubmitInfo){.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO, .commandBuffer = cmd[f]}}, fence[f]))) return -1;
    timed[f] = false; frame_no++; turn = (turn + 1) % FRAMES;
    return 1;
}
// The last frame as RGB bytes, row by row from the top. Its size in bytes; filled only if it fits.
size_t bee_pixels(uint8_t *out, size_t n) {
    size_t want = (size_t)tw * (size_t)th * 3;
    if (!want || n < want) return want;
    VkCommandBuffer c; vkDeviceWaitIdle(dev);
    if (!bee_buf_new(&shot, (size_t)tw * (size_t)th * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true)) return 0;
    if (!now_begin(&c)) { bee_buf_free(&shot); return 0; }
    vkCmdCopyImageToBuffer(c, target.i, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, shot.b, 1, &(VkBufferImageCopy){.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .imageExtent = {(uint32_t)tw, (uint32_t)th, 1}});
    vkCmdPipelineBarrier2(c, &(VkDependencyInfo){.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .memoryBarrierCount = 1, .pMemoryBarriers = &(VkMemoryBarrier2){.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2, .srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT, .srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT, .dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT, .dstAccessMask = VK_ACCESS_2_HOST_READ_BIT}});
    if (!now_end(c)) { bee_buf_free(&shot); return 0; }
    const uint8_t *p = shot.p;
    for (size_t i = 0; i < (size_t)tw * (size_t)th; i++) memcpy(out + i * 3, p + i * 4, 3);
    bee_buf_free(&shot);
    return want;
}
// The content alone, without the UI, at a size of its own, whether or not the window is seen: w * h * 3 bytes of
// RGB from the top. It waits for the GPU. What the content shows has to be set for it before, and again after.
int32_t bee_picture(const float *clear, size_t clear_n, uint32_t w, uint32_t h, uint8_t *out, size_t n) {
    if (lost || !dev || !content || clear_n != 4 || w < 16 || h < 16 || w > 4096 || h > 4096 || n != (size_t)w * h * 3) return 0;
    vkDeviceWaitIdle(dev);
    Img t = {}; Buf b = {}; VkCommandBuffer c;
    const VkImageAspectFlags a = VK_IMAGE_ASPECT_COLOR_BIT; const VkPipelineStageFlags2 cs = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, copy = VK_PIPELINE_STAGE_2_COPY_BIT;
    bool r = bee_img_new(&t, (int)w, (int)h, FORMAT, VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, VK_SAMPLE_COUNT_1_BIT) &&
        bee_buf_new(&b, (size_t)w * h * 4, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true) && content->prepare((int)w, (int)h, turn) && now_begin(&c);
    if (r) {
        bee_barrier(c, t.i, a, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, 0, 0, cs, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
        content->record(c, t.v, clear, turn);
        bee_barrier(c, t.i, a, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, cs, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, copy, VK_ACCESS_2_TRANSFER_READ_BIT);
        vkCmdCopyImageToBuffer(c, t.i, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, b.b, 1, &(VkBufferImageCopy){.imageSubresource = {a, 0, 0, 1}, .imageExtent = {w, h, 1}});
        vkCmdPipelineBarrier2(c, &(VkDependencyInfo){.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .memoryBarrierCount = 1, .pMemoryBarriers = &(VkMemoryBarrier2){.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2, .srcStageMask = copy, .srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT, .dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT, .dstAccessMask = VK_ACCESS_2_HOST_READ_BIT}});
        r = now_end(c);
        if (r) for (size_t i = 0; i < (size_t)w * h; i++) memcpy(out + i * 3, (const uint8_t *)b.p + i * 4, 3);
    }
    bee_buf_free(&b); bee_img_free(&t);
    return r;
}
float bee_gpu_ms(void) { return gpu_ms; }
size_t bee_gpu_name(uint8_t *out, size_t n) { size_t k = strlen(device_name); if (k > n) k = n; memcpy(out, device_name, k); return k; }

void gpu_close(void) {
    if (dev) {
        vkDeviceWaitIdle(dev);
        if (content) { content->close(); content = 0; }
        for (int i = 0; i < FRAMES; i++) { bee_buf_free(&ui_buf[i]); vkDestroyFence(dev, fence[i], 0); vkDestroySemaphore(dev, got_sem[i], 0); }
        for (int i = 0; i < 8; i++) vkDestroySemaphore(dev, done_sem[i], 0);
        bee_img_free(&target); bee_img_free(&atlas); bee_img_free(&images[0]); bee_img_free(&images[1]); vkDestroySampler(dev, smooth, 0);
        vkDestroyPipeline(dev, ui_pipe, 0);
        vkDestroyPipelineLayout(dev, layout, 0); vkDestroyDescriptorPool(dev, dpool, 0); vkDestroyDescriptorSetLayout(dev, dsl, 0);
        vkDestroySampler(dev, sampler, 0); vkDestroyQueryPool(dev, queries, 0); vkDestroyCommandPool(dev, pool, 0);
        if (chain) vkDestroySwapchainKHR(dev, chain, 0);
        vkDestroyDevice(dev, 0); dev = 0;
    }
    if (surface) vkDestroySurfaceKHR(inst, surface, 0);
    if (inst) vkDestroyInstance(inst, 0);
    surface = 0; inst = 0;
}
