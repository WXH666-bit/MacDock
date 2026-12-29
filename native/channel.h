#pragma once
#include "model.h"
#include <windows.h>
namespace dock {
enum class Change : int {
    Read,
    Preview,
    Save,
    Cancel
};
struct Packet {
    Change action;
    Prefs prefs;
    int ok = 1;
};
inline wstring pipeName(DWORD pid) {
    return L"\\\\.\\pipe\\MacDock2.Settings." + std::to_wstring(pid);
}
class Session {
    HANDLE pipe = INVALID_HANDLE_VALUE;
    HANDLE child = nullptr;
    DWORD pid = 0;
    bool connected = false;

  public:
    bool active() const { return child != nullptr; }
    DWORD processId() const { return pid; }
    void end() {
        if (pipe != INVALID_HANDLE_VALUE) {
            CloseHandle(pipe);
            pipe = INVALID_HANDLE_VALUE;
        }
        if (child) {
            CloseHandle(child);
            child = nullptr;
        }
        connected = false;
    }
    ~Session() { end(); }
    bool start(const fs::path &exe) {
        if (active()) {
            EnumWindows(
                [](HWND h, LPARAM p) -> BOOL {
                    DWORD id;
                    GetWindowThreadProcessId(h, &id);
                    if (id == DWORD(p) && IsWindowVisible(h)) {
                        ShowWindowAsync(h, SW_RESTORE);
                        SetForegroundWindow(h);
                        return FALSE;
                    }
                    return TRUE;
                },
                LPARAM(pid));
            return true;
        }
        auto server = GetCurrentProcessId();
        pipe = CreateNamedPipeW(pipeName(server).c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE,
                                PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_NOWAIT |
                                    PIPE_REJECT_REMOTE_CLIENTS,
                                1, 4096, 4096, 0, nullptr);
        if (pipe == INVALID_HANDLE_VALUE)
            return false;
        ConnectNamedPipe(pipe, nullptr);
        auto cmd = L"\"" + exe.wstring() + L"\" " + std::to_wstring(server);
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        PROCESS_INFORMATION pi{};
        if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup,
                            &pi)) {
            end();
            return false;
        }
        child = pi.hProcess;
        pid = pi.dwProcessId;
        CloseHandle(pi.hThread);
        AllowSetForegroundWindow(pid);
        return true;
    }
    template <class Apply> bool poll(Apply apply) {
        if (!active() || WaitForSingleObject(child, 0) == WAIT_OBJECT_0)
            return false;
        if (!connected) {
            if (!ConnectNamedPipe(pipe, nullptr) && GetLastError() != ERROR_PIPE_CONNECTED)
                return true;
            ULONG client = 0;
            if (!GetNamedPipeClientProcessId(pipe, &client) || client != pid)
                return false;
            connected = true;
        }
        DWORD bytes = 0;
        if (!PeekNamedPipe(pipe, nullptr, 0, nullptr, &bytes, nullptr))
            return false;
        if (!bytes)
            return true;
        Packet msg{};
        if (!ReadFile(pipe, &msg, sizeof(msg), &bytes, nullptr) || bytes != sizeof(msg))
            return false;
        msg.ok = apply(msg);
        return WriteFile(pipe, &msg, sizeof(msg), &bytes, nullptr) && bytes == sizeof(msg);
    }
};
} // namespace dock
