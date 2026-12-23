#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <iphlpapi.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#include "wince_wifi.h"

typedef struct {
    LPWSTR guid;
} wzc_intf_key;

typedef struct {
    DWORD count;
    wzc_intf_key *items;
} wzc_intf_table;

typedef DWORD (WINAPI *wzc_enum_interfaces_fn)(LPWSTR, wzc_intf_table *);
typedef ULONG (WINAPI *get_adapters_info_fn)(PIP_ADAPTER_INFO, PULONG);
typedef void (__cdecl *wifi_assistant_callback_fn)(void);
typedef int (__cdecl *wifi_assistant_init_fn)(wifi_assistant_callback_fn, void *);
typedef int (__cdecl *wifi_assistant_write_config_fn)(int, int *);
typedef int (__cdecl *wifi_assistant_uninit_fn)(void);

static HANDLE open_wifi_log(void)
{
    WCHAR path[MAX_PATH];
    DWORD length = GetModuleFileNameW(NULL, path, MAX_PATH);
    DWORD position;
    if (!length || length >= MAX_PATH) return INVALID_HANDLE_VALUE;
    position = length;
    while (position && path[position - 1] != L'\\' && path[position - 1] != L'/') --position;
    if (position + 9 >= MAX_PATH) return INVALID_HANDLE_VALUE;
    lstrcpyW(path + position, L"wifi.log");
    return CreateFileW(path, FILE_APPEND_DATA, FILE_SHARE_READ, NULL,
                       OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
}

static void log_wifi(HANDLE log, const char *text)
{
    DWORD written;
    size_t length;
    if (!log || log == INVALID_HANDLE_VALUE || !text) return;
    length = strlen(text);
    if (length) WriteFile(log, text, (DWORD)length, &written, NULL);
    WriteFile(log, "\r\n", 2, &written, NULL);
}

static void log_wifi_status(HANDLE log, const char *stage, DWORD status)
{
    char line[160];
    sprintf(line, "tick=%lu stage=%s status=%lu", (unsigned long)GetTickCount(),
            stage, (unsigned long)status);
    log_wifi(log, line);
}

static int parse_ipv4(const char *text, ULONG *address)
{
    ULONG value = 0;
    unsigned part;
    const char *position = text;
    if (!text || !address) return 0;
    for (part = 0; part < 4; ++part) {
        unsigned octet = 0;
        unsigned digits = 0;
        while (*position >= '0' && *position <= '9') {
            octet = octet * 10U + (unsigned)(*position - '0');
            if (octet > 255U) return 0;
            ++digits;
            ++position;
        }
        if (!digits || (part < 3 && *position != '.') || (part == 3 && *position)) return 0;
        value = (value << 8) | octet;
        if (part < 3) ++position;
    }
    *address = value;
    return 1;
}

static int contains_wireless_name(const char *text)
{
    static const char target[] = "netrtwlanu1";
    unsigned position;
    unsigned index;
    if (!text) return 0;
    for (position = 0; text[position]; ++position) {
        for (index = 0; target[index] && text[position + index]; ++index) {
            char character = text[position + index];
            if (character >= 'A' && character <= 'Z') character += 'a' - 'A';
            if (character != target[index]) break;
        }
        if (!target[index]) return 1;
    }
    return 0;
}

static int adapter_has_route(HMODULE ip_helper, const char *host, DWORD *error_code)
{
    get_adapters_info_fn query;
    PIP_ADAPTER_INFO adapters;
    PIP_ADAPTER_INFO adapter;
    ULONG required = 0;
    ULONG status;
    ULONG host_address;
    if (!parse_ipv4(host, &host_address)) {
        if (error_code) *error_code = ERROR_INVALID_PARAMETER;
        return 0;
    }
    query = (get_adapters_info_fn)GetProcAddressW(ip_helper, L"GetAdaptersInfo");
    if (!query) {
        if (error_code) *error_code = GetLastError();
        return 0;
    }
    status = query(NULL, &required);
    if (status != ERROR_BUFFER_OVERFLOW || required < sizeof(IP_ADAPTER_INFO) || required > 1048576UL) {
        if (error_code) *error_code = status;
        return 0;
    }
    adapters = (PIP_ADAPTER_INFO)LocalAlloc(LPTR, required);
    if (!adapters) {
        if (error_code) *error_code = ERROR_NOT_ENOUGH_MEMORY;
        return 0;
    }
    status = query(adapters, &required);
    if (status != ERROR_SUCCESS) {
        if (error_code) *error_code = status;
        LocalFree(adapters);
        return 0;
    }
    for (adapter = adapters; adapter; adapter = adapter->Next) {
        PIP_ADDR_STRING address;
        if (!contains_wireless_name(adapter->AdapterName) &&
            !contains_wireless_name(adapter->Description)) continue;
        for (address = &adapter->IpAddressList; address; address = address->Next) {
            ULONG ip_address;
            ULONG mask;
            if (!parse_ipv4(address->IpAddress.String, &ip_address) ||
                !parse_ipv4(address->IpMask.String, &mask) || !ip_address || !mask) continue;
            if ((ip_address & mask) == (host_address & mask)) {
                LocalFree(adapters);
                return 1;
            }
        }
    }
    LocalFree(adapters);
    if (error_code) *error_code = ERROR_NOT_FOUND;
    return 0;
}

static void __cdecl wifi_assistant_event(void)
{
}

static HMODULE load_wifi_assistant(HANDLE log)
{
    static const WCHAR *paths[] = {
        L"\\ResidentFlash\\4ssystem\\4SService\\WifiAssistant.dll",
        L"\\NANDFlash\\4ssystem\\4SService\\WifiAssistant.dll",
        L"\\HardDisk\\4ssystem\\4SService\\WifiAssistant.dll",
        L"\\4ssystem\\4SService\\WifiAssistant.dll",
        L"\\Windows\\WifiAssistant.dll",
        L"WifiAssistant.dll"
    };
    WCHAR path[MAX_PATH];
    DWORD length = GetModuleFileNameW(NULL, path, MAX_PATH);
    DWORD position;
    unsigned index;
    HMODULE library;
    if (length && length < MAX_PATH) {
        position = length;
        while (position && path[position - 1] != L'\\' && path[position - 1] != L'/') --position;
        if (position + 19 < MAX_PATH) {
            lstrcpyW(path + position, L"WifiAssistant.dll");
            library = LoadLibraryW(path);
            if (library) {
                log_wifi(log, "wifi_assistant_loaded=app_directory");
                return library;
            }
        }
    }
    for (index = 0; index < sizeof(paths) / sizeof(paths[0]); ++index) {
        library = LoadLibraryW(paths[index]);
        if (library) {
            char line[160];
            sprintf(line, "wifi_assistant_loaded=candidate_%u", index);
            log_wifi(log, line);
            return library;
        }
    }
    log_wifi_status(log, "wifi_assistant_not_found", GetLastError());
    return NULL;
}

static int request_saved_wifi(HANDLE log, DWORD *error_code)
{
    static const WCHAR init_export[] = L"?Init@CWifiSettingAdapter@@SAHP6AXPAXW4eWfEventType@@UtagWfParam_t@@@Z0@Z";
    static const WCHAR write_export[] = L"?WriteWifiConfig@CWifiSettingAdapter@@SAHW4emWifiType@@PAH@Z";
    static const WCHAR uninit_export[] = L"?UnInit@CWifiSettingAdapter@@SAHXZ";
    HMODULE library = load_wifi_assistant(log);
    wifi_assistant_init_fn initialize;
    wifi_assistant_write_config_fn write_config;
    wifi_assistant_uninit_fn uninitialize;
    int initialized;
    int state = -1;
    int query_result;
    int enable_result = 0;
    if (!library) {
        if (error_code) *error_code = GetLastError();
        return 0;
    }
    initialize = (wifi_assistant_init_fn)GetProcAddressW(library, init_export);
    write_config = (wifi_assistant_write_config_fn)GetProcAddressW(library, write_export);
    uninitialize = (wifi_assistant_uninit_fn)GetProcAddressW(library, uninit_export);
    if (!initialize || !write_config || !uninitialize) {
        DWORD status = GetLastError();
        log_wifi_status(log, "wifi_assistant_exports", status);
        FreeLibrary(library);
        if (error_code) *error_code = status;
        return 0;
    }
    initialized = initialize(wifi_assistant_event, NULL);
    log_wifi_status(log, "wifi_assistant_init", (DWORD)initialized);
    if (!initialized) {
        FreeLibrary(library);
        if (error_code) *error_code = ERROR_NOT_SUPPORTED;
        return 0;
    }
    query_result = write_config(-1, &state);
    log_wifi_status(log, "wifi_assistant_config_query", (DWORD)query_result);
    {
        char line[80];
        sprintf(line, "wifi_assistant_profile_state=%d", state);
        log_wifi(log, line);
    }
    if (state == 1) {
        log_wifi(log, "wifi_assistant_profile_enabled");
    } else {
        enable_result = write_config(1, NULL);
        log_wifi_status(log, "wifi_assistant_enable_saved_profile", (DWORD)enable_result);
    }
    uninitialize();
    FreeLibrary(library);
    if (error_code) *error_code = ERROR_SUCCESS;
    return 1;
}

static void log_wzc_interfaces(HANDLE log)
{
    HMODULE library = LoadLibraryW(L"\\Windows\\wzcsapi.dll");
    wzc_enum_interfaces_fn enumerate;
    wzc_intf_table table;
    DWORD status;
    DWORD index;
    if (!library) library = LoadLibraryW(L"wzcsapi.dll");
    if (!library) {
        status = GetLastError();
        log_wifi_status(log, "load_wzcsapi", status);
        return;
    }
    enumerate = (wzc_enum_interfaces_fn)GetProcAddressW(library, L"WZCEnumInterfaces");
    if (!enumerate) {
        log_wifi_status(log, "wzc_enum_export_missing", GetLastError());
        FreeLibrary(library);
        return;
    }
    memset(&table, 0, sizeof(table));
    status = enumerate(NULL, &table);
    log_wifi_status(log, "enum_interfaces", status);
    if (status != ERROR_SUCCESS || !table.items || !table.count || table.count > 32) {
        if (table.count > 32) log_wifi_status(log, "too_many_wzc_interfaces", table.count);
        if (table.items) LocalFree(table.items);
        FreeLibrary(library);
        return;
    }
    for (index = 0; index < table.count; ++index) {
        WCHAR wide_guid[128];
        char narrow_guid[128];
        char line[160];
        unsigned position = 0;
        if (!table.items[index].guid) continue;
        while (position + 1 < sizeof(wide_guid) / sizeof(wide_guid[0]) &&
               table.items[index].guid[position]) {
            wide_guid[position] = table.items[index].guid[position];
            ++position;
        }
        wide_guid[position] = 0;
        for (position = 0; position + 1 < sizeof(narrow_guid) && wide_guid[position]; ++position) {
            narrow_guid[position] = wide_guid[position] <= 127 ? (char)wide_guid[position] : '?';
        }
        narrow_guid[position] = 0;
        sprintf(line, "wzc_guid=%s", narrow_guid);
        log_wifi(log, line);
    }
    LocalFree(table.items);
    FreeLibrary(library);
}

int wince_wifi_prepare(HANDLE stop_event, const char *host,
                       DWORD timeout_ms, DWORD *error_code)
{
    HANDLE log = open_wifi_log();
    HMODULE ip_helper;
    DWORD last_error = ERROR_SUCCESS;
    DWORD started = GetTickCount();
    int ready;
    log_wifi(log, "wait_for_saved_profile begin");
    ip_helper = LoadLibraryW(L"\\Windows\\iphlpapi.dll");
    if (!ip_helper) ip_helper = LoadLibraryW(L"iphlpapi.dll");
    if (!ip_helper) {
        last_error = GetLastError();
        log_wifi_status(log, "load_iphlpapi", last_error);
        if (error_code) *error_code = last_error;
        if (log && log != INVALID_HANDLE_VALUE) CloseHandle(log);
        return WINCE_WIFI_FAILED;
    }
    ready = adapter_has_route(ip_helper, host, &last_error);
    if (ready) {
        log_wifi(log, "existing_wlan_route ready");
        FreeLibrary(ip_helper);
        if (error_code) *error_code = ERROR_SUCCESS;
        if (log && log != INVALID_HANDLE_VALUE) CloseHandle(log);
        return WINCE_WIFI_READY;
    }
    log_wifi_status(log, "existing_wlan_route", last_error);
    log_wzc_interfaces(log);
    request_saved_wifi(log, &last_error);
    while ((DWORD)(GetTickCount() - started) < timeout_ms) {
        DWORD wait_result;
        if (stop_event && stop_event != INVALID_HANDLE_VALUE) {
            wait_result = WaitForSingleObject(stop_event, 500);
            if (wait_result == WAIT_OBJECT_0) {
                log_wifi(log, "wait_for_saved_profile cancelled");
                FreeLibrary(ip_helper);
                if (log && log != INVALID_HANDLE_VALUE) CloseHandle(log);
                return WINCE_WIFI_CANCELLED;
            }
        } else {
            Sleep(500);
        }
        if (adapter_has_route(ip_helper, host, &last_error)) {
            log_wifi(log, "saved_profile_route ready");
            FreeLibrary(ip_helper);
            if (error_code) *error_code = ERROR_SUCCESS;
            if (log && log != INVALID_HANDLE_VALUE) CloseHandle(log);
            return WINCE_WIFI_READY;
        }
    }
    log_wifi_status(log, "saved_profile_timeout", last_error);
    FreeLibrary(ip_helper);
    if (error_code) *error_code = ERROR_TIMEOUT;
    if (log && log != INVALID_HANDLE_VALUE) CloseHandle(log);
    return WINCE_WIFI_FAILED;
}
