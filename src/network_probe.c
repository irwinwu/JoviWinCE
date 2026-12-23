#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <string.h>
#include <wchar.h>
#include "network_probe.h"

#ifdef JOVI_PROBE_IPHLPAPI
#include <iphlpapi.h>
#endif

typedef struct {
    char *buffer;
    unsigned capacity;
    unsigned used;
    int truncated;
} probe_writer;

static void report_text(probe_writer *writer, const char *text) {
    while (*text && writer->used + 1 < writer->capacity) {
        writer->buffer[writer->used++] = *text++;
    }
    if (*text) writer->truncated = 1;
    writer->buffer[writer->used] = 0;
}

static void report_number(probe_writer *writer, unsigned long value) {
    char digits[24];
    unsigned count = 0;
    do {
        digits[count++] = (char)('0' + value % 10);
        value /= 10;
    } while (value && count < sizeof(digits));
    while (count) {
        char digit[2];
        digit[0] = digits[--count];
        digit[1] = 0;
        report_text(writer, digit);
    }
}

static void report_wide(probe_writer *writer, const WCHAR *text) {
    char converted[768];
    if (!text[0]) {
        report_text(writer, "-");
        return;
    }
    if (!WideCharToMultiByte(CP_UTF8, 0, text, -1, converted,
                             sizeof(converted), NULL, NULL)) {
        report_text(writer, "<name conversion unavailable>");
        return;
    }
    report_text(writer, converted);
}

static int read_registry_string(HKEY key, const WCHAR *name,
                                 WCHAR *value, unsigned count) {
    DWORD type = 0;
    DWORD size = count * sizeof(WCHAR);
    LONG result;
    value[0] = 0;
    result = RegQueryValueExW(key, name, NULL, &type, (LPBYTE)value, &size);
    if (result != ERROR_SUCCESS || (type != REG_SZ && type != REG_EXPAND_SZ)) {
        value[0] = 0;
        return 0;
    }
    value[count - 1] = 0;
    return 1;
}

static int network_label(const WCHAR *name) {
    static const char *terms[] = {
        "wifi", "wlan", "wzc", "ndis", "wireless",
        "zeroconfig", "365", "rtl", "rt28", "rt73", "mt76"
    };
    unsigned term;
    unsigned start;
    for (term = 0; term < sizeof(terms) / sizeof(terms[0]); ++term) {
        for (start = 0; name[start]; ++start) {
            unsigned offset = 0;
            while (terms[term][offset] && name[start + offset]) {
                WCHAR character = name[start + offset];
                if (character >= L'A' && character <= L'Z') character += L'a' - L'A';
                if (character != (WCHAR)terms[term][offset]) break;
                ++offset;
            }
            if (!terms[term][offset]) return 1;
        }
    }
    return 0;
}

static void report_libraries(probe_writer *writer) {
    static const WCHAR *libraries[] = {
        L"ws2.dll", L"ws2_32.dll", L"iphlpapi.dll", L"wzcsapi.dll",
        L"WifiAssistant.dll", L"DriverAPI.dll",
        L"wzcsvc.dll", L"ndis.dll", L"ndisuio.dll", L"netui.dll", L"wininet.dll"
    };
    unsigned index;
    report_text(writer, "System DLL files (presence does not prove an API or driver works):\r\n");
    for (index = 0; index < sizeof(libraries) / sizeof(libraries[0]); ++index) {
        WCHAR path[128];
        DWORD attributes;
        lstrcpyW(path, L"\\Windows\\");
        lstrcatW(path, libraries[index]);
        attributes = GetFileAttributesW(path);
        report_text(writer, "  ");
        report_wide(writer, libraries[index]);
        report_text(writer, attributes != INVALID_FILE_ATTRIBUTES ? " present\r\n" : " not visible\r\n");
    }
}

static void report_wireless_exports(probe_writer *writer) {
    static const WCHAR *names[] = {
        L"WZCEnumInterfaces", L"WZCQueryInterface", L"WZCSetInterface",
        L"WZCRefreshInterface", L"WZCDeleteIntfObj",
        L"WZCQueryInterfaceEx", L"WZCSetInterfaceEx"
    };
    HMODULE library = LoadLibraryW(L"\\Windows\\wzcsapi.dll");
    unsigned index;
    report_text(writer, "Wireless API exports (presence only; no wireless configuration APIs called):\r\n");
    if (!library) {
        report_text(writer, "  Cannot load wzcsapi.dll; error=");
        report_number(writer, GetLastError());
        report_text(writer, "\r\n");
        return;
    }
    for (index = 0; index < sizeof(names) / sizeof(names[0]); ++index) {
        report_text(writer, "  ");
        report_wide(writer, names[index]);
        report_text(writer, GetProcAddressW(library, names[index]) ? " exported\r\n" : " not exported\r\n");
    }
    FreeLibrary(library);
}

static void report_adapters(probe_writer *writer) {
    report_text(writer, "Current IPv4 adapters:\r\n");
#ifdef JOVI_PROBE_IPHLPAPI
    {
        typedef ULONG (WINAPI *get_adapters_fn)(PIP_ADAPTER_INFO, PULONG);
        HMODULE library = LoadLibraryW(L"\\Windows\\iphlpapi.dll");
        get_adapters_fn query;
        PIP_ADAPTER_INFO adapters;
        PIP_ADAPTER_INFO adapter;
        ULONG required = 0;
        ULONG result;
        unsigned count = 0;
        if (!library) {
            report_text(writer, "  IP Helper unavailable; error=");
            report_number(writer, GetLastError());
            report_text(writer, "\r\n");
            return;
        }
        query = (get_adapters_fn)GetProcAddressW(library, L"GetAdaptersInfo");
        if (!query) {
            report_text(writer, "  GetAdaptersInfo export unavailable\r\n");
            FreeLibrary(library);
            return;
        }
        result = query(NULL, &required);
        if (result != ERROR_BUFFER_OVERFLOW || required < sizeof(IP_ADAPTER_INFO) ||
            required > 1048576UL) {
            report_text(writer, "  Adapter size query result=");
            report_number(writer, result);
            report_text(writer, " bytes=");
            report_number(writer, required);
            report_text(writer, "\r\n");
            FreeLibrary(library);
            return;
        }
        adapters = (PIP_ADAPTER_INFO)LocalAlloc(LPTR, required);
        if (!adapters) {
            report_text(writer, "  Insufficient memory for adapter query\r\n");
            FreeLibrary(library);
            return;
        }
        result = query(adapters, &required);
        if (result != ERROR_SUCCESS) {
            report_text(writer, "  GetAdaptersInfo result=");
            report_number(writer, result);
            report_text(writer, "\r\n");
        } else {
            for (adapter = adapters; adapter && count < 32; adapter = adapter->Next, ++count) {
                PIP_ADDR_STRING address;
                unsigned address_count = 0;
                report_text(writer, "  ");
                report_text(writer, adapter->AdapterName);
                report_text(writer, " description=");
                report_text(writer, adapter->Description);
                report_text(writer, " DHCP=");
                report_text(writer, adapter->DhcpEnabled ? "yes" : "no");
                report_text(writer, "\r\n");
                for (address = &adapter->IpAddressList; address && address_count < 16;
                     address = address->Next, ++address_count) {
                    report_text(writer, "    IPv4=");
                    report_text(writer, address->IpAddress.String);
                    report_text(writer, " mask=");
                    report_text(writer, address->IpMask.String);
                    report_text(writer, "\r\n");
                }
                address_count = 0;
                for (address = &adapter->GatewayList; address && address_count < 16;
                     address = address->Next, ++address_count) {
                    report_text(writer, "    Gateway=");
                    report_text(writer, address->IpAddress.String);
                    report_text(writer, "\r\n");
                }
            }
        }
        LocalFree(adapters);
        FreeLibrary(library);
    }
#else
    report_text(writer, "  Unavailable in this build: target SDK IP Helper declarations not enabled\r\n");
#endif
}

static void report_active_drivers(probe_writer *writer) {
    HKEY root;
    DWORD index;
    LONG result;
    report_text(writer, "Active device registrations (not proof of Wi-Fi association):\r\n");
    result = RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"Drivers\\Active", 0, 0, &root);
    if (result != ERROR_SUCCESS) {
        report_text(writer, "  Registry unavailable; error=");
        report_number(writer, result);
        report_text(writer, "\r\n");
        return;
    }
    for (index = 0; index < 256; ++index) {
        WCHAR child[128];
        WCHAR device[128];
        WCHAR driver_key[256];
        WCHAR library[256];
        DWORD count = sizeof(child) / sizeof(child[0]);
        HKEY entry;
        HKEY config;
        result = RegEnumKeyExW(root, index, child, &count, NULL, NULL, NULL, NULL);
        if (result == ERROR_NO_MORE_ITEMS) break;
        if (result != ERROR_SUCCESS) continue;
        if (RegOpenKeyExW(root, child, 0, 0, &entry) != ERROR_SUCCESS) continue;
        read_registry_string(entry, L"Name", device, sizeof(device) / sizeof(device[0]));
        read_registry_string(entry, L"Key", driver_key, sizeof(driver_key) / sizeof(driver_key[0]));
        read_registry_string(entry, L"Dll", library, sizeof(library) / sizeof(library[0]));
        RegCloseKey(entry);
        if (!library[0] &&
            (!wcsncmp(driver_key, L"Drivers\\", 8) || !wcsncmp(driver_key, L"Comm\\", 5)) &&
            RegOpenKeyExW(HKEY_LOCAL_MACHINE, driver_key, 0, 0, &config) == ERROR_SUCCESS) {
            read_registry_string(config, L"Dll", library, sizeof(library) / sizeof(library[0]));
            RegCloseKey(config);
        }
        report_text(writer, "  device=");
        report_wide(writer, device);
        report_text(writer, " driver_key=");
        report_wide(writer, driver_key);
        report_text(writer, " dll=");
        report_wide(writer, library);
        report_text(writer, "\r\n");
    }
    RegCloseKey(root);
}

static void report_wireless_services(probe_writer *writer) {
    HKEY root;
    DWORD index;
    unsigned found = 0;
    LONG result;
    report_text(writer, "Network-related service registrations (not running-process status):\r\n");
    result = RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"Services", 0, 0, &root);
    if (result != ERROR_SUCCESS) {
        report_text(writer, "  Service registry unavailable; error=");
        report_number(writer, result);
        report_text(writer, "\r\n");
        return;
    }
    for (index = 0; index < 256; ++index) {
        WCHAR child[128];
        WCHAR library[256];
        WCHAR prefix[32];
        DWORD count = sizeof(child) / sizeof(child[0]);
        HKEY entry;
        result = RegEnumKeyExW(root, index, child, &count, NULL, NULL, NULL, NULL);
        if (result == ERROR_NO_MORE_ITEMS) break;
        if (result != ERROR_SUCCESS) continue;
        if (RegOpenKeyExW(root, child, 0, 0, &entry) != ERROR_SUCCESS) continue;
        read_registry_string(entry, L"Dll", library, sizeof(library) / sizeof(library[0]));
        read_registry_string(entry, L"Prefix", prefix, sizeof(prefix) / sizeof(prefix[0]));
        RegCloseKey(entry);
        if (!network_label(child) && !network_label(library) && !network_label(prefix)) continue;
        report_text(writer, "  name=");
        report_wide(writer, child);
        report_text(writer, " dll=");
        report_wide(writer, library);
        report_text(writer, " prefix=");
        report_wide(writer, prefix);
        report_text(writer, "\r\n");
        ++found;
    }
    if (!found) report_text(writer, "  No matching names (does not prove no wireless service exists)\r\n");
    RegCloseKey(root);
}

int network_probe_report(char *buffer, unsigned capacity) {
    probe_writer writer;
    const char marker[] = "\r\n[Report truncated]\r\n";
    if (!buffer || !capacity) return -1;
    writer.buffer = buffer;
    writer.capacity = capacity;
    writer.used = 0;
    writer.truncated = 0;
    buffer[0] = 0;
    report_text(&writer, "Jovi WinCE 0.7.2 read-only network report\r\nUptime milliseconds=");
    report_number(&writer, GetTickCount());
    report_text(&writer, "\r\nNo wireless profiles, passwords, keys or complete registry exports are collected.\r\n\r\n");
    report_libraries(&writer);
    report_wireless_exports(&writer);
    report_adapters(&writer);
    report_active_drivers(&writer);
    report_wireless_services(&writer);
    if (writer.truncated && capacity >= sizeof(marker)) {
        writer.used = capacity - sizeof(marker);
        buffer[writer.used] = 0;
        report_text(&writer, marker);
    }
    return (int)writer.used;
}
