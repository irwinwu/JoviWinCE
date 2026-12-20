#include "image_scale.h"
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define IMAGE_SCALE_ONE 65536U
#define IMAGE_SCALE_HALF 32768U

static uint32_t image_channel(uint16_t pixel, unsigned shift, uint32_t mask)
{
    return ((uint32_t)pixel >> shift) & mask;
}

static uint32_t image_blend(uint32_t first, uint32_t second, uint32_t fraction)
{
    return (first * (IMAGE_SCALE_ONE - fraction) +
            second * fraction + IMAGE_SCALE_HALF) >> 16;
}

static uint16_t image_interpolate(uint16_t top_left, uint16_t top_right,
                                  uint16_t bottom_left, uint16_t bottom_right,
                                  uint32_t x_fraction, uint32_t y_fraction)
{
    uint32_t red_top;
    uint32_t red_bottom;
    uint32_t green_top;
    uint32_t green_bottom;
    uint32_t blue_top;
    uint32_t blue_bottom;
    uint32_t red;
    uint32_t green;
    uint32_t blue;
    red_top = image_blend(image_channel(top_left, 11, 31),
                          image_channel(top_right, 11, 31), x_fraction);
    red_bottom = image_blend(image_channel(bottom_left, 11, 31),
                             image_channel(bottom_right, 11, 31), x_fraction);
    green_top = image_blend(image_channel(top_left, 5, 63),
                            image_channel(top_right, 5, 63), x_fraction);
    green_bottom = image_blend(image_channel(bottom_left, 5, 63),
                               image_channel(bottom_right, 5, 63), x_fraction);
    blue_top = image_blend(image_channel(top_left, 0, 31),
                          image_channel(top_right, 0, 31), x_fraction);
    blue_bottom = image_blend(image_channel(bottom_left, 0, 31),
                             image_channel(bottom_right, 0, 31), x_fraction);
    red = image_blend(red_top, red_bottom, y_fraction);
    green = image_blend(green_top, green_bottom, y_fraction);
    blue = image_blend(blue_top, blue_bottom, y_fraction);
    return (uint16_t)((red << 11) | (green << 5) | blue);
}

void image_scale_rgb565(const uint16_t *source, int source_width,
                        int source_height, uint16_t *target,
                        int target_stride, int target_width,
                        int target_height)
{
    uint64_t source_pixels;
    uint64_t target_pixels;
    uint64_t x_step = 0;
    uint64_t y_step = 0;
    uint64_t y_position = 0;
    int row;
    if (!source || !target || source_width <= 0 || source_height <= 0 ||
        target_width <= 0 || target_height <= 0 || target_stride < target_width) return;
    source_pixels = (uint64_t)(size_t)source_width * (uint64_t)(size_t)source_height;
    target_pixels = (uint64_t)(size_t)target_stride * (uint64_t)(size_t)target_height;
    if (source_pixels > (uint64_t)((size_t)-1 / sizeof(uint16_t))) return;
    if (target_pixels > (uint64_t)((size_t)-1 / sizeof(uint16_t))) return;
    if (source_width == target_width && source_height == target_height) {
        for (row = 0; row < target_height; ++row) {
            memcpy(target + (size_t)row * (size_t)target_stride,
                   source + (size_t)row * (size_t)source_width,
                   (size_t)source_width * sizeof(uint16_t));
        }
        return;
    }
    if (target_width > 1) {
        x_step = ((uint64_t)(source_width - 1) << 16) /
                 (uint64_t)(target_width - 1);
    }
    if (target_height > 1) {
        y_step = ((uint64_t)(source_height - 1) << 16) /
                 (uint64_t)(target_height - 1);
    }
    for (row = 0; row < target_height; ++row) {
        uint64_t x_position = 0;
        uint64_t y_coordinate = target_height == 1 ? 0 :
                                (row == target_height - 1 ?
                                 ((uint64_t)(source_height - 1) << 16) : y_position);
        int source_y = (int)(y_coordinate >> 16);
        uint32_t y_fraction = (uint32_t)(y_coordinate & 65535U);
        int next_source_y;
        int column;
        const uint16_t *top_row;
        const uint16_t *bottom_row;
        uint16_t *target_row = target + (size_t)row * (size_t)target_stride;
        if (source_y >= source_height) {
            source_y = source_height - 1;
            y_fraction = 0;
        }
        next_source_y = source_y + (source_y + 1 < source_height);
        top_row = source + (size_t)source_y * (size_t)source_width;
        bottom_row = source + (size_t)next_source_y * (size_t)source_width;
        for (column = 0; column < target_width; ++column) {
            uint64_t x_coordinate = target_width == 1 ? 0 :
                                    (column == target_width - 1 ?
                                     ((uint64_t)(source_width - 1) << 16) : x_position);
            int source_x = (int)(x_coordinate >> 16);
            uint32_t x_fraction = (uint32_t)(x_coordinate & 65535U);
            int next_source_x;
            if (source_x >= source_width) {
                source_x = source_width - 1;
                x_fraction = 0;
            }
            next_source_x = source_x + (source_x + 1 < source_width);
            target_row[column] = image_interpolate(top_row[source_x],
                                                   top_row[next_source_x],
                                                   bottom_row[source_x],
                                                   bottom_row[next_source_x],
                                                   x_fraction, y_fraction);
            x_position += x_step;
        }
        y_position += y_step;
    }
}
