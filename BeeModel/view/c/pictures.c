// Pictures for surfaces: each with ever smaller copies of itself, in one array that shaders pick from. They are sent
// between two frames. It keeps no pointer that it is given.
#include "pictures.h"
#include <stdlib.h>
#include <string.h>

typedef struct { VkImage i; VkDeviceMemory m; VkImageView v; } Img;
typedef struct { BeeBuf from; VkBufferImageCopy *at; uint32_t n, x0, y0, x1, y1; } Patch; // tiles in the place of others, and the box around them
#define PATCHES 8
typedef struct { Img i; BeeBuf from; uint32_t w, h, levels, sent, patches; bool used, waits; Patch patch[PATCHES]; } Pic; // `from`: until the GPU has it; `sent`: in which frame
typedef struct { Img i; BeeBuf from; uint32_t frame; } Gone;
static VkDevice dev; static VkPhysicalDevice phys;
static Pic pic[BEE_PICTURES]; static Gone *gone; static uint32_t gone_n, gone_room;
static VkDescriptorSetLayout dsl; static VkDescriptorPool pool; static VkDescriptorSet set; static VkSampler sampler;

static void img_free(Img *i) { vkDestroyImageView(dev, i->v, 0); vkDestroyImage(dev, i->i, 0); vkFreeMemory(dev, i->m, 0); *i = (Img){}; }
static void later(Img i, BeeBuf b) {
    if (!i.i && !b.b) return;
    if (gone_n == gone_room) {
        Gone *g = realloc(gone, (gone_room * 2 + 16) * sizeof(Gone));
        if (!g) { vkDeviceWaitIdle(dev); img_free(&i); bee_buf_free(&b); return; }
        gone = g; gone_room = gone_room * 2 + 16;
    }
    gone[gone_n++] = (Gone){i, b, bee_frames()};
}
static bool img_new(Img *i, uint32_t w, uint32_t h, uint32_t levels) {
    *i = (Img){};
    if (!bee_ok(vkCreateImage(dev, &(VkImageCreateInfo){.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = VK_FORMAT_R8G8B8A8_SRGB, .extent = {w, h, 1}, .mipLevels = levels, .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT,
        .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT}, 0, &i->i), "a picture")) return false;
    VkMemoryRequirements q; vkGetImageMemoryRequirements(dev, i->i, &q);
    VkPhysicalDeviceMemoryProperties mem; vkGetPhysicalDeviceMemoryProperties(phys, &mem);
    for (uint32_t t = 0; t < mem.memoryTypeCount && !i->m; t++) if (q.memoryTypeBits >> t & 1 && mem.memoryTypes[t].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)
        if (vkAllocateMemory(dev, &(VkMemoryAllocateInfo){.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = q.size, .memoryTypeIndex = t}, 0, &i->m) != VK_SUCCESS) i->m = 0;
    if (i->m && bee_ok(vkBindImageMemory(dev, i->i, i->m, 0), "a picture") &&
        bee_ok(vkCreateImageView(dev, &(VkImageViewCreateInfo){.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = i->i, .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = VK_FORMAT_R8G8B8A8_SRGB, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, levels, 0, 1}}, 0, &i->v), "a picture")) return true;
    img_free(i);
    return false;
}

static void lose(Pic *p) {
    for (uint32_t k = 0; k < p->patches; k++) { bee_buf_free(&p->patch[k].from); free(p->patch[k].at); } // the GPU hasn't been told of these
    later(p->i, p->from); *p = (Pic){};
}

// RGBA, row by row from the top. 1 fine; 0 there is no room.
int32_t bee_view_picture(uint32_t slot, uint32_t w, uint32_t h, const uint8_t *d, size_t n) {
    if (!dev || slot >= BEE_PICTURES || !w || !h || w > 4096 || h > 4096 || n != (size_t)w * h * 4) return 0;
    Pic *p = &pic[slot];
    lose(p);
    uint32_t levels = 1; while ((w > h ? w : h) >> levels) levels++;
    if (!bee_buf_new(&p->from, n, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, false) || !img_new(&p->i, w, h, levels)) { bee_buf_free(&p->from); *p = (Pic){}; return 0; }
    memcpy(p->from.p, d, n);
    p->w = w; p->h = h; p->levels = levels; p->used = p->waits = true;
    // Nothing that is drawn now looks at this one yet.
    vkUpdateDescriptorSets(dev, 1, &(VkWriteDescriptorSet){.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = 0, .dstArrayElement = slot, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        .pImageInfo = &(VkDescriptorImageInfo){sampler, p->i.v, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}}, 0, 0);
    return 1;
}
void bee_view_picture_drop(uint32_t slot) { if (slot < BEE_PICTURES && pic[slot].used) lose(&pic[slot]); }
// Parts of one that is there already, n of them: `at` has x, y, w and h of each, and `d` their pixels one after the other.
// 1 fine; 0 it can't, and nothing changed.
int32_t bee_view_picture_parts(uint32_t slot, const uint32_t *at, size_t many, const uint8_t *d, size_t bytes) {
    if (!dev || slot >= BEE_PICTURES || !pic[slot].used || !many || many % 4 || many > 1 << 20 || pic[slot].patches == PATCHES) return 0;
    Pic *p = &pic[slot]; const uint32_t n = (uint32_t)(many / 4); size_t sum = 0;
    Patch q = {.n = n, .x0 = p->w, .y0 = p->h};
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t x = at[i * 4], y = at[i * 4 + 1], w = at[i * 4 + 2], h = at[i * 4 + 3];
        if (!w || !h || w > p->w || h > p->h || x > p->w - w || y > p->h - h) return 0;
        sum += (size_t)w * h * 4;
    }
    if (sum != bytes) return 0;
    q.at = calloc(n, sizeof *q.at);
    if (!q.at) return 0;
    if (!bee_buf_new(&q.from, bytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, false)) { free(q.at); return 0; }
    memcpy(q.from.p, d, bytes);
    sum = 0;
    for (uint32_t i = 0; i < n; i++) {
        const uint32_t x = at[i * 4], y = at[i * 4 + 1], w = at[i * 4 + 2], h = at[i * 4 + 3];
        q.at[i] = (VkBufferImageCopy){.bufferOffset = sum, .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .imageOffset = {(int32_t)x, (int32_t)y, 0}, .imageExtent = {w, h, 1}};
        sum += (size_t)w * h * 4;
        if (x < q.x0) q.x0 = x;
        if (y < q.y0) q.y0 = y;
        if (x + w > q.x1) q.x1 = x + w;
        if (y + h > q.y1) q.y1 = y + h;
    }
    p->patch[p->patches++] = q;
    return 1;
}

static void turn(VkCommandBuffer c, VkImage i, uint32_t level, uint32_t n, VkImageLayout from, VkImageLayout to, VkPipelineStageFlags2 s0, VkAccessFlags2 a0, VkPipelineStageFlags2 s1, VkAccessFlags2 a1) {
    vkCmdPipelineBarrier2(c, &(VkDependencyInfo){.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .imageMemoryBarrierCount = 1, .pImageMemoryBarriers = &(VkImageMemoryBarrier2){.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2, .srcStageMask = s0, .srcAccessMask = a0, .dstStageMask = s1, .dstAccessMask = a1,
        .oldLayout = from, .newLayout = to, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = i, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, level, n, 0, 1}}});
}
// Before anything is drawn.
void bee_pictures_record(VkCommandBuffer c) {
    for (uint32_t i = 0; i < gone_n;) if (bee_frames() - gone[i].frame > BEE_FRAMES) { img_free(&gone[i].i); bee_buf_free(&gone[i].from); gone[i] = gone[--gone_n]; } else i++;
    const VkPipelineStageFlags2 copy = VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, see = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
    const VkImageLayout none = VK_IMAGE_LAYOUT_UNDEFINED, to = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, from = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, read = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    for (uint32_t s = 0; s < BEE_PICTURES; s++) {
        Pic *p = &pic[s];
        if (!p->used) continue;
        if (!p->waits && p->from.b && bee_frames() - p->sent > BEE_FRAMES) bee_buf_free(&p->from);
        if (!p->waits && !p->patches) continue;
        // What is read of its smaller ones, and so what has to be made again: all of it, or around the patches.
        uint32_t x0 = p->w, y0 = p->h, x1 = 0, y1 = 0;
        if (p->waits) {
            x0 = y0 = 0; x1 = p->w; y1 = p->h;
            turn(c, p->i.i, 0, p->levels, none, to, 0, 0, copy, VK_ACCESS_2_TRANSFER_WRITE_BIT);
            vkCmdCopyBufferToImage(c, p->from.b, p->i.i, to, 1, &(VkBufferImageCopy){.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .imageExtent = {p->w, p->h, 1}});
            p->sent = bee_frames();
        } else turn(c, p->i.i, 0, p->levels, read, to, see, 0, copy, VK_ACCESS_2_TRANSFER_WRITE_BIT);
        for (uint32_t k = 0; k < p->patches; k++) {
            Patch *q = &p->patch[k];
            // One may lie over another.
            if (k || p->waits) turn(c, p->i.i, 0, 1, to, to, copy, VK_ACCESS_2_TRANSFER_WRITE_BIT, copy, VK_ACCESS_2_TRANSFER_WRITE_BIT);
            vkCmdCopyBufferToImage(c, q->from.b, p->i.i, to, q->n, q->at);
            if (q->x0 < x0) x0 = q->x0;
            if (q->y0 < y0) y0 = q->y0;
            if (q->x1 > x1) x1 = q->x1;
            if (q->y1 > y1) y1 = q->y1;
            free(q->at); later((Img){}, q->from); *q = (Patch){};
        }
        p->patches = 0;
        for (uint32_t l = 1; l < p->levels; l++) {
            turn(c, p->i.i, l - 1, 1, to, from, copy, VK_ACCESS_2_TRANSFER_WRITE_BIT, copy, VK_ACCESS_2_TRANSFER_READ_BIT);
            uint32_t w = p->w >> (l - 1), h = p->h >> (l - 1);
            if (!w) w = 1;
            if (!h) h = 1;
            const uint32_t w2 = w > 1 ? w / 2 : 1, h2 = h > 1 ? h / 2 : 1;
            // Two by two become one. With an odd number they don't, and then all of it is made again.
            if ((w & 1) || (h & 1)) { x0 = y0 = 0; x1 = w; y1 = h; } else { x0 &= ~1u; y0 &= ~1u; x1 = (x1 + 1) & ~1u; y1 = (y1 + 1) & ~1u; }
            const bool all = !x0 && !y0 && x1 >= w && y1 >= h;
            const uint32_t a0 = all ? 0 : x0 / 2, b0 = all ? 0 : y0 / 2, a1 = all ? w2 : x1 / 2, b1 = all ? h2 : y1 / 2;
            if (all) { x1 = w; y1 = h; }
            vkCmdBlitImage(c, p->i.i, from, p->i.i, to, 1, &(VkImageBlit){{VK_IMAGE_ASPECT_COLOR_BIT, l - 1, 0, 1}, {{(int32_t)x0, (int32_t)y0, 0}, {(int32_t)x1, (int32_t)y1, 1}}, {VK_IMAGE_ASPECT_COLOR_BIT, l, 0, 1}, {{(int32_t)a0, (int32_t)b0, 0}, {(int32_t)a1, (int32_t)b1, 1}}}, VK_FILTER_LINEAR);
            x0 = a0; y0 = b0; x1 = a1; y1 = b1;
        }
        if (p->levels > 1) turn(c, p->i.i, 0, p->levels - 1, from, read, copy, VK_ACCESS_2_TRANSFER_READ_BIT, see, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
        turn(c, p->i.i, p->levels - 1, 1, to, read, copy, VK_ACCESS_2_TRANSFER_WRITE_BIT, see, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
        p->waits = false;
    }
}
VkDescriptorSetLayout bee_pictures_layout(void) { return dsl; }
VkDescriptorSet bee_pictures_set(void) { return set; }
bool bee_pictures_open(const BeeGpu *g) {
    dev = g->dev; phys = g->phys;
    const VkDescriptorBindingFlags f = VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT | VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT;
    return bee_ok(vkCreateSampler(dev, &(VkSamplerCreateInfo){.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, .magFilter = VK_FILTER_LINEAR, .minFilter = VK_FILTER_LINEAR, .mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR, .maxLod = VK_LOD_CLAMP_NONE}, 0, &sampler), "the pictures") &&
        bee_ok(vkCreateDescriptorSetLayout(dev, &(VkDescriptorSetLayoutCreateInfo){.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .pNext = &(VkDescriptorSetLayoutBindingFlagsCreateInfo){.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO, .bindingCount = 1, .pBindingFlags = &f},
            .flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT, .bindingCount = 1, .pBindings = &(VkDescriptorSetLayoutBinding){0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, BEE_PICTURES, VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT | (g->ray_pipes ? VK_SHADER_STAGE_RAYGEN_BIT_KHR : 0), 0}}, 0, &dsl), "the pictures") &&
        bee_ok(vkCreateDescriptorPool(dev, &(VkDescriptorPoolCreateInfo){.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT, .maxSets = 1, .poolSizeCount = 1, .pPoolSizes = &(VkDescriptorPoolSize){VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, BEE_PICTURES}}, 0, &pool), "the pictures") &&
        bee_ok(vkAllocateDescriptorSets(dev, &(VkDescriptorSetAllocateInfo){.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = pool, .descriptorSetCount = 1, .pSetLayouts = &dsl}, &set), "the pictures");
}
void bee_pictures_close(void) {
    if (!dev) return;
    for (uint32_t s = 0; s < BEE_PICTURES; s++) if (pic[s].used) { for (uint32_t k = 0; k < pic[s].patches; k++) { bee_buf_free(&pic[s].patch[k].from); free(pic[s].patch[k].at); } img_free(&pic[s].i); bee_buf_free(&pic[s].from); }
    for (uint32_t i = 0; i < gone_n; i++) { img_free(&gone[i].i); bee_buf_free(&gone[i].from); }
    vkDestroyDescriptorPool(dev, pool, 0); vkDestroyDescriptorSetLayout(dev, dsl, 0); vkDestroySampler(dev, sampler, 0);
    free(gone); gone = 0; gone_n = gone_room = 0; memset(pic, 0, sizeof pic);
    dev = 0; pool = 0; dsl = 0; set = 0; sampler = 0;
}
