// For C that draws its own content under BeeUi's shapes: a 3D view, a video, a plot.
// BeeUi knows nothing of what it draws. It lends its device, and calls three functions.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <vulkan/vulkan.h>

#define BEE_FRAMES 2 // in flight at once
#define BEE_FORMAT VK_FORMAT_R8G8B8A8_UNORM

typedef struct { VkDevice dev; VkPhysicalDevice phys; VkPhysicalDeviceFeatures features; /* It follows rays by itself (ray queries), and shaders may be given addresses. */ bool rays; /* It is a card of its own, not a part of the processor. */ bool card; /* Shaders that follow rays may have a pipeline of their own (a ray tracing pipeline), which some GPUs run faster than a compute shader. */ bool ray_pipes; } BeeGpu;
typedef struct { VkBuffer b; VkDeviceMemory m; void *p; VkDeviceSize size; } BeeBuf; // always mapped
typedef struct { VkImage i; VkDeviceMemory m; VkImageView v; } BeeImg;
typedef struct {
    // The window's size, and which of BEE_FRAMES this is. The GPU is done with that one's last
    // use, so its buffers may be written. False: skip this frame.
    bool (*prepare)(int w, int h, unsigned frame);
    // On a queue that can draw and compute. Fills the whole target, which is a colour attachment before and after.
    void (*record)(VkCommandBuffer c, VkImageView target, const float clear[4], unsigned frame);
    // Or null: work that shows nothing yet, for while the window can't be seen and nothing is drawn.
    void (*work)(VkCommandBuffer c, unsigned frame);
    void (*close)(void); // the device is idle, and about to go
} BeeContent;

const BeeGpu *bee_gpu(void); // null before a window is open, or once the GPU is lost
void bee_set_content(const BeeContent *content);
uint32_t bee_frames(void);

bool bee_ok(VkResult r, const char *what); // says what failed; notes a lost device
bool bee_buf_new(BeeBuf *b, VkDeviceSize size, VkBufferUsageFlags use, bool read);
void bee_buf_free(BeeBuf *b);
bool bee_img_new(BeeImg *i, int w, int h, VkFormat f, VkImageUsageFlags use, VkSampleCountFlagBits s);
void bee_img_free(BeeImg *i);
VkShaderModule bee_shader(const uint32_t *code, size_t bytes);
void bee_barrier(VkCommandBuffer c, VkImage i, VkImageAspectFlags a, VkImageLayout from, VkImageLayout to, VkPipelineStageFlags2 s0, VkAccessFlags2 a0, VkPipelineStageFlags2 s1, VkAccessFlags2 a1);
