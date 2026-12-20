#ifndef IMAGE_SCALE_H
#define IMAGE_SCALE_H

#include <stdint.h>

void image_scale_rgb565(const uint16_t *source, int source_width,
                        int source_height, uint16_t *target,
                        int target_stride, int target_width,
                        int target_height);

#endif
