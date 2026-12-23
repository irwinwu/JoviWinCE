#include "display_layout.h"

#include <limits.h>
#include <stddef.h>
#include <string.h>

static int positive_rect(display_rect rect)
{
    return rect.width > 0 && rect.height > 0;
}

static int64_t rect_right64(display_rect rect)
{
    return (int64_t)rect.left + (int64_t)rect.width;
}

static int64_t rect_bottom64(display_rect rect)
{
    return (int64_t)rect.top + (int64_t)rect.height;
}

static int int_from_i64(int64_t value, int *output)
{
    if (value < INT_MIN || value > INT_MAX || !output) return 0;
    *output = (int)value;
    return 1;
}

static void set_rect(display_rect *rect, int left, int top, int width, int height)
{
    rect->left = left;
    rect->top = top;
    rect->width = width;
    rect->height = height;
}

static int action_width_sum(const int *widths, int count, int gap)
{
    int64_t total = 0;
    int position;
    for (position = 0; position < count; ++position) total += widths[position];
    if (count > 1) total += (int64_t)(count - 1) * gap;
    return total > INT_MAX ? INT_MAX : (int)total;
}

static void place_action_row(display_rect *controls, const int *positions, int count,
                             int left, int top, int height, int gap, const int *widths,
                             int width_offset)
{
    int x = left;
    int position;
    for (position = 0; position < count; ++position) {
        int index = positions[position];
        set_rect(&controls[index], x, top, widths[width_offset + position], height);
        x += widths[width_offset + position] + gap;
    }
}

static int key_columns(int inner_width, int gap, int *key_width)
{
    int columns;
    for (columns = 13; columns >= 1; --columns) {
        int candidate = (inner_width - gap * (columns - 1)) / columns;
        if (candidate >= 40) {
            *key_width = candidate > 50 ? 50 : candidate;
            return columns;
        }
    }
    for (columns = 13; columns >= 1; --columns) {
        int candidate = (inner_width - gap * (columns - 1)) / columns;
        if (candidate >= 24) {
            *key_width = candidate;
            return columns;
        }
    }
    *key_width = 0;
    return 0;
}

int display_layout_valid_size(int width, int height)
{
    uint64_t pixels;
    if (width < DISPLAY_LAYOUT_PORTRAIT_MIN_WIDTH || height < DISPLAY_LAYOUT_MIN_HEIGHT ||
        (width < DISPLAY_LAYOUT_MIN_WIDTH && height < DISPLAY_LAYOUT_MIN_WIDTH) ||
        width > DISPLAY_LAYOUT_MAX_WIDTH || height > DISPLAY_LAYOUT_MAX_HEIGHT) return 0;
    pixels = (uint64_t)(unsigned int)width * (uint64_t)(unsigned int)height;
    return pixels <= (uint64_t)DISPLAY_LAYOUT_MAX_PIXELS;
}

int display_layout_compute(int width, int height, display_layout *layout)
{
    static const int action_controls[8] = {
        DISPLAY_CONTROL_ADDRESS, DISPLAY_CONTROL_CONNECT, DISPLAY_CONTROL_START,
        DISPLAY_CONTROL_DISCONNECT, DISPLAY_CONTROL_PROBE, DISPLAY_CONTROL_FULLSCREEN,
        DISPLAY_CONTROL_EXIT, DISPLAY_CONTROL_SCALE
    };
    static const int preferred_actions[8] = {190, 70, 94, 70, 98, 70, 70, 70};
    int action_widths[8];
    int action_positions[8];
    int inner_width;
    int action_height;
    int key_height;
    int status_height;
    int action_gap;
    int key_gap;
    int row_gap;
    int y;
    int row_position;
    int position;
    int remaining;
    int key_width;
    int columns;
    int rows;
    int menu_size;
    int menu_top;
    int toolbar_bottom;

    if (!layout) return 0;
    memset(layout, 0, sizeof(*layout));
    if (!display_layout_valid_size(width, height)) return 0;
    layout->screen_width = width;
    layout->screen_height = height;
    layout->pixel_stride = (width + 1) & ~1;
    layout->valid = 1;

    if (width == 800 && height == 480) {
        layout->toolbar_height = 112;
        layout->font_height = 17;
        set_rect(&layout->control[DISPLAY_CONTROL_ADDRESS], 8, 8, 190, 32);
        set_rect(&layout->control[DISPLAY_CONTROL_CONNECT], 206, 8, 70, 32);
        set_rect(&layout->control[DISPLAY_CONTROL_START], 282, 8, 94, 32);
        set_rect(&layout->control[DISPLAY_CONTROL_DISCONNECT], 382, 8, 70, 32);
        set_rect(&layout->control[DISPLAY_CONTROL_PROBE], 458, 8, 98, 32);
        set_rect(&layout->control[DISPLAY_CONTROL_FULLSCREEN], 562, 8, 70, 32);
        set_rect(&layout->control[DISPLAY_CONTROL_EXIT], 638, 8, 70, 32);
        set_rect(&layout->control[DISPLAY_CONTROL_SCALE], 714, 8, 70, 32);
        for (position = 0; position < 13; ++position) {
            set_rect(&layout->control[DISPLAY_CONTROL_KEY_FIRST + position],
                     8 + position * 54, 45, 50, 31);
        }
        set_rect(&layout->status_rect, 8, 82, width - 16, 28);
        set_rect(&layout->menu_rect, width - 32, height - 32, 32, 32);
        return 1;
    }

    inner_width = width - 16;
    action_gap = 6;
    key_gap = 4;
    row_gap = 5;
    action_height = height >= 320 ? 32 : 24;
    key_height = height >= 320 ? 31 : 24;
    status_height = height >= 320 ? 28 : 24;
    layout->font_height = height < 260 || width < 360 ? 12 :
                          height < 300 || width < 480 ? 14 :
                          height < 360 || width < 600 ? 16 : 17;

    y = 8;
    if (width >= 720) {
        for (position = 0; position < 8; ++position) action_widths[position] = preferred_actions[position];
        remaining = inner_width - action_width_sum(action_widths, 8, action_gap);
        for (position = 0; position < 8 && remaining < 0; ++position) {
            int minimum = position == 0 ? 120 : 54;
            int reduction = action_widths[position] - minimum;
            if (reduction > -remaining) reduction = -remaining;
            action_widths[position] -= reduction;
            remaining += reduction;
        }
        for (position = 0; position < 8; ++position) action_positions[position] = action_controls[position];
        place_action_row(layout->control, action_positions, 8, 8, y, action_height, action_gap,
                         action_widths, 0);
        y += action_height;
    } else {
        int first_buttons;
        int first_row_count;
        int available_for_first;
        int next_action;
        for (position = 0; position < 8; ++position) action_widths[position] = position == 0 ? 120 : 54;
        first_buttons = (inner_width - 120 + action_gap) / (54 + action_gap);
        if (first_buttons < 1) first_buttons = 1;
        if (first_buttons > 7) first_buttons = 7;
        available_for_first = inner_width - first_buttons * (54 + action_gap);
        if (available_for_first > 190) available_for_first = 190;
        if (available_for_first < 120) available_for_first = 120;
        action_widths[0] = available_for_first;
        action_positions[0] = action_controls[0];
        for (position = 0; position < first_buttons; ++position) {
            action_positions[position + 1] = action_controls[position + 1];
        }
        first_row_count = first_buttons + 1;
        place_action_row(layout->control, action_positions, first_row_count, 8, y,
                         action_height, action_gap, action_widths, 0);
        y += action_height;
        remaining = 7 - first_buttons;
        next_action = first_buttons + 1;
        while (remaining > 0) {
            int per_row = (inner_width + action_gap) / (54 + action_gap);
            int count = remaining < per_row ? remaining : per_row;
            int spare;
            if (count < 1) count = 1;
            spare = inner_width - count * 54 - (count - 1) * action_gap;
            for (row_position = 0; row_position < count; ++row_position) {
                int index = next_action + row_position;
                int extra = preferred_actions[index] - 54;
                if (extra > spare) extra = spare;
                action_positions[row_position] = action_controls[index];
                action_widths[index] = 54 + extra;
                spare -= extra;
            }
            place_action_row(layout->control, action_positions, count, 8, y,
                             action_height, action_gap, action_widths, next_action);
            y += action_height;
            next_action += count;
            remaining -= count;
        }
    }

    y += row_gap;
    columns = key_columns(inner_width, key_gap, &key_width);
    if (!columns) {
        memset(layout, 0, sizeof(*layout));
        return 0;
    }
    rows = (13 + columns - 1) / columns;
    for (position = 0; position < 13; ++position) {
        int row = position / columns;
        int column = position % columns;
        set_rect(&layout->control[DISPLAY_CONTROL_KEY_FIRST + position],
                 8 + column * (key_width + key_gap), y + row * (key_height + key_gap),
                 key_width, key_height);
    }
    y += rows * key_height + (rows - 1) * key_gap;
    y += row_gap;
    set_rect(&layout->status_rect, 8, y, inner_width, status_height);
    toolbar_bottom = y + status_height + 2;
    if (toolbar_bottom > height - 32) {
        memset(layout, 0, sizeof(*layout));
        return 0;
    }
    layout->toolbar_height = toolbar_bottom;

    menu_size = width < 360 || height < 260 ? 24 : 32;
    menu_top = height - menu_size;
    set_rect(&layout->menu_rect, width - menu_size, menu_top, menu_size, menu_size);
    if (menu_top < layout->toolbar_height) {
        memset(layout, 0, sizeof(*layout));
        return 0;
    }
    return 1;
}

int display_layout_fit(display_rect source, display_rect viewport, display_rect *output)
{
    uint64_t source_width;
    uint64_t source_height;
    uint64_t viewport_width;
    uint64_t viewport_height;
    uint64_t draw_width;
    uint64_t draw_height;
    int64_t left;
    int64_t top;

    if (!output || !positive_rect(source) || !positive_rect(viewport)) return 0;
    source_width = (uint64_t)(unsigned int)source.width;
    source_height = (uint64_t)(unsigned int)source.height;
    viewport_width = (uint64_t)(unsigned int)viewport.width;
    viewport_height = (uint64_t)(unsigned int)viewport.height;
    if (viewport_width * source_height <= viewport_height * source_width) {
        draw_width = viewport_width;
        draw_height = (viewport_width * source_height) / source_width;
    } else {
        draw_height = viewport_height;
        draw_width = (viewport_height * source_width) / source_height;
    }
    if (!draw_width || !draw_height || draw_width > (uint64_t)INT_MAX || draw_height > (uint64_t)INT_MAX) return 0;
    left = (int64_t)viewport.left + ((int64_t)viewport.width - (int64_t)draw_width) / 2;
    top = (int64_t)viewport.top + ((int64_t)viewport.height - (int64_t)draw_height) / 2;
    if (!int_from_i64(left, &output->left) || !int_from_i64(top, &output->top) ||
        !int_from_i64((int64_t)draw_width, &output->width) ||
        !int_from_i64((int64_t)draw_height, &output->height)) return 0;
    if (rect_right64(*output) > rect_right64(viewport) ||
        rect_bottom64(*output) > rect_bottom64(viewport) ||
        output->left < viewport.left || output->top < viewport.top) return 0;
    return 1;
}

int display_layout_fit_rect(display_rect source, display_rect viewport, display_rect *output)
{
    return display_layout_fit(source, viewport, output);
}

int display_layout_resolve(display_rect source, display_rect viewport,
                           display_scale_mode mode, display_rect *output)
{
    display_rect resolved;
    if (!output || (mode != DISPLAY_SCALE_CONTAIN && mode != DISPLAY_SCALE_STRETCH) ||
        !positive_rect(source) || !positive_rect(viewport) ||
        rect_right64(source) > INT_MAX || rect_bottom64(source) > INT_MAX ||
        rect_right64(viewport) > INT_MAX || rect_bottom64(viewport) > INT_MAX) return 0;
    if (mode == DISPLAY_SCALE_CONTAIN) {
        if (!display_layout_fit(source, viewport, &resolved)) return 0;
    } else {
        resolved = viewport;
    }
    *output = resolved;
    return 1;
}

int display_layout_touch_to_normalized(display_rect source, display_rect viewport,
                                       int x, int y, int *x_units, int *y_units)
{
    display_rect frame;
    int64_t local_x;
    int64_t local_y;

    if (x_units) *x_units = 0;
    if (y_units) *y_units = 0;
    if (!x_units || !y_units || !display_layout_fit(source, viewport, &frame)) return 0;
    if ((int64_t)x < frame.left || (int64_t)y < frame.top ||
        (int64_t)x >= rect_right64(frame) || (int64_t)y >= rect_bottom64(frame)) return 0;
    local_x = (int64_t)x - frame.left;
    local_y = (int64_t)y - frame.top;
    *x_units = (int)(local_x * DISPLAY_LAYOUT_COORD_SCALE / frame.width);
    *y_units = (int)(local_y * DISPLAY_LAYOUT_COORD_SCALE / frame.height);
    return 1;
}

int display_layout_touch_rect(display_rect frame, int x, int y,
                              int *x_units, int *y_units)
{
    return display_layout_touch_to_normalized(frame, frame, x, y, x_units, y_units);
}

unsigned display_auto_image_edge(int width, int height)
{
    uint64_t edge;
    uint64_t scaled;
    if (width <= 0 || height <= 0) return 960;
    edge = (uint64_t)(unsigned int)(width > height ? width : height);
    scaled = (edge * 6 + 4) / 5;
    if (scaled <= 960) return 960;
    if (scaled <= 1280) return 1280;
    return 1600;
}
