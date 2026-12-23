#include <windows.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <stdio.h>
#include "wince_http.h"
#include "careasy_address.h"

typedef void *internet_handle;
typedef internet_handle (WINAPI *internet_open_fn)(LPCWSTR, DWORD, LPCWSTR, LPCWSTR, DWORD);
typedef internet_handle (WINAPI *internet_connect_fn)(internet_handle, LPCWSTR, WORD, LPCWSTR, LPCWSTR, DWORD, DWORD, DWORD);
typedef internet_handle (WINAPI *http_open_fn)(internet_handle, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR *, DWORD, DWORD);
typedef BOOL (WINAPI *http_send_fn)(internet_handle, LPCWSTR, DWORD, LPVOID, DWORD);
typedef BOOL (WINAPI *http_query_fn)(internet_handle, DWORD, LPVOID, LPDWORD, LPDWORD);
typedef BOOL (WINAPI *internet_read_fn)(internet_handle, LPVOID, DWORD, LPDWORD);
typedef BOOL (WINAPI *internet_option_fn)(internet_handle, DWORD, LPVOID, DWORD);
typedef BOOL (WINAPI *internet_close_fn)(internet_handle);

#define INTERNET_FLAG_KEEP_CONNECTION 0x00400000UL
#define INTERNET_FLAG_EXISTING_CONNECT 0x20000000UL

struct wince_http {
    HMODULE library;
    internet_open_fn open;
    internet_connect_fn connect;
    http_open_fn open_request;
    http_send_fn send_request;
    http_query_fn query;
    internet_read_fn read;
    internet_option_fn option;
    internet_close_fn close;
    internet_handle session;
    internet_handle connection;
    WCHAR host[32];
    WORD port;
    char host_text[16];
    char error[320];
    char error_stage[32];
    DWORD error_code;
    HANDLE log_file;
    WCHAR log_path[MAX_PATH];
    DWORD log_bytes;
    unsigned request_serial;
    DWORD request_bytes;
    long request_length;
    char request_version[8];
    DWORD request_started;
    DWORD frame_log_tick;
};

static FARPROC internet_symbol(HMODULE library, const char *name, const WCHAR *wide_name)
{
#ifdef _WIN32_WCE
    (void)name;
    return GetProcAddress(library, wide_name);
#else
    (void)wide_name;
    return GetProcAddress(library, name);
#endif
}

static int ascii_wide(WCHAR *output, size_t capacity, const char *text)
{
    size_t position = 0;
    if (!text || capacity == 0) return 0;
    while (text[position]) {
        unsigned char character = (unsigned char)text[position];
        if (character < 32 || character > 126 || position + 1 >= capacity) return 0;
        output[position] = character;
        ++position;
    }
    output[position] = 0;
    return 1;
}

static int append_header(WCHAR *output, size_t capacity, const char *text)
{
    size_t position = (size_t)lstrlenW(output);
    size_t index = 0;
    while (text[index]) {
        if (position + 1 >= capacity) return 0;
        output[position++] = (unsigned char)text[index++];
    }
    output[position] = 0;
    return 1;
}

static void http_failure(wince_http *client, const char *stage, const char *message, DWORD code)
{
    sprintf(client->error, "%s（%s，错误%lu）", message, stage, (unsigned long)code);
    memcpy(client->error_stage, stage, strlen(stage) + 1);
    client->error_code = code;
}

static const char *request_category(const char *path)
{
    static const char *categories[] = {"claim", "state", "start", "open", "touch", "disconnect", "frame"};
    unsigned index;
    if (!path || strncmp(path, CAREASY_API_PREFIX, sizeof(CAREASY_API_PREFIX) - 1)) return "invalid";
    path += sizeof(CAREASY_API_PREFIX) - 1;
    for (index = 0; index < sizeof(categories) / sizeof(categories[0]); ++index) {
        size_t length = strlen(categories[index]);
        if (!strncmp(path, categories[index], length) && (!path[length] || path[length] == '?')) return categories[index];
    }
    return "unknown";
}

static void request_log(wince_http *client, const char *method, const char *category,
                         const char *stage, DWORD error, DWORD status, size_t bytes)
{
    char line[384];
    DWORD written;
    DWORD tick = GetTickCount();
    int length;
    if (client->log_file == INVALID_HANDLE_VALUE || !client->log_file) return;
    length = sprintf(line, "build=0.7.4 tick=%lu elapsed_ms=%lu request=%u method=%s category=%s target=%s:%u stage=%s error=%lu http=%lu bytes=%lu request_bytes=%lu request_http=%s content_length=%ld\r\n",
                     (unsigned long)tick, (unsigned long)(tick - client->request_started), client->request_serial,
                     method, category, client->host_text, (unsigned)client->port, stage,
                     (unsigned long)error, (unsigned long)status, (unsigned long)bytes,
                     (unsigned long)client->request_bytes, client->request_version, client->request_length);
    if (client->log_bytes + (DWORD)length > 131072) {
        CloseHandle(client->log_file);
        client->log_file = CreateFileW(client->log_path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        client->log_bytes = 0;
        if (client->log_file == INVALID_HANDLE_VALUE) return;
    }
    written = 0;
    if (WriteFile(client->log_file, line, (DWORD)length, &written, NULL)) client->log_bytes += written;
}

void wince_http_set_log(wince_http *client, const unsigned short *path)
{
    size_t length;
    if (!client || !path) return;
    length = (size_t)lstrlenW(path);
    if (!length || length >= MAX_PATH) return;
    if (client->log_file != INVALID_HANDLE_VALUE && client->log_file) CloseHandle(client->log_file);
    memcpy(client->log_path, path, (length + 1) * sizeof(WCHAR));
    client->log_file = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    client->log_bytes = 0;
    request_log(client, "-", "session", client->error[0] ? client->error_stage : "ready", client->error_code, 0, 0);
}

int wince_http_valid_host(const char *host)
{
    cm_address address;
    return cm_address_parse(host, &address) && !strcmp(host, address.host);
}

static void request_metadata(wince_http *client, internet_handle operation)
{
    WCHAR request_headers[2048];
    DWORD size = sizeof(request_headers);
    DWORD content_length = 0;
    if (!operation) return;
    memset(request_headers, 0, sizeof(request_headers));
    if (client->query(operation, 22 | 0x80000000UL, request_headers, &size, NULL)) {
        size_t line_length = 0;
        request_headers[2047] = 0;
        while (line_length < 2047 && request_headers[line_length] &&
               request_headers[line_length] != L'\r' && request_headers[line_length] != L'\n') ++line_length;
        if (line_length >= 9 && request_headers[line_length - 9] == L' ') {
            const WCHAR *version = request_headers + line_length - 8;
            if (!wcsncmp(version, L"HTTP/1.1", 8)) memcpy(client->request_version, "1.1", 4);
            else if (!wcsncmp(version, L"HTTP/1.0", 8)) memcpy(client->request_version, "1.0", 4);
        }
    }
    memset(request_headers, 0, sizeof(request_headers));
    size = sizeof(content_length);
    if (client->query(operation, 5 | 0x20000000UL | 0x80000000UL, &content_length, &size, NULL) && content_length <= CM_JSON_CAPACITY) {
        client->request_length = (long)content_length;
    }
}

wince_http *wince_http_open(const char *host, unsigned port)
{
    wince_http *client;
    DWORD timeout;
    if (!wince_http_valid_host(host) || port != CAREASY_DEFAULT_PORT) return NULL;
    client = (wince_http *)calloc(1, sizeof(*client));
    if (!client) return NULL;
    client->log_file = INVALID_HANDLE_VALUE;
    client->request_started = GetTickCount();
    memcpy(client->request_version, "unknown", 8);
    client->request_length = -1;
    client->port = (WORD)port;
    memcpy(client->host_text, host, strlen(host) + 1);
    if (!ascii_wide(client->host, 32, host)) {
        free(client);
        return NULL;
    }
    client->library = LoadLibraryW(L"wininet.dll");
    if (!client->library) {
        http_failure(client, "LoadLibrary", "系统无法加载wininet.dll", GetLastError());
        return client;
    }
    client->open = (internet_open_fn)internet_symbol(client->library, "InternetOpenW", L"InternetOpenW");
    client->connect = (internet_connect_fn)internet_symbol(client->library, "InternetConnectW", L"InternetConnectW");
    client->open_request = (http_open_fn)internet_symbol(client->library, "HttpOpenRequestW", L"HttpOpenRequestW");
    client->send_request = (http_send_fn)internet_symbol(client->library, "HttpSendRequestW", L"HttpSendRequestW");
    client->query = (http_query_fn)internet_symbol(client->library, "HttpQueryInfoW", L"HttpQueryInfoW");
    client->read = (internet_read_fn)internet_symbol(client->library, "InternetReadFile", L"InternetReadFile");
    client->option = (internet_option_fn)internet_symbol(client->library, "InternetSetOptionW", L"InternetSetOptionW");
    if (!client->option) client->option = (internet_option_fn)internet_symbol(client->library, "InternetSetOption", L"InternetSetOption");
    client->close = (internet_close_fn)internet_symbol(client->library, "InternetCloseHandle", L"InternetCloseHandle");
    if (!client->open || !client->connect || !client->open_request || !client->send_request ||
        !client->query || !client->read || !client->option || !client->close) {
        http_failure(client, "GetProcAddress", "系统缺少必要的WinINet接口", 127);
        return client;
    }
    client->session = client->open(L"Jovi-WinCE/0.7.4", 1, NULL, NULL, 0);
    if (!client->session) {
        http_failure(client, "InternetOpen", "创建本地HTTP会话失败", GetLastError());
        return client;
    }
    timeout = 5000;
    if (!client->option(client->session, 2, &timeout, sizeof(timeout)) ||
        !client->option(client->session, 5, &timeout, sizeof(timeout)) ||
        !client->option(client->session, 6, &timeout, sizeof(timeout))) {
        DWORD code = GetLastError();
        client->close(client->session);
        client->session = NULL;
        http_failure(client, "SetTimeout", "系统无法设置HTTP超时", code);
        return client;
    }
    timeout = 0;
    client->option(client->session, 3, &timeout, sizeof(timeout));
    return client;
}

int wince_http_request(void *context, const cm_http_request *request,
                       unsigned char *body, size_t capacity,
                       cm_http_response *response)
{
    wince_http *client = (wince_http *)context;
    internet_handle connection = NULL;
    internet_handle operation = NULL;
    WCHAR method[8];
    WCHAR path[512];
    WCHAR headers[1400];
    WCHAR token[CM_TOKEN_CAPACITY];
    LPCWSTR accepted[] = {L"*/*", NULL};
    DWORD body_length = 0;
    DWORD status = 0;
    DWORD size = sizeof(status);
    DWORD received;
    DWORD started;
    const char *category;
    const char *method_text;
    DWORD flags = 0x80000000UL | 0x04000000UL | 0x00200000UL | 0x00040000UL |
                  0x00000200UL | INTERNET_FLAG_KEEP_CONNECTION | INTERNET_FLAG_EXISTING_CONNECT;
    size_t total = 0;
    unsigned char extra;
    int result = -1;
    if (!response) return -1;
    response->status = 0;
    response->length = 0;
    if (!client || !client->session || !request || !body || capacity == 0 || capacity > CM_FRAME_LIMIT) return -1;
    client->request_started = GetTickCount();
    client->error[0] = 0;
    client->error_stage[0] = 0;
    client->error_code = 0;
    client->request_bytes = 0;
    client->request_length = -1;
    memcpy(client->request_version, "unknown", 8);
    if (!request->method || (strcmp(request->method, "GET") && strcmp(request->method, "POST")) ||
        !request->path || strncmp(request->path, CAREASY_API_PREFIX, sizeof(CAREASY_API_PREFIX) - 1) ||
        !ascii_wide(method, 8, request->method) || !ascii_wide(path, 512, request->path)) {
        http_failure(client, "Validate", "本地媒体请求格式无效", 87);
        request_log(client, "-", "invalid", "Validate", 87, 0, 0);
        return -1;
    }
    category = request_category(request->path);
    method_text = !strcmp(request->method, "GET") ? "GET" : "POST";
    ++client->request_serial;
    request_log(client, method_text, category, "begin", 0, 0, 0);
    headers[0] = 0;
    if (!append_header(headers, 1400, "X-Careasy-Compat: 1\r\nCache-Control: no-store\r\n")) {
        http_failure(client, "Headers", "请求头超过长度限制", 122);
        goto cleanup;
    }
    if (request->json) {
        size_t json_length = strlen(request->json);
        if (json_length > CM_JSON_CAPACITY) {
            http_failure(client, "Validate", "请求内容超过长度限制", 122);
            goto cleanup;
        }
        body_length = (DWORD)json_length;
        client->request_bytes = body_length;
        if (!append_header(headers, 1400, "Content-Type: application/json\r\n")) {
            http_failure(client, "Headers", "请求头超过长度限制", 122);
            goto cleanup;
        }
    }
    if (request->bearer && *request->bearer) {
        if (!ascii_wide(token, CM_TOKEN_CAPACITY, request->bearer) ||
            !append_header(headers, 1400, "Authorization: Bearer ") ||
            !append_header(headers, 1400, request->bearer) ||
            !append_header(headers, 1400, "\r\n")) {
            http_failure(client, "Headers", "会话凭据格式无效", 87);
            goto cleanup;
        }
    }
    if (!client->connection) {
        client->connection = client->connect(client->session, client->host, client->port, NULL, NULL, 3, 0, 0);
    }
    connection = client->connection;
    if (!connection) {
        http_failure(client, "InternetConnect", "连接手机失败，请核对IP和热点", GetLastError());
        goto cleanup;
    }
    operation = client->open_request(connection, method, path, L"HTTP/1.1", NULL, accepted, flags, 0);
    if (!operation) {
        http_failure(client, "OpenRequest", "创建手机请求失败", GetLastError());
        goto cleanup;
    }
    if (!client->send_request(operation, headers, (DWORD)lstrlenW(headers),
                              (LPVOID)request->json, body_length)) {
        http_failure(client, "SendRequest", "发送请求失败或超时，请核对IP和热点", GetLastError());
        goto cleanup;
    }
    if (!client->query(operation, 19 | 0x20000000UL, &status, &size, NULL)) {
        http_failure(client, "QueryStatus", "读取HTTP状态失败", GetLastError());
        goto cleanup;
    }
    response->status = (int)status;
    if (status >= 300 && status < 400) {
        http_failure(client, "Redirect", "手机返回了不支持的重定向", 0);
        goto cleanup;
    }
    size = sizeof(body_length);
    if (client->query(operation, 5 | 0x20000000UL, &body_length, &size, NULL) && body_length > capacity) {
        http_failure(client, "ResponseSize", "手机响应超过缓冲区限制", 122);
        goto cleanup;
    }
    started = GetTickCount();
    for (;;) {
        DWORD available = (DWORD)(capacity - total);
        if (available > 16384) available = 16384;
        received = 0;
        if (!client->read(operation, available ? body + total : &extra, available ? available : 1, &received)) {
            http_failure(client, "ReadResponse", "读取手机响应失败", GetLastError());
            goto cleanup;
        }
        if (!received) break;
        if (!available || received > available) {
            http_failure(client, "ResponseSize", "手机响应超过缓冲区限制", 122);
            goto cleanup;
        }
        total += received;
        if ((DWORD)(GetTickCount() - started) > 10000) {
            http_failure(client, "ReadTimeout", "读取手机响应超时", 12002);
            goto cleanup;
        }
    }
    response->length = total;
    client->error[0] = 0;
    result = 0;
cleanup:
    if (result != 0 || status != 200 || strcmp(category, "frame") || !client->frame_log_tick ||
        (DWORD)(GetTickCount() - client->frame_log_tick) >= 2000) {
        if (!strcmp(category, "frame")) client->frame_log_tick = GetTickCount();
        request_metadata(client, operation);
        request_log(client, method_text, category, result == 0 ? "complete" : client->error_stage,
                    client->error_code, status, total);
    }
    memset(headers, 0, sizeof(headers));
    memset(token, 0, sizeof(token));
    if (operation) client->close(operation);
    if (result != 0 && client->connection) {
        client->close(client->connection);
        client->connection = NULL;
    }
    return result;
}

const char *wince_http_error(const wince_http *client)
{
    return client ? client->error : "无法分配HTTP会话内存";
}

void wince_http_close(wince_http *client)
{
    if (!client) return;
    if (client->log_file != INVALID_HANDLE_VALUE && client->log_file) CloseHandle(client->log_file);
    if (client->connection && client->close) client->close(client->connection);
    if (client->session && client->close) client->close(client->session);
    if (client->library) FreeLibrary(client->library);
    memset(client, 0, sizeof(*client));
    free(client);
}
