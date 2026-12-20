#ifndef DISPLAY_LAYOUT_H
#define DISPLAY_LAYOUT_H

#include <stdint.h>

#define DISPLAY_LAYOUT_CONTROL_COUNT 21
#define DISPLAY_LAYOUT_COORD_SCALE 1000000
#define DISPLAY_LAYOUT_MIN_WIDTH 320
#define DISPLAY_LAYOUT_PORTRAIT_MIN_WIDTH 240
#define DISPLAY_LAYOUT_MIN_HEIGHT 240
#define DISPLAY_LAYOUT_MAX_WIDTH 1920
#define DISPLAY_LAYOUT_MAX_HEIGHT 1200
#define DISPLAY_LAYOUT_MAX_PIXELS 2304000ULL

typedef struct {
    int left;
    int top;
    int width;
    int height;
} display_rect;

typedef enum {
    DISPLAY_SCALE_CONTAIN = 0,
    DISPLAY_SCALE_STRETCH = 1
} display_scale_mode;

enum {
    DISPLAY_CONTROL_ADDRESS = 0,
    DISPLAY_CONTROL_CONNECT,
    DISPLAY_CONTROL_START,
    DISPLAY_CONTROL_DISCONNECT,
    DISPLAY_CONTROL_PROBE,
    DISPLAY_CONTROL_FULLSCREEN,
    DISPLAY_CONTROL_EXIT,
    DISPLAY_CONTROL_KEY_1,
    DISPLAY_CONTROL_KEY_2,
    DISPLAY_CONTROL_KEY_3,
    DISPLAY_CONTROL_KEY_4,
    DISPLAY_CONTROL_KEY_5,
    DISPLAY_CONTROL_KEY_6,
    DISPLAY_CONTROL_KEY_7,
    DISPLAY_CONTROL_KEY_8,
    DISPLAY_CONTROL_KEY_9,
    DISPLAY_CONTROL_KEY_0,
    DISPLAY_CONTROL_KEY_DOT,
    DISPLAY_CONTROL_KEY_COLON,
    DISPLAY_CONTROL_KEY_BACKSPACE,
    DISPLAY_CONTROL_SCALE = 20,
    DISPLAY_CONTROL_KEY_FIRST = DISPLAY_CONTROL_KEY_1
};

#define DISPLAY_LAYOUT_CONTROL_ADDRESS DISPLAY_CONTROL_ADDRESS
#define DISPLAY_LAYOUT_CONTROL_CONNECT DISPLAY_CONTROL_CONNECT
#define DISPLAY_LAYOUT_CONTROL_START DISPLAY_CONTROL_START
#define DISPLAY_LAYOUT_CONTROL_DISCONNECT DISPLAY_CONTROL_DISCONNECT
#define DISPLAY_LAYOUT_CONTROL_PROBE DISPLAY_CONTROL_PROBE
#define DISPLAY_LAYOUT_CONTROL_FULLSCREEN DISPLAY_CONTROL_FULLSCREEN
#define DISPLAY_LAYOUT_CONTROL_EXIT DISPLAY_CONTROL_EXIT
#define DISPLAY_LAYOUT_CONTROL_SCALE DISPLAY_CONTROL_SCALE
#define DISPLAY_LAYOUT_CONTROL_KEY_FIRST DISPLAY_CONTROL_KEY_FIRST
#define DISPLAY_LAYOUT_CONTROL_KEY_BACKSPACE DISPLAY_CONTROL_KEY_BACKSPACE

typedef struct {
    int screen_width;
    int screen_height;
    int pixel_stride;
    int toolbar_height;
    int font_height;
    int valid;
    display_rect status_rect;
    display_rect menu_rect;
    display_rect control[DISPLAY_LAYOUT_CONTROL_COUNT];
} display_layout;

int display_layout_valid_size(int width, int height);
int display_layout_compute(int width, int height, display_layout *layout);
int display_layout_fit(display_rect source, display_rect viewport, display_rect *output);
int display_layout_fit_rect(display_rect source, display_rect viewport, display_rect *output);
int display_layout_resolve(display_rect source, display_rect viewport,
                           display_scale_mode mode, display_rect *output);
int display_layout_touch_to_normalized(display_rect source, display_rect viewport,
                                       int x, int y, int *x_units, int *y_units);
int display_layout_touch_rect(display_rect frame, int x, int y,
                              int *x_units, int *y_units);
unsigned display_auto_image_edge(int width, int height);

#endif
