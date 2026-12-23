#include "careasy_client.h"
#include <string.h>
#include <limits.h>

typedef struct {
    const unsigned char *data;
    size_t length;
    size_t offset;
} cm_json_cursor;

typedef struct {
    const unsigned char *data;
    size_t length;
    int kind;
} cm_json_value;

typedef struct {
    char *data;
    size_t capacity;
    size_t length;
    int failed;
} cm_writer;

static void cm_zero(void *memory, size_t length)
{
    volatile unsigned char *bytes = (volatile unsigned char *)memory;
    while (length != 0) {
        *bytes++ = 0;
        --length;
    }
}

static void cm_message(cm_client *client, const char *message)
{
    size_t length = strlen(message);
    if (length >= sizeof(client->message)) length = sizeof(client->message) - 1;
    memcpy(client->message, message, length);
    client->message[length] = 0;
}

static void cm_skip_space(cm_json_cursor *cursor)
{
    while (cursor->offset < cursor->length) {
        unsigned char value = cursor->data[cursor->offset];
        if (value != ' ' && value != '\t' && value != '\r' && value != '\n') break;
        ++cursor->offset;
    }
}

static int cm_hex(unsigned char value)
{
    if (value >= '0' && value <= '9') return value - '0';
    if (value >= 'a' && value <= 'f') return value - 'a' + 10;
    if (value >= 'A' && value <= 'F') return value - 'A' + 10;
    return -1;
}

static int cm_scan_string(cm_json_cursor *cursor)
{
    if (cursor->offset >= cursor->length || cursor->data[cursor->offset++] != '"') return 0;
    while (cursor->offset < cursor->length) {
        unsigned char value = cursor->data[cursor->offset++];
        if (value == '"') return 1;
        if (value < 32) return 0;
        if (value == '\\') {
            unsigned count;
            if (cursor->offset >= cursor->length) return 0;
            value = cursor->data[cursor->offset++];
            if (value == 'u') {
                for (count = 0; count < 4; ++count) {
                    if (cursor->offset >= cursor->length || cm_hex(cursor->data[cursor->offset++]) < 0) return 0;
                }
            } else if (value != '"' && value != '\\' && value != '/' && value != 'b' && value != 'f' && value != 'n' && value != 'r' && value != 't') {
                return 0;
            }
        }
    }
    return 0;
}

static int cm_scan_number(cm_json_cursor *cursor)
{
    size_t position = cursor->offset;
    if (position < cursor->length && cursor->data[position] == '-') ++position;
    if (position >= cursor->length) return 0;
    if (cursor->data[position] == '0') ++position;
    else {
        if (cursor->data[position] < '1' || cursor->data[position] > '9') return 0;
        while (position < cursor->length && cursor->data[position] >= '0' && cursor->data[position] <= '9') ++position;
    }
    if (position < cursor->length && cursor->data[position] == '.') {
        ++position;
        if (position >= cursor->length || cursor->data[position] < '0' || cursor->data[position] > '9') return 0;
        while (position < cursor->length && cursor->data[position] >= '0' && cursor->data[position] <= '9') ++position;
    }
    if (position < cursor->length && (cursor->data[position] == 'e' || cursor->data[position] == 'E')) {
        ++position;
        if (position < cursor->length && (cursor->data[position] == '+' || cursor->data[position] == '-')) ++position;
        if (position >= cursor->length || cursor->data[position] < '0' || cursor->data[position] > '9') return 0;
        while (position < cursor->length && cursor->data[position] >= '0' && cursor->data[position] <= '9') ++position;
    }
    cursor->offset = position;
    return 1;
}

static int cm_scan_value(cm_json_cursor *cursor, unsigned depth)
{
    unsigned char opening;
    const char *literal;
    size_t length;
    if (depth > 16) return 0;
    cm_skip_space(cursor);
    if (cursor->offset >= cursor->length) return 0;
    opening = cursor->data[cursor->offset];
    if (opening == '"') return cm_scan_string(cursor);
    if (opening == '{' || opening == '[') {
        unsigned char closing = opening == '{' ? '}' : ']';
        ++cursor->offset;
        cm_skip_space(cursor);
        if (cursor->offset < cursor->length && cursor->data[cursor->offset] == closing) {
            ++cursor->offset;
            return 1;
        }
        for (;;) {
            if (opening == '{') {
                if (!cm_scan_string(cursor)) return 0;
                cm_skip_space(cursor);
                if (cursor->offset >= cursor->length || cursor->data[cursor->offset++] != ':') return 0;
            }
            if (!cm_scan_value(cursor, depth + 1)) return 0;
            cm_skip_space(cursor);
            if (cursor->offset >= cursor->length) return 0;
            if (cursor->data[cursor->offset] == closing) {
                ++cursor->offset;
                return 1;
            }
            if (cursor->data[cursor->offset++] != ',') return 0;
            cm_skip_space(cursor);
        }
    }
    if (opening == '-' || (opening >= '0' && opening <= '9')) return cm_scan_number(cursor);
    literal = opening == 't' ? "true" : opening == 'f' ? "false" : opening == 'n' ? "null" : "";
    length = strlen(literal);
    if (!length || cursor->length - cursor->offset < length || memcmp(cursor->data + cursor->offset, literal, length) != 0) return 0;
    cursor->offset += length;
    return 1;
}

static int cm_ascii_string(cm_json_value value, char *output, size_t capacity)
{
    size_t offset = 1;
    size_t written = 0;
    if (value.kind != '"' || value.length < 2 || !capacity) return 0;
    while (offset + 1 < value.length) {
        unsigned code = value.data[offset++];
        if (code == '\\') {
            if (offset + 1 >= value.length) return 0;
            code = value.data[offset++];
            if (code == 'u') {
                unsigned count;
                code = 0;
                for (count = 0; count < 4; ++count) {
                    int digit;
                    if (offset + 1 >= value.length) return 0;
                    digit = cm_hex(value.data[offset++]);
                    if (digit < 0) return 0;
                    code = (code << 4) | (unsigned)digit;
                }
            } else if (code == 'b') code = 8;
            else if (code == 'f') code = 12;
            else if (code == 'n') code = 10;
            else if (code == 'r') code = 13;
            else if (code == 't') code = 9;
            else if (code != '"' && code != '\\' && code != '/') return 0;
        }
        if (code < 32 || code > 126 || written + 1 >= capacity) return 0;
        output[written++] = (char)code;
    }
    output[written] = 0;
    return 1;
}

static int cm_lookup(const unsigned char *data, size_t length, const char *key, cm_json_value *output)
{
    cm_json_cursor cursor;
    int found = 0;
    cursor.data = data;
    cursor.length = length;
    cursor.offset = 0;
    cm_skip_space(&cursor);
    if (cursor.offset >= length || data[cursor.offset++] != '{') return -1;
    cm_skip_space(&cursor);
    if (cursor.offset < length && data[cursor.offset] == '}') ++cursor.offset;
    else for (;;) {
        cm_json_value member;
        cm_json_value value;
        char name[96];
        int match;
        member.data = data + cursor.offset;
        member.kind = '"';
        if (!cm_scan_string(&cursor)) return -1;
        member.length = (size_t)((data + cursor.offset) - member.data);
        match = cm_ascii_string(member, name, sizeof(name)) && strcmp(name, key) == 0;
        cm_skip_space(&cursor);
        if (cursor.offset >= length || data[cursor.offset++] != ':') return -1;
        cm_skip_space(&cursor);
        if (cursor.offset >= length) return -1;
        value.data = data + cursor.offset;
        value.kind = data[cursor.offset];
        if (!cm_scan_value(&cursor, 1)) return -1;
        value.length = (size_t)((data + cursor.offset) - value.data);
        if (match) {
            if (found) return -1;
            *output = value;
            found = 1;
        }
        cm_skip_space(&cursor);
        if (cursor.offset >= length) return -1;
        if (data[cursor.offset] == '}') {
            ++cursor.offset;
            break;
        }
        if (data[cursor.offset++] != ',') return -1;
        cm_skip_space(&cursor);
    }
    cm_skip_space(&cursor);
    return cursor.offset == length ? found : -1;
}

static int cm_read_integer(const unsigned char *data, size_t length, const char *name, int64_t *output)
{
    cm_json_value value;
    uint64_t magnitude = 0;
    uint64_t limit;
    size_t offset = 0;
    int negative;
    if (cm_lookup(data, length, name, &value) != 1) return 0;
    negative = value.kind == '-';
    if (negative) ++offset;
    limit = (uint64_t)INT64_MAX + (negative ? 1U : 0U);
    if (offset >= value.length) return 0;
    for (; offset < value.length; ++offset) {
        unsigned digit;
        if (value.data[offset] < '0' || value.data[offset] > '9') return 0;
        digit = value.data[offset] - '0';
        if (magnitude > (limit - digit) / 10) return 0;
        magnitude = magnitude * 10 + digit;
    }
    if (negative && magnitude == (uint64_t)INT64_MAX + 1U) *output = INT64_MIN;
    else *output = negative ? -(int64_t)magnitude : (int64_t)magnitude;
    return 1;
}

static int cm_read_boolean(const unsigned char *data, size_t length, const char *name, int fallback, int *valid)
{
    cm_json_value value;
    int result = cm_lookup(data, length, name, &value);
    if (result == 0) return fallback;
    if (result != 1) { *valid = 0; return 0; }
    if (value.length == 4 && memcmp(value.data, "true", 4) == 0) return 1;
    if (value.length == 5 && memcmp(value.data, "false", 5) == 0) return 0;
    if (value.length == 1 && value.data[0] == '1') return 1;
    if (value.length == 1 && value.data[0] == '0') return 0;
    *valid = 0;
    return 0;
}

static void cm_put(cm_writer *writer, const char *text)
{
    size_t length = strlen(text);
    if (writer->failed || length >= writer->capacity - writer->length) {
        writer->failed = 1;
        return;
    }
    memcpy(writer->data + writer->length, text, length);
    writer->length += length;
    writer->data[writer->length] = 0;
}

static void cm_put_unsigned(cm_writer *writer, uint64_t value)
{
    char digits[21];
    size_t count = 0;
    do {
        digits[count++] = (char)('0' + value % 10);
        value /= 10;
    } while (value);
    while (count) {
        char character[2];
        character[0] = digits[--count];
        character[1] = 0;
        cm_put(writer, character);
    }
}

static void cm_put_signed(cm_writer *writer, int64_t value)
{
    if (value < 0) {
        cm_put(writer, "-");
        cm_put_unsigned(writer, (uint64_t)(-(value + 1)) + 1U);
    } else cm_put_unsigned(writer, (uint64_t)value);
}

static void cm_put_coordinate(cm_writer *writer, int value)
{
    char digits[9];
    int position;
    if (value == CM_COORD_SCALE) { cm_put(writer, "1.000000"); return; }
    digits[0] = '0';
    digits[1] = '.';
    digits[8] = 0;
    for (position = 7; position >= 2; --position) {
        digits[position] = (char)('0' + value % 10);
        value /= 10;
    }
    cm_put(writer, digits);
}

static cm_writer cm_writer_begin(char *buffer, size_t capacity)
{
    cm_writer writer;
    writer.data = buffer;
    writer.capacity = capacity;
    writer.length = 0;
    writer.failed = capacity == 0;
    if (capacity) buffer[0] = 0;
    return writer;
}

static void cm_view_body(cm_writer *writer, const cm_client *client)
{
    cm_put(writer, "{\"view\":\"");
    cm_put(writer, client->view_id);
    cm_put(writer, "\",\"epoch\":");
    cm_put_signed(writer, client->epoch_known ? client->epoch : -1);
}

static int cm_is_presented(const cm_client *client, uint64_t now_ms)
{
    return client->presented_frame != 0 && now_ms >= client->presented_at_ms &&
           now_ms - client->presented_at_ms < 2500;
}

static int cm_presented_recently(const cm_client *client, uint64_t frame_id, uint64_t now_ms)
{
    unsigned position;
    for (position = 0; position < client->presented_count; ++position) {
        if (client->presented_ids[position] == frame_id && now_ms >= client->presented_times[position] &&
            now_ms - client->presented_times[position] < 2500) return 1;
    }
    return 0;
}

static void cm_invalidate(cm_client *client)
{
    ++client->generation;
    if (client->generation == 0) ++client->generation;
    client->generation_first_frame = client->frame_counter == UINT64_MAX ? UINT64_MAX : client->frame_counter + 1;
    client->frame.length = 0;
    client->presented_frame = 0;
    client->presented_at_ms = 0;
    client->presented_count = 0;
    client->presented_next = 0;
    client->tick_valid = 0;
    client->image_open = 0;
    client->finger_down = 0;
}

static int cm_block(cm_client *client, int result, const char *message)
{
    cm_invalidate(client);
    client->connected = 0;
    client->source_fresh = 0;
    client->reconnect_pending = 0;
    client->resuming = 0;
    client->state = result == CM_ACCESS_DENIED ? CM_BLOCKED : CM_ERROR;
    cm_zero(client->token, sizeof(client->token));
    cm_zero(client->json_buffer, sizeof(client->json_buffer));
    cm_message(client, message);
    return result;
}

static int cm_retry(cm_client *client, uint64_t now_ms)
{
    cm_invalidate(client);
    client->source_fresh = 0;
    client->state = CM_WAITING;
    if (!client->retry_delay_ms) client->retry_delay_ms = 500;
    else if (client->retry_delay_ms < 8000) client->retry_delay_ms *= 2;
    client->next_state_ms = now_ms + client->retry_delay_ms;
    client->next_frame_ms = client->next_state_ms;
    cm_message(client, "Connection interrupted; waiting to retry this session.");
    return CM_NETWORK_ERROR;
}

static int cm_schedule_reconnect(cm_client *client, uint64_t now_ms)
{
    if (!client->reconnect_delay_ms) client->reconnect_delay_ms = 500;
    else if (client->reconnect_delay_ms < 8000) {
        client->reconnect_delay_ms *= 2;
        if (client->reconnect_delay_ms > 8000) client->reconnect_delay_ms = 8000;
    }
    cm_invalidate(client);
    client->connected = 0;
    client->source_fresh = 0;
    client->state = CM_WAITING;
    client->reconnect_pending = 1;
    client->reconnect_at_ms = now_ms + client->reconnect_delay_ms;
    cm_zero(client->token, sizeof(client->token));
    cm_zero(client->json_buffer, sizeof(client->json_buffer));
    cm_message(client, "Careasy session changed; waiting to reclaim the receiver.");
    return CM_NETWORK_ERROR;
}

static int cm_is_active_session_path(const char *path)
{
    return strcmp(path, CAREASY_API_PREFIX "state") == 0 ||
           strcmp(path, CAREASY_API_PREFIX "open") == 0 ||
           strcmp(path, CAREASY_API_PREFIX "touch") == 0 ||
           strncmp(path, CAREASY_API_PREFIX "frame?", sizeof(CAREASY_API_PREFIX "frame?") - 1) == 0;
}

static int cm_exchange(cm_client *client, const char *method, const char *path,
                       const char *json, unsigned char *buffer, size_t capacity,
                       cm_http_response *response, uint64_t now_ms)
{
    cm_http_request request;
    int result;
    request.method = method;
    request.path = path;
    request.bearer = client->token[0] ? client->token : NULL;
    request.json = json;
    response->status = 0;
    response->length = 0;
    result = client->request(client->http_context, &request, buffer, capacity, response);
    client->last_http_status = response->status;
    if (result != 0) return cm_retry(client, now_ms);
    if (response->length > capacity) return cm_block(client, CM_PROTOCOL_ERROR, "Response exceeds the configured buffer.");
    if (response->status == 401 || response->status == 403) return cm_block(client, CM_ACCESS_DENIED, "Access ended. Reconnect explicitly from the receiver.");
    if (response->status == 423 || response->status == 409) {
        if (cm_is_active_session_path(path)) {
            client->reconnect_conflicts = 0;
            return cm_schedule_reconnect(client, now_ms);
        }
        return cm_block(client, CM_ACCESS_DENIED, "Another receiver or session is active; no takeover attempted.");
    }
    if (response->status == 429 || response->status >= 500) return cm_retry(client, now_ms);
    if (response->status != 200 && response->status != 204) return cm_block(client, CM_PROTOCOL_ERROR, "Phone rejected the Careasy receiver request.");
    client->retry_delay_ms = 0;
    return CM_OK;
}

int cm_client_init(cm_client *client, cm_http_fn request, void *context,
                   const char *client_id, unsigned char *frame_buffer,
                   size_t frame_capacity)
{
    size_t length;
    size_t position;
    if (!client || !request || !client_id || !frame_buffer || frame_capacity < 4096 || frame_capacity > CM_FRAME_LIMIT) return CM_INVALID_ARGUMENT;
    length = strlen(client_id);
    if (length != 32) return CM_INVALID_ARGUMENT;
    for (position = 0; position < length; ++position) {
        unsigned char value = (unsigned char)client_id[position];
        if (!((value >= 'a' && value <= 'f') || (value >= '0' && value <= '9'))) return CM_INVALID_ARGUMENT;
    }
    memset(client, 0, sizeof(*client));
    client->request = request;
    client->http_context = context;
    client->frame_buffer = frame_buffer;
    client->frame_capacity = frame_capacity;
    client->image_edge = 1280;
    client->visible = 1;
    client->state = CM_DISCONNECTED;
    client->epoch = -1;
    client->generation = 1;
    memcpy(client->client_id, client_id, length + 1);
    cm_message(client, "Disconnected.");
    return CM_OK;
}

int cm_client_connect(cm_client *client, uint64_t now_ms)
{
    static const char hexadecimal[] = "0123456789abcdef";
    char body[160];
    cm_writer writer;
    cm_json_value value;
    cm_http_response response;
    size_t position;
    uint64_t increment;
    int result;
    if (!client || !client->request || client->connected) return CM_INVALID_ARGUMENT;
    cm_invalidate(client);
    client->epoch_known = 0;
    client->run_known = 0;
    client->source_fresh = 0;
    client->touch_sequence = 0;
    client->retry_delay_ms = 0;
    client->next_state_ms = 0;
    client->next_frame_ms = 0;
    cm_zero(client->token, sizeof(client->token));
    memcpy(client->view_id, client->client_id, 33);
    increment = client->generation;
    for (position = 32; position && increment;) {
        unsigned digit;
        --position;
        digit = (unsigned)cm_hex((unsigned char)client->view_id[position]) + (unsigned)(increment & 15U);
        client->view_id[position] = hexadecimal[digit & 15U];
        increment = (increment >> 4) + (digit >> 4);
    }
    writer = cm_writer_begin(body, sizeof(body));
    cm_put(&writer, "{\"client\":\"");
    cm_put(&writer, client->view_id);
    cm_put(&writer, "\"}");
    if (writer.failed) return CM_INVALID_ARGUMENT;
    result = cm_exchange(client, "POST", CAREASY_API_PREFIX "claim", body, client->json_buffer,
                         sizeof(client->json_buffer), &response, now_ms);
    if (result != CM_OK) return result;
    if (response.status != 200 || cm_lookup(client->json_buffer, response.length, "token", &value) != 1 ||
        !cm_ascii_string(value, client->token, sizeof(client->token)) || !client->token[0]) {
        return cm_block(client, CM_PROTOCOL_ERROR, "Phone did not provide a valid receiver session.");
    }
    for (position = 0; client->token[position]; ++position) {
        unsigned char character = (unsigned char)client->token[position];
        if (character <= 32 || character >= 127) return cm_block(client, CM_PROTOCOL_ERROR, "Phone returned an invalid receiver credential.");
    }
    cm_zero(client->json_buffer, sizeof(client->json_buffer));
    client->connected = 1;
    client->state = CM_WAITING;
    cm_message(client, "Receiver connected. Waiting for source status.");
    return CM_OK;
}

int cm_client_start(cm_client *client, uint64_t now_ms)
{
    cm_http_response response;
    int result;
    if (!client || !client->connected) return CM_INVALID_ARGUMENT;
    result = cm_exchange(client, "POST", CAREASY_API_PREFIX "start", "{}", client->json_buffer,
                         sizeof(client->json_buffer), &response, now_ms);
    if (result != CM_OK) return result;
    if (response.status != 200) return cm_block(client, CM_PROTOCOL_ERROR, "Phone did not accept the start request.");
    cm_invalidate(client);
    client->run_known = 0;
    client->epoch_known = 0;
    client->source_fresh = 0;
    client->next_state_ms = 0;
    client->next_frame_ms = 0;
    client->state = CM_WAITING;
    cm_message(client, "Starting the phone source; complete any phone confirmation.");
    return CM_OK;
}

static int cm_poll(cm_client *client, uint64_t now_ms)
{
    char body[320];
    char phase[32];
    cm_writer writer = cm_writer_begin(body, sizeof(body));
    cm_http_response response;
    cm_json_value value;
    int64_t run;
    int64_t epoch;
    int64_t width = 0;
    int64_t height = 0;
    int64_t tick = 0;
    int valid = 1;
    int fresh;
    int image_open;
    int image_ready;
    int displayed = client->visible && cm_is_presented(client, now_ms);
    int was_resuming = client->resuming;
    int result;
    cm_view_body(&writer, client);
    cm_put(&writer, client->visible ? ",\"visible\":true" : ",\"visible\":false");
    cm_put(&writer, displayed ? ",\"displayed\":true" : ",\"displayed\":false");
    cm_put(&writer, client->finger_down && displayed ? ",\"holding\":true}" : ",\"holding\":false}");
    if (writer.failed) return cm_block(client, CM_PROTOCOL_ERROR, "Receiver state request is too large.");
    result = cm_exchange(client, "POST", CAREASY_API_PREFIX "state", body, client->json_buffer,
                         sizeof(client->json_buffer), &response, now_ms);
    if (result != CM_OK) return result;
    if (response.status != 200 || !cm_read_integer(client->json_buffer, response.length, "run", &run) || run < 0 ||
        !cm_read_integer(client->json_buffer, response.length, "epoch", &epoch) || epoch < 0 ||
        cm_lookup(client->json_buffer, response.length, "phase", &value) != 1 || !cm_ascii_string(value, phase, sizeof(phase))) {
        return cm_block(client, CM_PROTOCOL_ERROR, "Invalid Careasy receiver state.");
    }
    fresh = cm_read_boolean(client->json_buffer, response.length, "sourceFresh", 0, &valid);
    image_open = cm_read_boolean(client->json_buffer, response.length, "imageOpen", 0, &valid);
    image_ready = cm_read_boolean(client->json_buffer, response.length, "imageReady", 0, &valid);
    if (!valid) return cm_block(client, CM_PROTOCOL_ERROR, "Invalid receiver state flags.");
    if (client->run_known && client->run != run) {
        client->reconnect_conflicts = 0;
        return cm_schedule_reconnect(client, now_ms);
    }
    client->run = run;
    client->run_known = 1;
    if (!client->epoch_known || client->epoch != epoch) {
        cm_invalidate(client);
        displayed = 0;
    }
    client->epoch = epoch;
    client->epoch_known = 1;
    client->source_fresh = fresh;
    client->next_state_ms = now_ms + 1000;
    if (strcmp(phase, "ready") != 0 || !fresh) {
        if (client->image_open || client->presented_frame || client->finger_down) cm_invalidate(client);
        client->state = CM_WAITING;
        client->resuming = 0;
        cm_message(client, strcmp(phase, "idle") == 0 ? "Press Start to request the phone car interface." :
                   strcmp(phase, "failed") == 0 ? "Phone source failed. Check the phone, then press Start." : "Waiting for the phone car interface.");
        return was_resuming ? CM_OK : CM_NO_CHANGE;
    }
    if (!cm_read_integer(client->json_buffer, response.length, "width", &width) || width < 1 || width > 16384 ||
        !cm_read_integer(client->json_buffer, response.length, "height", &height) || height < 1 || height > 16384) {
        return cm_block(client, CM_PROTOCOL_ERROR, "Invalid source image dimensions.");
    }
    if (client->width != (int)width || client->height != (int)height) {
        if (client->presented_frame) cm_invalidate(client);
        displayed = 0;
    }
    client->width = (int)width;
    client->height = (int)height;
    if (cm_lookup(client->json_buffer, response.length, "imageError", &value) == 1 && value.kind == '"' && value.length > 2) {
        cm_invalidate(client);
        client->state = CM_ERROR;
        client->resuming = 0;
        cm_message(client, "The phone JPEG output is unavailable; inspect the phone.");
        return was_resuming ? CM_OK : CM_NO_CHANGE;
    }
    client->image_open = image_open;
    client->tick_valid = displayed && client->visible && image_open && image_ready &&
                         cm_read_integer(client->json_buffer, response.length, "tick", &tick) && tick >= 0;
    if (client->tick_valid) client->tick = tick;
    client->state = CM_READY;
    client->resuming = 0;
    cm_message(client, "Receiving the phone car interface.");
    return CM_OK;
}

static int cm_open_images(cm_client *client, uint64_t now_ms)
{
    char body[192];
    cm_writer writer = cm_writer_begin(body, sizeof(body));
    cm_http_response response;
    int result;
    cm_view_body(&writer, client);
    cm_put(&writer, ",\"edge\":");
    cm_put_unsigned(&writer, client->image_edge);
    cm_put(&writer, "}");
    if (writer.failed) return cm_block(client, CM_PROTOCOL_ERROR, "Image request is too large.");
    result = cm_exchange(client, "POST", CAREASY_API_PREFIX "open", body, client->json_buffer,
                         sizeof(client->json_buffer), &response, now_ms);
    if (result != CM_OK) return result;
    if (response.status != 200) return cm_block(client, CM_PROTOCOL_ERROR, "Phone did not open Careasy images.");
    client->image_open = 1;
    client->next_frame_ms = now_ms;
    return CM_OK;
}

int cm_client_step(cm_client *client, uint64_t now_ms)
{
    char path[160];
    cm_writer writer;
    cm_http_response response;
    int result;
    if (!client) return CM_NO_CHANGE;
    if (client->reconnect_pending) {
        if (now_ms < client->reconnect_at_ms) return CM_NO_CHANGE;
        client->reconnect_pending = 0;
        result = cm_client_connect(client, now_ms);
        if (result != CM_OK) {
            if (result == CM_NETWORK_ERROR) return cm_schedule_reconnect(client, now_ms);
            if (result == CM_ACCESS_DENIED &&
                (client->last_http_status == 409 || client->last_http_status == 423) &&
                ++client->reconnect_conflicts <= 4) {
                return cm_schedule_reconnect(client, now_ms);
            }
            return result;
        }
        result = cm_client_start(client, now_ms);
        if (result != CM_OK) {
            if (result == CM_NETWORK_ERROR) return cm_schedule_reconnect(client, now_ms);
            if (result == CM_ACCESS_DENIED &&
                (client->last_http_status == 409 || client->last_http_status == 423) &&
                ++client->reconnect_conflicts <= 4) {
                return cm_schedule_reconnect(client, now_ms);
            }
            return result;
        }
        client->reconnect_delay_ms = 0;
        client->reconnect_conflicts = 0;
        client->resuming = 1;
        return CM_OK;
    }
    if (!client->connected) return CM_NO_CHANGE;
    if (client->presented_frame && !cm_is_presented(client, now_ms)) {
        cm_invalidate(client);
        client->next_state_ms = 0;
    }
    if (now_ms >= client->next_state_ms) {
        result = cm_poll(client, now_ms);
        if (result < 0) return result;
    }
    if (!client->visible || client->state != CM_READY || !client->source_fresh) return CM_NO_CHANGE;
    if (!client->image_open) {
        result = cm_open_images(client, now_ms);
        if (result != CM_OK) return result;
    }
    if (now_ms < client->next_frame_ms) return CM_NO_CHANGE;
    if (client->frame_counter == UINT64_MAX) return cm_block(client, CM_PROTOCOL_ERROR, "Frame counter exhausted; restart the receiver.");
    writer = cm_writer_begin(path, sizeof(path));
    cm_put(&writer, CAREASY_API_PREFIX "frame?epoch=");
    cm_put_signed(&writer, client->epoch);
    cm_put(&writer, "&n=");
    cm_put_unsigned(&writer, now_ms);
    cm_put(&writer, "-");
    cm_put_unsigned(&writer, client->frame_counter + 1);
    if (writer.failed) return cm_block(client, CM_PROTOCOL_ERROR, "Frame request is too large.");
    result = cm_exchange(client, "GET", path, NULL, client->frame_buffer,
                         client->frame_capacity, &response, now_ms);
    if (result != CM_OK) return result;
    client->next_frame_ms = now_ms + 83;
    if (response.status == 204) return CM_NO_CHANGE;
    if (response.length < 4 || client->frame_buffer[0] != 0xff || client->frame_buffer[1] != 0xd8) return cm_block(client, CM_PROTOCOL_ERROR, "Phone did not return a JPEG frame.");
    ++client->frame_counter;
    client->frame.jpeg = client->frame_buffer;
    client->frame.length = response.length;
    client->frame.id = client->frame_counter;
    client->frame.generation = client->generation;
    client->frame.epoch = client->epoch;
    return CM_FRAME_AVAILABLE;
}

int cm_client_presented(cm_client *client, uint64_t generation, uint64_t frame_id, uint64_t now_ms)
{
    int first;
    if (!client || !client->connected || client->state != CM_READY || !client->visible || !client->source_fresh || !client->image_open ||
        generation != client->generation || !frame_id || frame_id < client->generation_first_frame || frame_id > client->frame_counter || frame_id <= client->presented_frame) return CM_STALE_INPUT;
    first = client->presented_frame == 0;
    client->presented_frame = frame_id;
    client->presented_at_ms = now_ms;
    client->presented_ids[client->presented_next] = frame_id;
    client->presented_times[client->presented_next] = now_ms;
    client->presented_next = (client->presented_next + 1) % CM_PRESENTED_HISTORY;
    if (client->presented_count < CM_PRESENTED_HISTORY) ++client->presented_count;
    if (first || !client->tick_valid) client->next_state_ms = 0;
    return CM_OK;
}

int cm_client_touch(cm_client *client, cm_touch_action action, int x_units, int y_units,
                    uint64_t generation, uint64_t frame_id, uint64_t now_ms)
{
    static const char *actions[] = { "down", "move", "up", "cancel" };
    char body[384];
    cm_writer writer;
    cm_http_response response;
    int valid = 1;
    int accepted;
    int result;
    if (!client || action < CM_TOUCH_DOWN || action > CM_TOUCH_CANCEL) return CM_INVALID_ARGUMENT;
    if (action != CM_TOUCH_CANCEL && (x_units < 0 || x_units > CM_COORD_SCALE || y_units < 0 || y_units > CM_COORD_SCALE)) return CM_INVALID_ARGUMENT;
    if (!client->connected || client->state != CM_READY || !client->visible || !client->source_fresh || !client->image_open || !client->tick_valid ||
        generation != client->generation || !cm_presented_recently(client, frame_id, now_ms) || !cm_is_presented(client, now_ms)) {
        if (generation == client->generation && client->finger_down && (action == CM_TOUCH_UP || action == CM_TOUCH_CANCEL)) {
            client->finger_down = 0;
            client->tick_valid = 0;
            client->next_state_ms = 0;
        }
        return CM_STALE_INPUT;
    }
    if ((action == CM_TOUCH_DOWN && client->finger_down) || (action != CM_TOUCH_DOWN && !client->finger_down)) return CM_STALE_INPUT;
    if (client->touch_sequence >= (uint64_t)INT64_MAX) return cm_block(client, CM_PROTOCOL_ERROR, "Touch counter exhausted; reconnect the receiver.");
    ++client->touch_sequence;
    writer = cm_writer_begin(body, sizeof(body));
    cm_view_body(&writer, client);
    cm_put(&writer, ",\"seq\":");
    cm_put_unsigned(&writer, client->touch_sequence);
    cm_put(&writer, ",\"tick\":");
    cm_put_signed(&writer, client->tick);
    cm_put(&writer, ",\"action\":\"");
    cm_put(&writer, actions[(int)action]);
    cm_put(&writer, "\",\"x\":");
    if (action == CM_TOUCH_CANCEL) cm_put(&writer, "null");
    else cm_put_coordinate(&writer, x_units);
    cm_put(&writer, ",\"y\":");
    if (action == CM_TOUCH_CANCEL) cm_put(&writer, "null");
    else cm_put_coordinate(&writer, y_units);
    cm_put(&writer, "}");
    if (writer.failed) return cm_block(client, CM_PROTOCOL_ERROR, "Touch request is too large.");
    result = cm_exchange(client, "POST", CAREASY_API_PREFIX "touch", body, client->json_buffer,
                         sizeof(client->json_buffer), &response, now_ms);
    if (result != CM_OK) return result;
    accepted = response.status == 200 && cm_read_boolean(client->json_buffer, response.length, "accepted", 0, &valid);
    if (!valid || !accepted) {
        cm_invalidate(client);
        client->next_state_ms = 0;
        cm_message(client, "Touch was not accepted; refreshing the displayed frame.");
        return CM_STALE_INPUT;
    }
    if (action == CM_TOUCH_DOWN) client->finger_down = 1;
    if (action == CM_TOUCH_UP || action == CM_TOUCH_CANCEL) client->finger_down = 0;
    return CM_OK;
}

int cm_client_set_visible(cm_client *client, int visible, uint64_t now_ms)
{
    if (!client) return CM_INVALID_ARGUMENT;
    visible = !!visible;
    if (client->visible == visible) return CM_OK;
    if (!visible && client->finger_down) cm_client_touch(client, CM_TOUCH_CANCEL, 0, 0, client->generation, client->presented_frame, now_ms);
    client->visible = visible;
    cm_invalidate(client);
    client->next_state_ms = 0;
    return CM_OK;
}

int cm_client_set_image_edge(cm_client *client, unsigned edge)
{
    if (!client || client->connected) return CM_INVALID_ARGUMENT;
    if (edge != 800 && edge != 960 && edge != 1280 && edge != 1600) return CM_INVALID_ARGUMENT;
    client->image_edge = edge;
    return CM_OK;
}

int cm_client_disconnect(cm_client *client)
{
    cm_http_response response;
    int result = CM_OK;
    if (!client || !client->request) return CM_INVALID_ARGUMENT;
    if (client->connected && client->token[0]) {
        result = cm_exchange(client, "POST", CAREASY_API_PREFIX "disconnect", "{}", client->json_buffer,
                             sizeof(client->json_buffer), &response, 0);
    }
    cm_invalidate(client);
    cm_zero(client->token, sizeof(client->token));
    cm_zero(client->json_buffer, sizeof(client->json_buffer));
    client->connected = 0;
    client->source_fresh = 0;
    client->reconnect_pending = 0;
    client->resuming = 0;
    client->reconnect_delay_ms = 0;
    client->reconnect_conflicts = 0;
    client->reconnect_at_ms = 0;
    client->state = CM_DISCONNECTED;
    cm_message(client, "Disconnected.");
    return result;
}

void cm_client_clear(cm_client *client)
{
    if (client) cm_zero(client, sizeof(*client));
}
