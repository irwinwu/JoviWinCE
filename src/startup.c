#include <windows.h>

int WINAPI WinMain(HINSTANCE instance, HINSTANCE previous, LPWSTR command_line, int show);

void WinMainCRTStartup(void)
{
    int result = WinMain(GetModuleHandleW(NULL), NULL, GetCommandLineW(), SW_SHOW);
    ExitThread((DWORD)result);
}
