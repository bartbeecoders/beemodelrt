#pragma once
#include "bee_gpu.h"
typedef struct { VkBuffer b; VkDeviceSize at; uint32_t vertices, indices; VkBuffer map; } BeeShape; // vertices of 16 bytes, then triangles; and where in a picture each vertex is, from at / 2 on, if it has that
bool bee_view_shape(uint32_t slot, BeeShape *s); // from view.c: false if there is none
void bee_trace_open(const BeeGpu *g);
void bee_trace_close(void);
void bee_trace_mesh(uint32_t slot, bool gone); // it is another one now, or its points moved
void bee_trace_record(VkCommandBuffer c, unsigned f); // before anything is drawn
bool bee_trace_draw(VkCommandBuffer c, uint32_t view, const float rect[4]); // false: there is nothing to see yet
