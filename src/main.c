#include <windows.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#include <stdarg.h>
#include "carmode_client.h"
#include "carmode_address.h"
#include "wince_http.h"
#include "network_probe.h"
#include "wince_wifi.h"
#include "ce_jpeg.h"
#include "image_scale.h"
#include "display_layout.h"

#ifdef _WIN32_WCE
extern int _vsnprintf(char *buffer, size_t capacity, const char *format, va_list arguments);
#endif

#define EVENT_CAPACITY 32
#define MAX_SOURCE_EDGE 1600
#define MAX_SOURCE_PIXELS (MAX_SOURCE_EDGE * MAX_SOURCE_EDGE)
#define MESSAGE_FRAME (WM_APP + 1)
#define MESSAGE_STATUS (WM_APP + 2)
#define MESSAGE_FINISHED (WM_APP + 3)
#define CONTROL_ADDRESS 101
#define CONTROL_CONNECT 102
#define CONTROL_START 103
#define CONTROL_DISCONNECT 104
#define CONTROL_PROBE 105
#define CONTROL_FULLSCREEN 106
#define CONTROL_EXIT 107
#define CONTROL_SCALE 109
#define CONTROL_KEY_FIRST 120
#define MAX_RENDER_LOG_BYTES 131072
#define RENDER_LOG_SAMPLE_MS 2000

typedef enum {
    EVENT_CONNECT, EVENT_START, EVENT_DISCONNECT, EVENT_TOUCH, EVENT_VISIBLE, EVENT_PROBE
} event_kind;

typedef struct {
    event_kind kind;
    cm_touch_action action;
    int x_units;
    int y_units;
    uint64_t generation;
    uint64_t frame_id;
    unsigned connection_serial;
    char host[32];
} input_event;

typedef struct {
    HWND window;
    HWND address;
    HWND controls[24];
    unsigned control_count;
    HWND scale_button;
    HFONT font;
    HDC memory_dc;
    HBITMAP bitmap;
    HGDIOBJ original_bitmap;
    uint16_t *pixels;
    int width;
    int height;
    display_layout layout;
    unsigned image_edge;
    display_scale_mode scale_mode;
    unsigned view_serial;
    int toolbar;
    int closing;
    int display_changed;
    int visible;
    int finger_down;
    int corner_pressed;
    DWORD last_move;
    RECT frame_rect;
    RECT shown_rect;
    uint64_t frame_generation;
    uint64_t frame_id;
    uint64_t shown_generation;
    uint64_t shown_id;
    DWORD shown_tick;
    int has_frame;
    int presentation_pending;
    uint64_t presentation_generation;
    uint64_t presentation_id;
    DWORD presentation_tick;
    int ready_status_shown;
    unsigned connection_serial;
    unsigned frame_connection_serial;
    int auto_fullscreen_pending;
    WCHAR status[256];
    WCHAR directory[MAX_PATH];
    HANDLE render_log;
    DWORD render_log_bytes;
    WCHAR render_log_path[MAX_PATH];
    CRITICAL_SECTION render_log_lock;
    DWORD last_render_frame_tick;
    CRITICAL_SECTION lock;
    input_event events[EVENT_CAPACITY];
    unsigned event_count;
    int cancel_requested;
    HANDLE wake;
    HANDLE stop;
    HANDLE worker;
} receiver_app;

static receiver_app app;
static const WCHAR *key_labels[] = {L"1", L"2", L"3", L"4", L"5", L"6", L"7", L"8", L"9", L"0", L".", L":", L"退格"};

static void status_wide(const WCHAR *message)
{
    EnterCriticalSection(&app.lock);
    lstrcpynW(app.status, message, 256);
    LeaveCriticalSection(&app.lock);
    PostMessageW(app.window, MESSAGE_STATUS, 0, 0);
}

static void status_text(const char *message)
{
    WCHAR wide[256];
    if (!MultiByteToWideChar(CP_UTF8, 0, message, -1, wide, 256)) {
        lstrcpynW(wide, L"连接状态已更新，请检查手机。", 256);
    }
    status_wide(wide);
}

static int make_path(WCHAR *output, const WCHAR *name)
{
    if (lstrlenW(app.directory) + lstrlenW(name) >= MAX_PATH) return 0;
    lstrcpyW(output, app.directory);
    lstrcatW(output, name);
    return 1;
}

static void render_log_line(const char *line)
{
    DWORD written = 0;
    size_t length;
    if (!line) return;
    length = strlen(line);
    if (!length || length > MAX_RENDER_LOG_BYTES) return;
    EnterCriticalSection(&app.render_log_lock);
    if (app.render_log != INVALID_HANDLE_VALUE && app.render_log &&
        app.render_log_bytes <= MAX_RENDER_LOG_BYTES &&
        length <= MAX_RENDER_LOG_BYTES - app.render_log_bytes &&
        WriteFile(app.render_log, line, (DWORD)length, &written, NULL)) {
        app.render_log_bytes += written;
    } else if (app.render_log != INVALID_HANDLE_VALUE && app.render_log) {
        CloseHandle(app.render_log);
        app.render_log = INVALID_HANDLE_VALUE;
    }
    LeaveCriticalSection(&app.render_log_lock);
}

static void render_logf(const char *format, ...)
{
    char line[512];
    va_list arguments;
    int length;
    va_start(arguments, format);
    length = _vsnprintf(line, sizeof(line), format, arguments);
    va_end(arguments);
    if (length > 0 && length < (int)sizeof(line)) render_log_line(line);
}

static void render_log_open(void)
{
    if (!make_path(app.render_log_path, L"render.log")) return;
    app.render_log = CreateFileW(app.render_log_path, GENERIC_WRITE, FILE_SHARE_READ, NULL,
                                 CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    app.render_log_bytes = 0;
}

static void render_log_close(void)
{
    EnterCriticalSection(&app.render_log_lock);
    if (app.render_log != INVALID_HANDLE_VALUE && app.render_log) CloseHandle(app.render_log);
    app.render_log = INVALID_HANDLE_VALUE;
    LeaveCriticalSection(&app.render_log_lock);
}

static int render_log_frame_due(DWORD tick)
{
    int due = 0;
    EnterCriticalSection(&app.render_log_lock);
    if (app.render_log != INVALID_HANDLE_VALUE && app.render_log &&
        (!app.last_render_frame_tick ||
         (DWORD)(tick - app.last_render_frame_tick) >= RENDER_LOG_SAMPLE_MS)) {
        app.last_render_frame_tick = tick;
        due = 1;
    }
    LeaveCriticalSection(&app.render_log_lock);
    return due;
}

static unsigned load_image_edge(int width, int height)
{
    char input[32];
    char *begin;
    char *end;
    unsigned long value;
    DWORD received = 0;
    HANDLE file;
    WCHAR path[MAX_PATH];
    if (!make_path(path, L"image-edge.txt")) return display_auto_image_edge(width, height);
    file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (file == INVALID_HANDLE_VALUE) return display_auto_image_edge(width, height);
    if (!ReadFile(file, input, sizeof(input) - 1, &received, NULL)) received = 0;
    CloseHandle(file);
    input[received] = 0;
    begin = input;
    while (*begin == ' ' || *begin == '\t' || *begin == '\r' || *begin == '\n') ++begin;
    end = input + received;
    while (end > begin && (end[-1] == ' ' || end[-1] == '\t' || end[-1] == '\r' || end[-1] == '\n')) --end;
    if (end - begin == 4 &&
        (begin[0] == 'a' || begin[0] == 'A') &&
        (begin[1] == 'u' || begin[1] == 'U') &&
        (begin[2] == 't' || begin[2] == 'T') &&
        (begin[3] == 'o' || begin[3] == 'O')) return display_auto_image_edge(width, height);
    *end = 0;
    value = strtoul(begin, &end, 10);
    while (*end == ' ' || *end == '\t' || *end == '\r' || *end == '\n') ++end;
    if (*begin && !*end && (value == 800 || value == 960 || value == 1280 || value == 1600)) {
        return (unsigned)value;
    }
    return display_auto_image_edge(width, height);
}

static int save_bytes(const WCHAR *name, const char *data, DWORD length)
{
    WCHAR path[MAX_PATH];
    HANDLE file;
    DWORD written = 0;
    int result;
    if (!make_path(path, name)) return 0;
    file = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return 0;
    result = WriteFile(file, data, length, &written, NULL) && written == length;
    CloseHandle(file);
    return result;
}

static void load_address(void)
{
    WCHAR path[MAX_PATH];
    WCHAR wide[CM_ADDRESS_INPUT_CAPACITY];
    char input[CM_ADDRESS_INPUT_CAPACITY];
    cm_address address;
    DWORD received = 0;
    HANDLE file;
    unsigned position;
    SetWindowTextW(app.address, L"10.244.244.149:8787");
    if (!make_path(path, L"phone-ip.txt")) return;
    file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (file == INVALID_HANDLE_VALUE) return;
    if (!ReadFile(file, input, sizeof(input) - 1, &received, NULL)) received = 0;
    CloseHandle(file);
    input[received] = 0;
    if (!cm_address_parse(input, &address)) return;
    for (position = 0; position <= strlen(address.text); ++position) wide[position] = (unsigned char)address.text[position];
    SetWindowTextW(app.address, wide);
}

static int queue_event(const input_event *event)
{
    int accepted = 0;
    EnterCriticalSection(&app.lock);
    if (event->kind == EVENT_TOUCH && event->action == CM_TOUCH_MOVE && app.event_count &&
        app.events[app.event_count - 1].kind == EVENT_TOUCH &&
        app.events[app.event_count - 1].action == CM_TOUCH_MOVE) {
        app.events[app.event_count - 1] = *event;
        accepted = 1;
    } else if (app.event_count < EVENT_CAPACITY -
               ((event->kind == EVENT_TOUCH && (event->action == CM_TOUCH_MOVE || event->action == CM_TOUCH_DOWN)) ? 2 : 0)) {
        app.events[app.event_count++] = *event;
        if (event->kind == EVENT_CONNECT || event->kind == EVENT_DISCONNECT) {
            if (event->kind == EVENT_CONNECT) {
                app.connection_serial = event->connection_serial;
                app.auto_fullscreen_pending = 1;
            } else {
                ++app.connection_serial;
                app.auto_fullscreen_pending = 0;
            }
            app.has_frame = 0;
            app.shown_id = 0;
            app.presentation_pending = 0;
            app.ready_status_shown = 0;
        }
        accepted = 1;
    } else if (event->kind == EVENT_TOUCH) {
        app.cancel_requested = 1;
    }
    LeaveCriticalSection(&app.lock);
    SetEvent(app.wake);
    return accepted;
}

static int pop_event(input_event *event)
{
    int available = 0;
    EnterCriticalSection(&app.lock);
    if (app.event_count) {
        *event = app.events[0];
        --app.event_count;
        if (app.event_count) memmove(app.events, app.events + 1, app.event_count * sizeof(*event));
        available = 1;
    }
    LeaveCriticalSection(&app.lock);
    return available;
}

static void clear_frame(const char *reason)
{
    EnterCriticalSection(&app.lock);
    app.has_frame = 0;
    app.shown_id = 0;
    app.presentation_pending = 0;
    app.ready_status_shown = 0;
    LeaveCriticalSection(&app.lock);
    render_logf("clear reason=%s tick=%lu\r\n", reason ? reason : "unspecified",
                (unsigned long)GetTickCount());
    PostMessageW(app.window, MESSAGE_FRAME, 0, 0);
}

static int jpeg_dimensions(const unsigned char *bytes, size_t length, int *width, int *height)
{
    size_t position = 2;
    if (length < 4 || bytes[0] != 255 || bytes[1] != 216) return 0;
    while (position + 4 <= length) {
        unsigned marker;
        unsigned segment;
        if (bytes[position++] != 255) return 0;
        while (position < length && bytes[position] == 255) ++position;
        if (position >= length) return 0;
        marker = bytes[position++];
        if (marker == 217 || marker == 218) return 0;
        if (marker == 1 || (marker >= 208 && marker <= 215)) continue;
        if (position + 2 > length) return 0;
        segment = ((unsigned)bytes[position] << 8) | bytes[position + 1];
        if (segment < 2 || segment > length - position) return 0;
        if (marker == 192) {
            if (segment < 8 || bytes[position + 2] != 8) return 0;
            *height = ((int)bytes[position + 3] << 8) | bytes[position + 4];
            *width = ((int)bytes[position + 5] << 8) | bytes[position + 6];
            return *width > 0 && *height > 0 && *width <= MAX_SOURCE_EDGE && *height <= MAX_SOURCE_EDGE;
        }
        if (marker >= 193 && marker <= 207 && marker != 196 && marker != 200 && marker != 204) return 0;
        position += segment;
    }
    return 0;
}

static int publish_frame(const cm_frame *frame, unsigned connection_serial, uint16_t *source, uint16_t *scaled, DWORD receive_started_tick)
{
    display_rect image;
    display_rect viewport;
    int source_width;
    int source_height;
    int decoded_width = 0;
    int decoded_height = 0;
    int toolbar_mode;
    display_scale_mode scale_mode;
    unsigned view_serial;
    int notify_ready = 0;
    DWORD decode_started_tick = GetTickCount();
    DWORD decode_finished_tick;
    DWORD scale_started_tick;
    DWORD scale_finished_tick;
    DWORD publish_tick;
    if (!jpeg_dimensions(frame->jpeg, frame->length, &source_width, &source_height)) {
        render_logf("frame_error id=%lu reason=jpeg_dimensions receive_ms=%lu\r\n",
                    (unsigned long)frame->id,
                    (unsigned long)(decode_started_tick - receive_started_tick));
        status_wide(L"画面格式或尺寸不支持：需要长边不超过1600的普通JPEG。");
        return 0;
    }
    if (ce_jpeg_decode_rgb565(frame->jpeg, (uint32_t)frame->length, source,
                             source_width, source_width, source_height,
                             &decoded_width, &decoded_height) != 0 ||
        decoded_width != source_width || decoded_height != source_height) {
        decode_finished_tick = GetTickCount();
        render_logf("frame_error id=%lu reason=jpeg_decode source=%dx%d receive_ms=%lu decode_ms=%lu\r\n",
                    (unsigned long)frame->id, source_width, source_height,
                    (unsigned long)(decode_started_tick - receive_started_tick),
                    (unsigned long)(decode_finished_tick - decode_started_tick));
        status_wide(L"JPEG画面解码失败，尚未向手机确认显示。");
        return 0;
    }
    decode_finished_tick = GetTickCount();
    EnterCriticalSection(&app.lock);
    toolbar_mode = app.toolbar;
    scale_mode = toolbar_mode ? DISPLAY_SCALE_CONTAIN : app.scale_mode;
    view_serial = app.view_serial;
    LeaveCriticalSection(&app.lock);
    viewport.left = 0;
    viewport.top = toolbar_mode ? app.layout.toolbar_height : 0;
    viewport.width = app.width;
    viewport.height = app.height - viewport.top;
    image.left = 0;
    image.top = 0;
    image.width = source_width;
    image.height = source_height;
    if (!display_layout_resolve(image, viewport, scale_mode, &image)) {
        render_logf("frame_error id=%lu reason=target_rect source=%dx%d viewport=%dx%d\r\n",
                    (unsigned long)frame->id, source_width, source_height,
                    viewport.width, viewport.height);
        return 0;
    }
    memset(scaled, 0, (size_t)app.layout.pixel_stride * app.height * sizeof(*scaled));
    scale_started_tick = GetTickCount();
    image_scale_rgb565(source, source_width, source_height,
                       scaled + (size_t)image.top * (size_t)app.layout.pixel_stride + (size_t)image.left,
                       app.layout.pixel_stride, image.width, image.height);
    scale_finished_tick = GetTickCount();
    EnterCriticalSection(&app.lock);
    if (app.display_changed || app.view_serial != view_serial || app.connection_serial != connection_serial) {
        LeaveCriticalSection(&app.lock);
        render_logf("frame_error id=%lu reason=view_changed source=%dx%d receive_ms=%lu decode_ms=%lu scale_ms=%lu\r\n",
                    (unsigned long)frame->id, source_width, source_height,
                    (unsigned long)(decode_started_tick - receive_started_tick),
                    (unsigned long)(decode_finished_tick - decode_started_tick),
                    (unsigned long)(scale_finished_tick - scale_started_tick));
        return 0;
    }
    memcpy(app.pixels, scaled, (size_t)app.layout.pixel_stride * app.height * sizeof(*scaled));
    app.frame_rect.left = image.left;
    app.frame_rect.top = image.top;
    app.frame_rect.right = image.left + image.width;
    app.frame_rect.bottom = image.top + image.height;
    app.frame_generation = frame->generation;
    app.frame_id = frame->id;
    app.frame_connection_serial = connection_serial;
    app.has_frame = 1;
    if (!app.ready_status_shown) {
        app.ready_status_shown = 1;
        notify_ready = 1;
    }
    LeaveCriticalSection(&app.lock);
    publish_tick = GetTickCount();
    if (render_log_frame_due(publish_tick)) {
        render_logf("frame id=%lu generation=%lu source=%dx%d target=%d,%d,%d,%d toolbar=%d mode=%s view=%u receive_ms=%lu decode_ms=%lu scale_ms=%lu total_ms=%lu\r\n",
                    (unsigned long)frame->id, (unsigned long)frame->generation,
                    source_width, source_height, image.left, image.top, image.width, image.height, toolbar_mode,
                    scale_mode == DISPLAY_SCALE_STRETCH ? "stretch" : "contain", view_serial,
                    (unsigned long)(decode_started_tick - receive_started_tick),
                    (unsigned long)(decode_finished_tick - decode_started_tick),
                    (unsigned long)(scale_finished_tick - scale_started_tick),
                    (unsigned long)(publish_tick - receive_started_tick));
    }
    if (notify_ready) status_wide(L"已接入CarMode，正在接收原厂车联画面。");
    PostMessageW(app.window, MESSAGE_FRAME, 0, 0);
    return 1;
}

static void export_probe(void)
{
    char *report = (char *)calloc(32768, 1);
    WCHAR filename[80];
    WCHAR message[256];
    if (!report) {
        status_wide(L"内存不足，无法生成网络诊断。");
        return;
    }
    network_probe_report(report, 32768);
    report[32767] = 0;
    wsprintfW(filename, L"network-%08lu.txt", GetTickCount());
    if (save_bytes(filename, report, (DWORD)strlen(report))) {
        wsprintfW(message, L"只读网络诊断已保存到程序目录：%s", filename);
        status_wide(message);
    } else {
        status_wide(L"无法保存网络诊断，请确认程序目录可写。");
    }
    free(report);
}

static void sync_client_message(cm_client *client, wince_http *http, int result)
{
    WCHAR message[256];
    if (client->reconnect_pending || client->resuming) status_wide(L"手机会话中断，正在自动重新连接CarMode并恢复投屏。");
    else if (result == CM_NETWORK_ERROR && *wince_http_error(http)) status_text(wince_http_error(http));
    else if (client->last_http_status == 401 || client->last_http_status == 403) status_wide(L"手机已结束或拒绝接入，请检查CarMode后重新连接。");
    else if (client->last_http_status == 409 || client->last_http_status == 423) status_wide(L"已有其他接收端，请先在手机正常断开其他接收端。");
    else if (result == CM_PROTOCOL_ERROR && client->last_http_status >= 400) {
        wsprintfW(message, L"手机拒绝请求（HTTP %d），请保留connection.log供分析。", client->last_http_status);
        status_wide(message);
    }
    else if (result == CM_PROTOCOL_ERROR) status_wide(L"手机响应内容不兼容，请保留connection.log供分析。");
    else if (client->state == CM_READY) status_wide(L"已接入CarMode，正在接收原厂车联画面。");
    else if (client->state == CM_WAITING) status_wide(L"已接入手机；请点开始投屏，并在手机完成原厂确认。");
    else if (client->state == CM_BLOCKED) status_wide(L"手机接收会话已改变，请检查CarMode后重新连接。");
    else if (client->state == CM_ERROR) status_wide(L"手机兼容画面尚不可用，请检查CarMode并保留连接日志。");
    else if (*client->message) status_text(client->message);
    if (!client->connected || client->state != CM_READY || !client->source_fresh) clear_frame("client_not_ready");
}

static DWORD WINAPI receiver_worker(LPVOID unused)
{
    cm_client *client = (cm_client *)calloc(1, sizeof(*client));
    unsigned char *jpeg = (unsigned char *)malloc(CM_FRAME_LIMIT);
    uint16_t *source = (uint16_t *)malloc(MAX_SOURCE_PIXELS * sizeof(uint16_t));
    uint16_t *scaled = (uint16_t *)malloc((size_t)app.layout.pixel_stride * app.height * sizeof(uint16_t));
    wince_http *http = NULL;
    DWORD previous_tick = GetTickCount();
    uint64_t now_ms = previous_tick;
    unsigned connections = 0;
    unsigned connection_serial = 0;
    input_event event;
    HANDLE waits[2];
    (void)unused;
    waits[0] = app.stop;
    waits[1] = app.wake;
    if (!client || !jpeg || !source || !scaled) {
        status_wide(L"内存不足，接收器无法启动。");
        goto finish;
    }
    while (WaitForSingleObject(app.stop, 0) != WAIT_OBJECT_0) {
        DWORD tick = GetTickCount();
        uint64_t presented_generation = 0;
        uint64_t presented_id = 0;
        DWORD presented_tick = 0;
        int cancelled = 0;
        int presented_result;
        int result;
        now_ms += (DWORD)(tick - previous_tick);
        previous_tick = tick;
        EnterCriticalSection(&app.lock);
        if (app.presentation_pending) {
            presented_generation = app.presentation_generation;
            presented_id = app.presentation_id;
            presented_tick = app.presentation_tick;
            app.presentation_pending = 0;
        }
        cancelled = app.cancel_requested;
        app.cancel_requested = 0;
        LeaveCriticalSection(&app.lock);
        if (client->connected && presented_id) {
            DWORD confirm_tick = GetTickCount();
            DWORD age;
            now_ms += (DWORD)(confirm_tick - tick);
            tick = confirm_tick;
            previous_tick = confirm_tick;
            age = (DWORD)(tick - presented_tick);
            presented_result = cm_client_presented(client, presented_generation, presented_id,
                                                   now_ms >= age ? now_ms - age : 0);
            if (presented_result != CM_OK) {
                render_logf("presentation_error frame=%lu generation=%lu result=%d client_generation=%lu tick=%lu\r\n",
                            (unsigned long)presented_id, (unsigned long)presented_generation,
                            presented_result, (unsigned long)client->generation,
                            (unsigned long)tick);
            }
        }
        if (client->connected && cancelled) {
            cm_client_touch(client, CM_TOUCH_CANCEL, 0, 0, client->generation, client->presented_frame, now_ms);
        }
        while (pop_event(&event)) {
            if (WaitForSingleObject(app.stop, 0) == WAIT_OBJECT_0) break;
            if (event.kind == EVENT_PROBE) {
                export_probe();
            } else if (event.kind == EVENT_CONNECT) {
                char identifier[65];
                WCHAR log_path[MAX_PATH];
                DWORD wifi_error = ERROR_SUCCESS;
                int wifi_result;
                connection_serial = event.connection_serial;
                if (client->connected) cm_client_disconnect(client);
                cm_client_clear(client);
                wince_http_close(http);
                status_wide(L"正在等待车机已保存的手机热点联网...");
                wifi_result = wince_wifi_prepare(app.stop, event.host, 15000, &wifi_error);
                if (wifi_result != WINCE_WIFI_READY) {
                    if (wifi_result == WINCE_WIFI_CANCELLED) continue;
                    status_wide(L"车机暂未连上手机热点；请确认热点已开启，必要时用365car联网，并检查wifi.log和网络诊断。");
                    export_probe();
                    continue;
                }
                http = wince_http_open(event.host, 8787);
                if (http && make_path(log_path, L"connection.log")) wince_http_set_log(http, log_path);
                clear_frame("connect");
                if (!http || *wince_http_error(http)) {
                    status_text(wince_http_error(http));
                    continue;
                }
                sprintf(identifier, "%08lx%08lx%08lx%08x", (unsigned long)GetTickCount(),
                        (unsigned long)GetCurrentProcessId(), (unsigned long)GetCurrentThreadId(), ++connections);
                cm_client_init(client, wince_http_request, http, identifier, jpeg, CM_FRAME_LIMIT);
                cm_client_set_image_edge(client, app.image_edge);
                result = cm_client_connect(client, now_ms);
                sync_client_message(client, http, result);
            } else if (event.kind == EVENT_DISCONNECT) {
                cm_client_disconnect(client);
                clear_frame("disconnect");
                status_wide(L"已断开车端接收。手机原厂会话由手机控制。");
            } else if (event.kind == EVENT_START && client->connected) {
                result = cm_client_start(client, now_ms);
                sync_client_message(client, http, result);
            } else if (event.kind == EVENT_VISIBLE && client->connected) {
                cm_client_set_visible(client, event.x_units, now_ms);
                if (!event.x_units) clear_frame("hidden");
            } else if (event.kind == EVENT_TOUCH && client->connected) {
                result = cm_client_touch(client, event.action, event.x_units, event.y_units,
                                         event.generation, event.frame_id, now_ms);
                if (result < 0 && result != CM_STALE_INPUT) sync_client_message(client, http, result);
            }
        }
        if (WaitForSingleObject(app.stop, 0) == WAIT_OBJECT_0) break;
        if ((client->connected || client->reconnect_pending) && client->state != CM_BLOCKED && client->state != CM_ERROR) {
            DWORD frame_started_tick = GetTickCount();
            int generation_changed = 0;
            now_ms += (DWORD)(frame_started_tick - previous_tick);
            previous_tick = frame_started_tick;
            result = cm_client_step(client, now_ms);
            if (result == CM_FRAME_AVAILABLE) publish_frame(&client->frame, connection_serial, source, scaled, frame_started_tick);
            else if (result != CM_NO_CHANGE) sync_client_message(client, http, result);
            EnterCriticalSection(&app.lock);
            if (app.has_frame && app.frame_generation != client->generation) {
                app.has_frame = 0;
                app.shown_id = 0;
                app.presentation_pending = 0;
                app.ready_status_shown = 0;
                generation_changed = 1;
                PostMessageW(app.window, MESSAGE_FRAME, 0, 0);
            }
            LeaveCriticalSection(&app.lock);
            if (generation_changed) {
                render_logf("clear reason=generation_changed tick=%lu\r\n",
                            (unsigned long)GetTickCount());
            }
        }
        WaitForMultipleObjects(2, waits, FALSE, client->connected ? 20 : 250);
    }
finish:
    if (client) {
        if (client->connected) cm_client_disconnect(client);
        cm_client_clear(client);
    }
    wince_http_close(http);
    free(scaled);
    free(source);
    free(jpeg);
    free(client);
    PostMessageW(app.window, MESSAGE_FINISHED, 0, 0);
    return 0;
}

static void cancel_gesture(void)
{
    unsigned read_position;
    unsigned write_position = 0;
    if (!app.finger_down) return;
    app.finger_down = 0;
    EnterCriticalSection(&app.lock);
    app.cancel_requested = 1;
    for (read_position = 0; read_position < app.event_count; ++read_position) {
        if (app.events[read_position].kind == EVENT_TOUCH) continue;
        if (write_position != read_position) app.events[write_position] = app.events[read_position];
        ++write_position;
    }
    app.event_count = write_position;
    LeaveCriticalSection(&app.lock);
    SetEvent(app.wake);
    if (GetCapture() == app.window) ReleaseCapture();
}

static void cancel_corner(void)
{
    if (!app.corner_pressed) return;
    app.corner_pressed = 0;
    if (GetCapture() == app.window) ReleaseCapture();
}

static int enqueue_touch(cm_touch_action action, int point_x, int point_y)
{
    input_event event;
    RECT bounds;
    display_rect image;
    int valid;
    memset(&event, 0, sizeof(event));
    event.kind = EVENT_TOUCH;
    event.action = action;
    EnterCriticalSection(&app.lock);
    bounds = app.shown_rect;
    valid = !app.display_changed && app.has_frame && app.shown_id && app.visible &&
            app.shown_generation == app.frame_generation &&
            (DWORD)(GetTickCount() - app.shown_tick) < 2500;
    event.generation = app.shown_generation;
    event.frame_id = app.shown_id;
    LeaveCriticalSection(&app.lock);
    if (!valid) return 0;
    image.left = bounds.left;
    image.top = bounds.top;
    image.width = bounds.right - bounds.left;
    image.height = bounds.bottom - bounds.top;
    if (!display_layout_touch_rect(image, point_x, point_y, &event.x_units, &event.y_units)) return 0;
    return queue_event(&event);
}

static void toggle_toolbar(int visible)
{
    unsigned position;
    int had_frame;
    cancel_corner();
    cancel_gesture();
    EnterCriticalSection(&app.lock);
    app.toolbar = visible;
    ++app.view_serial;
    had_frame = app.has_frame;
    app.has_frame = 0;
    app.shown_id = 0;
    app.presentation_pending = 0;
    app.ready_status_shown = 0;
    LeaveCriticalSection(&app.lock);
    if (had_frame) {
        render_logf("clear reason=toolbar_toggle toolbar=%d tick=%lu\r\n",
                    visible, (unsigned long)GetTickCount());
    }
    for (position = 0; position < app.control_count; ++position) {
        ShowWindow(app.controls[position], visible ? SW_SHOW : SW_HIDE);
    }
    InvalidateRect(app.window, NULL, TRUE);
}

static void enter_fullscreen_when_ready(void)
{
    int enter_fullscreen;
    EnterCriticalSection(&app.lock);
    enter_fullscreen = app.auto_fullscreen_pending && app.has_frame &&
                       app.frame_connection_serial == app.connection_serial &&
                       !app.closing && !app.display_changed;
    if (enter_fullscreen) {
        app.auto_fullscreen_pending = 0;
        app.scale_mode = DISPLAY_SCALE_STRETCH;
    }
    LeaveCriticalSection(&app.lock);
    if (!enter_fullscreen) return;
    SetWindowTextW(app.scale_button, L"铺满");
    toggle_toolbar(0);
    render_logf("auto_fullscreen connection=%u mode=stretch view=%u tick=%lu\r\n",
                app.connection_serial, app.view_serial, (unsigned long)GetTickCount());
}

static void toggle_scale_mode(void)
{
    display_scale_mode mode;
    cancel_gesture();
    EnterCriticalSection(&app.lock);
    mode = app.scale_mode == DISPLAY_SCALE_STRETCH ? DISPLAY_SCALE_CONTAIN : DISPLAY_SCALE_STRETCH;
    app.scale_mode = mode;
    ++app.view_serial;
    app.has_frame = 0;
    app.shown_id = 0;
    app.presentation_pending = 0;
    app.ready_status_shown = 0;
    LeaveCriticalSection(&app.lock);
    SetWindowTextW(app.scale_button, mode == DISPLAY_SCALE_STRETCH ? L"铺满" : L"等比");
    status_wide(mode == DISPLAY_SCALE_STRETCH ? L"全屏显示已设为铺满；点击全屏进入。" : L"全屏显示已设为等比；点击全屏进入。");
    render_logf("clear reason=scale_toggle mode=%s tick=%lu\r\n",
                mode == DISPLAY_SCALE_STRETCH ? "stretch" : "contain", (unsigned long)GetTickCount());
    InvalidateRect(app.window, NULL, FALSE);
}

static int corner_contains(int point_x, int point_y)
{
    display_rect corner = app.layout.menu_rect;
    return !app.toolbar && !app.closing && !app.display_changed &&
           point_x >= corner.left && point_y >= corner.top &&
           point_x < corner.left + corner.width && point_y < corner.top + corner.height;
}

static int handle_corner(HWND window, UINT message, int point_x, int point_y)
{
    if (message == WM_LBUTTONDOWN && corner_contains(point_x, point_y)) {
        cancel_gesture();
        app.corner_pressed = 1;
        SetCapture(window);
        return 1;
    }
    if (message == WM_LBUTTONUP && app.corner_pressed) {
        int open_toolbar = corner_contains(point_x, point_y);
        cancel_corner();
        if (open_toolbar) toggle_toolbar(1);
        return 1;
    }
    return 0;
}

static HWND add_control(const WCHAR *class_name, const WCHAR *label, int identifier,
                        display_rect rect, DWORD style)
{
    HWND control = CreateWindowW(class_name, label, WS_CHILD | WS_VISIBLE | style,
                                 rect.left, rect.top, rect.width, rect.height, app.window,
                                 (HMENU)(UINT_PTR)identifier, GetModuleHandleW(NULL), NULL);
    if (control && app.control_count < 24) app.controls[app.control_count++] = control;
    if (control && app.font) SendMessageW(control, WM_SETFONT, (WPARAM)app.font, FALSE);
    return control;
}

static int create_display(void)
{
    struct {
        BITMAPINFOHEADER header;
        DWORD masks[3];
    } format;
    HDC screen = GetDC(app.window);
    int gdi_width = screen ? GetDeviceCaps(screen, HORZRES) : 0;
    int gdi_height = screen ? GetDeviceCaps(screen, VERTRES) : 0;
    int gdi_bits = screen ? GetDeviceCaps(screen, BITSPIXEL) : 0;
    int gdi_planes = screen ? GetDeviceCaps(screen, PLANES) : 0;
    render_logf("display system=%dx%d gdi=%dx%d bits=%d planes=%d dib=%dx%d stride_bytes=%d\r\n",
                app.width, app.height, gdi_width, gdi_height, gdi_bits, gdi_planes,
                app.width, app.height, app.layout.pixel_stride * 2);
    memset(&format, 0, sizeof(format));
    format.header.biSize = sizeof(BITMAPINFOHEADER);
    format.header.biWidth = app.width;
    format.header.biHeight = -app.height;
    format.header.biPlanes = 1;
    format.header.biBitCount = 16;
    format.header.biCompression = BI_BITFIELDS;
    format.masks[0] = 0xF800;
    format.masks[1] = 0x07E0;
    format.masks[2] = 0x001F;
    app.memory_dc = CreateCompatibleDC(screen);
    app.bitmap = CreateDIBSection(screen, (BITMAPINFO *)&format, DIB_RGB_COLORS,
                                  (void **)&app.pixels, NULL, 0);
    ReleaseDC(app.window, screen);
    if (!app.memory_dc || !app.bitmap || !app.pixels) {
        render_logf("display_error reason=gdi_create memory_dc=%d bitmap=%d pixels=%d\r\n",
                    app.memory_dc != NULL, app.bitmap != NULL, app.pixels != NULL);
        return 0;
    }
    app.original_bitmap = SelectObject(app.memory_dc, app.bitmap);
    memset(app.pixels, 0, (size_t)app.layout.pixel_stride * app.height * sizeof(*app.pixels));
    return 1;
}

static void paint_corner(HDC target)
{
    RECT line;
    int extent = app.layout.menu_rect.width < 28 ? 10 : 14;
    HBRUSH brush = (HBRUSH)GetStockObject(GRAY_BRUSH);
    line.right = app.width - 3;
    line.bottom = app.height - 3;
    line.left = line.right - extent;
    line.top = line.bottom - 2;
    FillRect(target, &line, brush);
    line.left = line.right - 2;
    line.top = line.bottom - extent;
    FillRect(target, &line, brush);
}

static void paint_window(HWND window)
{
    PAINTSTRUCT paint;
    HDC target = BeginPaint(window, &paint);
    RECT bounds;
    int shown = 0;
    EnterCriticalSection(&app.lock);
    GetClientRect(window, &bounds);
    if (!app.display_changed && app.has_frame && app.visible && app.memory_dc) {
        shown = BitBlt(target, 0, 0, app.width, app.height, app.memory_dc, 0, 0, SRCCOPY);
        if (!shown) {
            FillRect(target, &bounds, (HBRUSH)GetStockObject(BLACK_BRUSH));
            render_logf("paint_error reason=bitblt frame=%lu generation=%lu tick=%lu\r\n",
                        (unsigned long)app.frame_id, (unsigned long)app.frame_generation,
                        (unsigned long)GetTickCount());
        }
        if (shown && (app.shown_generation != app.frame_generation || app.shown_id != app.frame_id)) {
            app.shown_generation = app.frame_generation;
            app.shown_id = app.frame_id;
            app.shown_rect = app.frame_rect;
            app.shown_tick = GetTickCount();
            app.presentation_generation = app.shown_generation;
            app.presentation_id = app.shown_id;
            app.presentation_tick = app.shown_tick;
            app.presentation_pending = 1;
            SetEvent(app.wake);
        }
    } else {
        FillRect(target, &bounds, (HBRUSH)GetStockObject(BLACK_BRUSH));
    }
    SetTextColor(target, RGB(240, 240, 240));
    SetBkMode(target, TRANSPARENT);
    if (app.font) SelectObject(target, app.font);
    if (app.toolbar) {
        bounds.left = app.layout.status_rect.left;
        bounds.top = app.layout.status_rect.top;
        bounds.right = bounds.left + app.layout.status_rect.width;
        bounds.bottom = bounds.top + app.layout.status_rect.height;
        DrawTextW(target, app.status, -1, &bounds, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    } else if (!shown) {
        int horizontal_margin = app.width / 20;
        int vertical_margin = app.height / 12;
        bounds.left = horizontal_margin;
        bounds.top = vertical_margin;
        bounds.right = app.width - horizontal_margin;
        bounds.bottom = app.height - vertical_margin;
        DrawTextW(target, app.status, -1, &bounds, DT_CENTER | DT_WORDBREAK | DT_NOPREFIX);
    }
    if (!app.toolbar) paint_corner(target);
    LeaveCriticalSection(&app.lock);
    EndPaint(window, &paint);
}

static void connect_clicked(void)
{
    WCHAR wide[CM_ADDRESS_INPUT_CAPACITY];
    WCHAR message[256];
    WCHAR normalized[32];
    char input[CM_ADDRESS_INPUT_CAPACITY];
    cm_address address;
    input_event event;
    int length;
    int position;
    memset(&event, 0, sizeof(event));
    event.kind = EVENT_CONNECT;
    memset(input, 0, sizeof(input));
    length = GetWindowTextW(app.address, wide, CM_ADDRESS_INPUT_CAPACITY);
    for (position = 0; position < length && position < CM_ADDRESS_INPUT_CAPACITY - 1; ++position) {
        if (wide[position] > 127) break;
        input[position] = (char)wide[position];
    }
    if (position != length || !cm_address_parse(input, &address)) {
        status_wide(L"地址格式不对：支持IP、IP:8787或http://IP:8787/。");
        return;
    }
    memcpy(event.host, address.host, strlen(address.host) + 1);
    for (position = 0; position <= (int)strlen(address.text); ++position) normalized[position] = (unsigned char)address.text[position];
    SetWindowTextW(app.address, normalized);
    if (!save_bytes(L"phone-ip.txt", address.text, (DWORD)strlen(address.text))) {
        MessageBoxW(app.window, L"地址未能保存。本次仍会连接，下次运行请重新输入；请检查程序目录是否可写。",
                    L"地址未保存", MB_OK);
    }
    cancel_gesture();
    clear_frame("connect");
    EnterCriticalSection(&app.lock);
    event.connection_serial = app.connection_serial + 1;
    LeaveCriticalSection(&app.lock);
    if (queue_event(&event)) {
        wsprintfW(message, L"正在连接 %s；只填IP时自动使用8787端口。", normalized);
        status_wide(message);
    }
    else status_wide(L"操作队列正忙，请稍后重试。");
}

static void check_display_size(HWND window, int check_system)
{
    RECT bounds;
    int width;
    int height;
    if (!app.worker || app.closing || !GetClientRect(window, &bounds)) return;
    width = bounds.right - bounds.left;
    height = bounds.bottom - bounds.top;
    if (width == app.width && height == app.height &&
        (!check_system || (GetSystemMetrics(SM_CXSCREEN) == app.width &&
                           GetSystemMetrics(SM_CYSCREEN) == app.height))) return;
    cancel_corner();
    cancel_gesture();
    app.closing = 1;
    EnterCriticalSection(&app.lock);
    app.display_changed = 1;
    app.auto_fullscreen_pending = 0;
    app.has_frame = 0;
    app.shown_id = 0;
    app.presentation_pending = 0;
    LeaveCriticalSection(&app.lock);
    render_logf("display_changed client=%dx%d system=%dx%d original=%dx%d tick=%lu\r\n",
                width, height, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN),
                app.width, app.height, (unsigned long)GetTickCount());
    status_wide(L"屏幕模式已改变，正在断开；请重新运行以适配新分辨率。");
    SetEvent(app.stop);
    SetEvent(app.wake);
}

static LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wparam, LPARAM lparam)
{
    input_event event;
    int identifier;
    memset(&event, 0, sizeof(event));
    if ((message == WM_LBUTTONDOWN || message == WM_LBUTTONUP) &&
        handle_corner(window, message, (short)LOWORD(lparam), (short)HIWORD(lparam))) return 0;
    switch (message) {
    case WM_CREATE:
        app.window = window;
        return 0;
    case WM_PAINT:
        paint_window(window);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case MESSAGE_FRAME:
        enter_fullscreen_when_ready();
    case MESSAGE_STATUS:
        InvalidateRect(window, NULL, FALSE);
        return 0;
    case MESSAGE_FINISHED:
        if (app.display_changed) {
            MessageBoxW(window, L"屏幕模式已改变。接收器已停止，请重新运行以自动适配新的屏幕尺寸。",
                        L"Jovi WinCE", MB_OK);
        }
        DestroyWindow(window);
        return 0;
    case WM_SIZE:
        if (wparam != SIZE_MINIMIZED) check_display_size(window, 0);
        return 0;
    case WM_DISPLAYCHANGE:
        check_display_size(window, 1);
        return 0;
    case WM_COMMAND:
        if (app.closing) return 0;
        identifier = LOWORD(wparam);
        if (identifier == CONTROL_CONNECT) connect_clicked();
        else if (identifier == CONTROL_FULLSCREEN) toggle_toolbar(0);
        else if (identifier == CONTROL_SCALE) toggle_scale_mode();
        else if (identifier == CONTROL_EXIT) PostMessageW(window, WM_CLOSE, 0, 0);
        else if (identifier >= CONTROL_KEY_FIRST && identifier < CONTROL_KEY_FIRST + 13) {
            SetFocus(app.address);
            if (identifier == CONTROL_KEY_FIRST + 12) SendMessageW(app.address, WM_CHAR, 8, 0);
            else SendMessageW(app.address, EM_REPLACESEL, TRUE, (LPARAM)key_labels[identifier - CONTROL_KEY_FIRST]);
        } else if (identifier == CONTROL_START || identifier == CONTROL_DISCONNECT || identifier == CONTROL_PROBE) {
            event.kind = identifier == CONTROL_START ? EVENT_START : identifier == CONTROL_PROBE ? EVENT_PROBE : EVENT_DISCONNECT;
            if (identifier == CONTROL_DISCONNECT) {
                cancel_gesture();
                clear_frame("disconnect");
            }
            if (!queue_event(&event)) status_wide(L"操作队列正忙，请稍后重试。");
        }
        return 0;
    case WM_LBUTTONDOWN:
        if (!app.closing && enqueue_touch(CM_TOUCH_DOWN, (short)LOWORD(lparam), (short)HIWORD(lparam))) {
            app.finger_down = 1;
            app.last_move = GetTickCount();
            SetCapture(window);
        }
        return 0;
    case WM_MOUSEMOVE:
        if (app.finger_down && (DWORD)(GetTickCount() - app.last_move) >= 35) {
            app.last_move = GetTickCount();
            if (!enqueue_touch(CM_TOUCH_MOVE, (short)LOWORD(lparam), (short)HIWORD(lparam))) cancel_gesture();
        }
        return 0;
    case WM_LBUTTONUP:
        if (app.finger_down) {
            if (!enqueue_touch(CM_TOUCH_UP, (short)LOWORD(lparam), (short)HIWORD(lparam))) cancel_gesture();
            app.finger_down = 0;
            if (GetCapture() == window) ReleaseCapture();
        }
        return 0;
    case WM_CANCELMODE:
    case WM_CAPTURECHANGED:
        cancel_corner();
        cancel_gesture();
        return 0;
    case WM_ACTIVATE:
        app.visible = LOWORD(wparam) != WA_INACTIVE;
        event.kind = EVENT_VISIBLE;
        event.x_units = app.visible;
        queue_event(&event);
        if (!app.visible) {
            cancel_corner();
            cancel_gesture();
        }
        return 0;
    case WM_CLOSE:
        EnterCriticalSection(&app.lock);
        app.auto_fullscreen_pending = 0;
        LeaveCriticalSection(&app.lock);
        if (!app.worker) {
            DestroyWindow(window);
            return 0;
        }
        app.closing = 1;
        cancel_corner();
        cancel_gesture();
        status_wide(L"正在释放接收会话并退出，请稍候。");
        SetEvent(app.stop);
        SetEvent(app.wake);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window, message, wparam, lparam);
}

int WINAPI WinMain(HINSTANCE instance, HINSTANCE previous, LPWSTR command_line, int show)
{
    WNDCLASSW window_class;
    LOGFONTW font;
    MSG message;
    HWND window;
    HDC startup_dc;
    unsigned position;
    int path_length;
    RECT client_bounds;
    static const WCHAR *action_labels[] = {L"连接", L"开始投屏", L"断开", L"网络诊断", L"全屏", L"退出"};
    static const int action_controls[] = {CONTROL_CONNECT, CONTROL_START, CONTROL_DISCONNECT,
                                          CONTROL_PROBE, CONTROL_FULLSCREEN, CONTROL_EXIT};
    static const int layout_actions[] = {DISPLAY_CONTROL_CONNECT, DISPLAY_CONTROL_START,
                                         DISPLAY_CONTROL_DISCONNECT, DISPLAY_CONTROL_PROBE,
                                         DISPLAY_CONTROL_FULLSCREEN, DISPLAY_CONTROL_EXIT};
    (void)previous;
    (void)command_line;
    memset(&app, 0, sizeof(app));
    app.render_log = INVALID_HANDLE_VALUE;
    InitializeCriticalSection(&app.lock);
    InitializeCriticalSection(&app.render_log_lock);
    app.width = GetSystemMetrics(SM_CXSCREEN);
    app.height = GetSystemMetrics(SM_CYSCREEN);
    GetModuleFileNameW(NULL, app.directory, MAX_PATH);
    path_length = lstrlenW(app.directory);
    while (path_length && app.directory[path_length - 1] != L'\\' && app.directory[path_length - 1] != L'/') --path_length;
    app.directory[path_length] = 0;
    render_log_open();
    render_logf("startup system=%dx%d\r\n", app.width, app.height);
    startup_dc = GetDC(NULL);
    if (startup_dc) {
        render_logf("startup_gdi gdi=%dx%d bits=%d planes=%d\r\n",
                    GetDeviceCaps(startup_dc, HORZRES), GetDeviceCaps(startup_dc, VERTRES),
                    GetDeviceCaps(startup_dc, BITSPIXEL), GetDeviceCaps(startup_dc, PLANES));
        ReleaseDC(NULL, startup_dc);
    }
    if (!display_layout_compute(app.width, app.height, &app.layout)) {
        MessageBoxW(NULL, L"当前屏幕尺寸暂不支持，请使用至少320×240且不超过1920×1200的显示模式。", L"Jovi WinCE", MB_OK);
        render_logf("startup_error reason=unsupported_resolution system=%dx%d\r\n", app.width, app.height);
        render_log_close();
        DeleteCriticalSection(&app.render_log_lock);
        DeleteCriticalSection(&app.lock);
        return 1;
    }
    app.toolbar = 1;
    app.scale_mode = DISPLAY_SCALE_STRETCH;
    app.visible = 1;
    app.image_edge = load_image_edge(app.width, app.height);
    render_logf("config image_edge=%u toolbar_height=%d controls=%dx%d fullscreen_mode=stretch\r\n",
                app.image_edge, app.layout.toolbar_height, app.width, app.height);
    wsprintfW(app.status, L"0.7.2测试版（%d×%d）：输入手机IP或IP:8787；接入后自动全屏铺满。", app.width, app.height);
    app.wake = CreateEventW(NULL, FALSE, FALSE, NULL);
    app.stop = CreateEventW(NULL, TRUE, FALSE, NULL);
    memset(&window_class, 0, sizeof(window_class));
    window_class.lpfnWndProc = window_proc;
    window_class.hInstance = instance;
    window_class.lpszClassName = L"JoviWinCEReceiver";
    window_class.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    if (!app.wake || !app.stop || !RegisterClassW(&window_class)) goto failed;
    window = CreateWindowW(window_class.lpszClassName, L"Jovi WinCE 0.7.2", WS_POPUP | WS_CLIPCHILDREN,
                            0, 0, app.width, app.height, NULL, NULL, instance, NULL);
    if (!window) goto failed;
    if (!GetClientRect(window, &client_bounds) ||
        !display_layout_compute(client_bounds.right - client_bounds.left,
                                client_bounds.bottom - client_bounds.top, &app.layout)) {
        render_logf("startup_error reason=unsupported_client_area\r\n");
        DestroyWindow(window);
        goto failed;
    }
    app.width = client_bounds.right - client_bounds.left;
    app.height = client_bounds.bottom - client_bounds.top;
    app.image_edge = load_image_edge(app.width, app.height);
    render_logf("client_size width=%d height=%d image_edge=%u toolbar_height=%d\r\n",
                app.width, app.height, app.image_edge, app.layout.toolbar_height);
    wsprintfW(app.status, L"0.7.2测试版（%d×%d）：输入手机IP或IP:8787；接入后自动全屏铺满。", app.width, app.height);
    memset(&font, 0, sizeof(font));
    font.lfHeight = -app.layout.font_height;
    font.lfCharSet = DEFAULT_CHARSET;
    lstrcpyW(font.lfFaceName, L"Tahoma");
    app.font = CreateFontIndirectW(&font);
    app.address = add_control(L"EDIT", L"", CONTROL_ADDRESS,
                              app.layout.control[DISPLAY_CONTROL_ADDRESS], WS_BORDER | ES_AUTOHSCROLL);
    SendMessageW(app.address, EM_LIMITTEXT, CM_ADDRESS_INPUT_CAPACITY - 1, 0);
    for (position = 0; position < 6; ++position) {
        const WCHAR *label = action_labels[position];
        if (app.layout.control[layout_actions[position]].width < 80) {
            if (position == 1) label = L"投屏";
            else if (position == 3) label = L"诊断";
        }
        add_control(L"BUTTON", label, action_controls[position],
                    app.layout.control[layout_actions[position]], BS_PUSHBUTTON);
    }
    for (position = 0; position < 13; ++position) {
        const WCHAR *label = key_labels[position];
        if (position == 12 && app.layout.control[DISPLAY_CONTROL_KEY_BACKSPACE].width < 48) label = L"删";
        add_control(L"BUTTON", label, CONTROL_KEY_FIRST + position,
                    app.layout.control[DISPLAY_CONTROL_KEY_FIRST + position], BS_PUSHBUTTON);
    }
    app.scale_button = add_control(L"BUTTON", L"铺满", CONTROL_SCALE,
                                   app.layout.control[DISPLAY_CONTROL_SCALE], BS_PUSHBUTTON);
    load_address();
    if (!app.address || !app.scale_button || app.control_count != DISPLAY_LAYOUT_CONTROL_COUNT || !create_display()) {
        DestroyWindow(window);
        goto failed;
    }
    app.worker = CreateThread(NULL, 0, receiver_worker, NULL, 0, NULL);
    if (!app.worker) {
        DestroyWindow(window);
        goto failed;
    }
    ShowWindow(window, show);
    UpdateWindow(window);
    while (GetMessageW(&message, NULL, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    SetEvent(app.stop);
    SetEvent(app.wake);
    WaitForSingleObject(app.worker, INFINITE);
    CloseHandle(app.worker);
    if (app.original_bitmap) SelectObject(app.memory_dc, app.original_bitmap);
    if (app.bitmap) DeleteObject(app.bitmap);
    if (app.memory_dc) DeleteDC(app.memory_dc);
    if (app.font) DeleteObject(app.font);
    render_log_close();
    CloseHandle(app.wake);
    CloseHandle(app.stop);
    DeleteCriticalSection(&app.render_log_lock);
    DeleteCriticalSection(&app.lock);
    return 0;
failed:
    MessageBoxW(NULL, L"接收器初始化失败：请检查系统组件和可用内存。", L"Jovi WinCE", MB_OK);
    if (app.original_bitmap) SelectObject(app.memory_dc, app.original_bitmap);
    if (app.bitmap) DeleteObject(app.bitmap);
    if (app.memory_dc) DeleteDC(app.memory_dc);
    if (app.font) DeleteObject(app.font);
    render_log_close();
    if (app.wake) CloseHandle(app.wake);
    if (app.stop) CloseHandle(app.stop);
    DeleteCriticalSection(&app.render_log_lock);
    DeleteCriticalSection(&app.lock);
    return 1;
}
