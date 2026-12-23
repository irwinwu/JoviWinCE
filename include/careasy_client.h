#ifndef CAREASY_CLIENT_H
#define CAREASY_CLIENT_H

#include <stddef.h>
#include <stdint.h>

#define CM_JSON_CAPACITY 65536
#define CM_FRAME_LIMIT 1048576
#define CM_COORD_SCALE 1000000
#define CM_TOKEN_CAPACITY 1024
#define CM_PRESENTED_HISTORY 32
#define CAREASY_API_PREFIX "/careasy/"

typedef struct {
    const char *method;
    const char *path;
    const char *bearer;
    const char *json;
} cm_http_request;

typedef struct {
    int status;
    size_t length;
} cm_http_response;

typedef int (*cm_http_fn)(void *context, const cm_http_request *request,
                          unsigned char *body, size_t capacity,
                          cm_http_response *response);

typedef enum {
    CM_DISCONNECTED,
    CM_WAITING,
    CM_READY,
    CM_BLOCKED,
    CM_ERROR
} cm_state;

typedef enum {
    CM_TOUCH_DOWN,
    CM_TOUCH_MOVE,
    CM_TOUCH_UP,
    CM_TOUCH_CANCEL
} cm_touch_action;

enum {
    CM_OK = 0,
    CM_FRAME_AVAILABLE = 1,
    CM_NO_CHANGE = 2,
    CM_NETWORK_ERROR = -1,
    CM_ACCESS_DENIED = -2,
    CM_PROTOCOL_ERROR = -3,
    CM_INVALID_ARGUMENT = -4,
    CM_STALE_INPUT = -5
};

typedef struct {
    const unsigned char *jpeg;
    size_t length;
    uint64_t id;
    uint64_t generation;
    int64_t epoch;
} cm_frame;

typedef struct {
    cm_http_fn request;
    void *http_context;
    unsigned char *frame_buffer;
    size_t frame_capacity;
    cm_frame frame;
    cm_state state;
    char message[160];
    int last_http_status;
    int width;
    int height;
    unsigned image_edge;
    int visible;
    int image_open;
    int source_fresh;
    int finger_down;
    int connected;
    int run_known;
    int epoch_known;
    int tick_valid;
    int64_t run;
    int64_t epoch;
    int64_t tick;
    uint64_t generation;
    uint64_t frame_counter;
    uint64_t generation_first_frame;
    uint64_t presented_frame;
    uint64_t presented_at_ms;
    uint64_t presented_ids[CM_PRESENTED_HISTORY];
    uint64_t presented_times[CM_PRESENTED_HISTORY];
    unsigned presented_count;
    unsigned presented_next;
    uint64_t next_state_ms;
    uint64_t next_frame_ms;
    uint64_t touch_sequence;
    unsigned retry_delay_ms;
    int reconnect_pending;
    int resuming;
    unsigned reconnect_delay_ms;
    unsigned reconnect_conflicts;
    uint64_t reconnect_at_ms;
    char client_id[65];
    char view_id[65];
    char token[CM_TOKEN_CAPACITY];
    unsigned char json_buffer[CM_JSON_CAPACITY];
} cm_client;

int cm_client_init(cm_client *client, cm_http_fn request, void *context,
                   const char *client_id, unsigned char *frame_buffer,
                   size_t frame_capacity);
int cm_client_connect(cm_client *client, uint64_t now_ms);
int cm_client_start(cm_client *client, uint64_t now_ms);
int cm_client_step(cm_client *client, uint64_t now_ms);
int cm_client_presented(cm_client *client, uint64_t generation,
                        uint64_t frame_id, uint64_t now_ms);
int cm_client_touch(cm_client *client, cm_touch_action action,
                    int x_units, int y_units, uint64_t generation,
                    uint64_t frame_id, uint64_t now_ms);
int cm_client_set_visible(cm_client *client, int visible, uint64_t now_ms);
int cm_client_set_image_edge(cm_client *client, unsigned edge);
int cm_client_disconnect(cm_client *client);
void cm_client_clear(cm_client *client);

#endif
