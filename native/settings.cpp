#include "channel.h"
#include <commctrl.h>
#include <shellapi.h>
#include <dwmapi.h>
using namespace dock;
namespace {
HANDLE pipeHandle = INVALID_HANDLE_VALUE;
Prefs value;
bool changing = false;

bool exchange(Change action) {
    DWORD n = 0;
    Packet p{action, value};
    if (!WriteFile(pipeHandle, &p, sizeof(p), &n, nullptr) || n != sizeof(p))
        return false;
    ULONGLONG until = GetTickCount64() + 4000;
    for (;;) {
        if (!PeekNamedPipe(pipeHandle, nullptr, 0, nullptr, &n, nullptr))
            return false;
        if (n)
            break;
        if (GetTickCount64() >= until)
            return false;
        Sleep(8);
    }
    if (!ReadFile(pipeHandle, &p, sizeof(p), &n, nullptr) || n != sizeof(p) || !p.ok)
        return false;
    value = p.prefs;
    return true;
}
void fill(HWND h) {
    changing = true;
    SendDlgItemMessageW(h, 16, CB_SETCURSEL, int(value.finish), 0);
    SendDlgItemMessageW(h, 10, CB_SETCURSEL, value.quality, 0);
    SendDlgItemMessageW(h, 14, CB_SETCURSEL, value.monitors, 0);
    CheckDlgButton(h, 13, value.hide ? BST_CHECKED : BST_UNCHECKED);
    for (int id : {11, 12}) {
        int size = id == 11 ? value.size : value.zoom;
        SendDlgItemMessageW(h, id, TBM_SETRANGE, 0, id == 11 ? MAKELONG(36, 72) : MAKELONG(60, 112));
        SendDlgItemMessageW(h, id, TBM_SETPOS, TRUE, size);
        SetDlgItemInt(h, id + 10, size, FALSE);
    }
    changing = false;
}
INT_PTR CALLBACK dialog(HWND h, UINT msg, WPARAM w, LPARAM) {
    switch (msg) {
    case WM_INITDIALOG: {
        BOOL dark = FALSE;
        DwmSetWindowAttribute(h, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
        SendMessageW(h, WM_SETICON, ICON_SMALL,
                     LPARAM(LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1))));
        for (auto name : {L"悬浮", L"轻透玻璃", L"液态玻璃"})
            SendDlgItemMessageW(h, 16, CB_ADDSTRING, 0, LPARAM(name));
        for (auto name : {L"轻量", L"平衡", L"极致"})
            SendDlgItemMessageW(h, 10, CB_ADDSTRING, 0, LPARAM(name));
        for (auto name : {L"智能跟随", L"仅主屏", L"每屏独立"})
            SendDlgItemMessageW(h, 14, CB_ADDSTRING, 0, LPARAM(name));
        fill(h);
        SetForegroundWindow(h);
        return TRUE;
    }
    case WM_HSCROLL:
    case WM_COMMAND: {
        int id = msg == WM_HSCROLL ? 0 : LOWORD(w);
        if (changing)
            return TRUE;
        if (id == IDOK || id == IDCANCEL) {
            KillTimer(h, 1);
            if (id == IDOK && !exchange(Change::Save)) {
                MessageBoxW(h, L"未能保存设置，请检查配置目录是否可写。", L"MacDock", MB_ICONERROR);
                return TRUE;
            }
            if (id == IDCANCEL)
                exchange(Change::Cancel);
            EndDialog(h, id);
            return TRUE;
        }
        if (id == 15) {
            value = {};
            fill(h);
        } else if (msg == WM_HSCROLL || id == 13 ||
                   ((id == 10 || id == 14 || id == 16) && HIWORD(w) == CBN_SELCHANGE)) {
            value.finish = Finish(SendDlgItemMessageW(h, 16, CB_GETCURSEL, 0, 0));
            value.quality = int(SendDlgItemMessageW(h, 10, CB_GETCURSEL, 0, 0));
            value.monitors = int(SendDlgItemMessageW(h, 14, CB_GETCURSEL, 0, 0));
            value.hide = IsDlgButtonChecked(h, 13) == BST_CHECKED;
            value.size = int(SendDlgItemMessageW(h, 11, TBM_GETPOS, 0, 0));
            value.zoom = int(SendDlgItemMessageW(h, 12, TBM_GETPOS, 0, 0));
            if (value.zoom < value.size) {
                value.zoom = value.size;
                SendDlgItemMessageW(h, 12, TBM_SETPOS, TRUE, value.zoom);
            }
            SetDlgItemInt(h, 21, value.size, FALSE);
            SetDlgItemInt(h, 22, value.zoom, FALSE);
        } else
            return FALSE;
        SetTimer(h, 1, 35, nullptr);
        return TRUE;
    }
    case WM_TIMER:
        KillTimer(h, 1);
        if (!exchange(Change::Preview))
            EndDialog(h, IDCANCEL);
        return TRUE;
    case WM_CLOSE:
        SendMessageW(h, WM_COMMAND, IDCANCEL, 0);
        return TRUE;
    }
    return FALSE;
}
} // namespace
int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, LPWSTR cmd, int) {
    auto pid = wcstoul(cmd, nullptr, 10);
    if (!pid) {
        wchar_t path[32768]{};
        GetModuleFileNameW(nullptr, path, 32768);
        auto exe = fs::path(path).parent_path() / L"MacDock.exe";
        return INT_PTR(ShellExecuteW(nullptr, L"open", exe.c_str(), L"--settings", nullptr, SW_SHOWNORMAL)) >
                       32
                   ? 0
                   : 1;
    }
    pipeHandle = CreateFileW(pipeName(pid).c_str(), GENERIC_WRITE | GENERIC_READ, 0, nullptr, OPEN_EXISTING,
                             SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
    ULONG server = 0;
    if (pipeHandle == INVALID_HANDLE_VALUE || !GetNamedPipeServerProcessId(pipeHandle, &server) ||
        server != pid || !exchange(Change::Read))
        return 1;
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_BAR_CLASSES | ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&controls);
    auto result = DialogBoxW(instance, MAKEINTRESOURCEW(100), nullptr, dialog);
    CloseHandle(pipeHandle);
    return result == -1 ? 2 : 0;
}
