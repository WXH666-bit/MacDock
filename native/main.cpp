#include "app.h"
#include <ole2.h>
#include <roapi.h>
#include <cstdio>
using namespace dock;
int WINAPI wWinMain(HINSTANCE, HINSTANCE, LPWSTR cmd, int) {
    bool settings = !wcscmp(cmd, L"--settings");
    HANDLE single = CreateMutexW(nullptr, FALSE, L"Local\\MacDock2.Native");
    if (!single)
        return 1;
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND host = FindWindowW(hostClass, nullptr);
        if (host)
            PostMessageW(host, settingsMsg, 0, 0);
        return 0;
    }
    if (FAILED(OleInitialize(nullptr)))
        return 2;
    HRESULT ro = RoInitialize(RO_INIT_SINGLETHREADED);
    int result = 1;
    try {
        App app;
        app.create();
        if (settings)
            app.settings();
        result = app.run();
    } catch (const std::exception &ex) {
        MessageBoxA(nullptr, ex.what(), "MacDock", MB_ICONERROR);
    }
    if (SUCCEEDED(ro))
        RoUninitialize();
    OleUninitialize();
    CloseHandle(single);
    return result;
}
