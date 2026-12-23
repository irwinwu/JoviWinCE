#ifndef WINCE_WIFI_H
#define WINCE_WIFI_H

#include <windows.h>

enum {
    WINCE_WIFI_FAILED = 0,
    WINCE_WIFI_READY = 1,
    WINCE_WIFI_CANCELLED = -1
};

int wince_wifi_prepare(HANDLE stop_event, const char *host,
                       DWORD timeout_ms, DWORD *error_code);

#endif
