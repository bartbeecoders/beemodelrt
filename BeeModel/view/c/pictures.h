#pragma once
#include "bee_gpu.h"
#define BEE_PICTURES 256
bool bee_pictures_open(const BeeGpu *g);
void bee_pictures_close(void);
void bee_pictures_record(VkCommandBuffer c);
VkDescriptorSetLayout bee_pictures_layout(void);
VkDescriptorSet bee_pictures_set(void);
