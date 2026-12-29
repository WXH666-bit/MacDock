#include "app.h"
#include <roapi.h>
#include <ole2.h>
#include <iostream>
#include <fstream>
#include <commctrl.h>
using namespace dock;
namespace {
App *app;
int phase = 0, retries = 0;
std::vector<HWND> windows;
std::string problem;
void assertThat(bool pass, const char *title) {
    if (!pass)
        throw std::runtime_error(title);
}
void command(HWND dialog, int id) {
    PostMessageW(dialog, WM_COMMAND, MAKEWPARAM(id, BN_CLICKED), LPARAM(GetDlgItem(dialog, id)));
}
void pumpTest() {
    if (++retries > 70)
        throw std::runtime_error("timeout");
    auto &v = *app->views.front();
    auto next = []() {
        std::cout << "phase " << phase << " passed" << std::endl;
        ++phase;
        retries = 0;
    };
    HWND dlg = FindWindowW(L"#32770", L"MacDock 设置");
    auto waitForSettings = [&]() {
        if (!dlg || !IsWindowVisible(dlg))
            return false;
        DWORD pid{};
        GetWindowThreadProcessId(dlg, &pid);
        return pid && pid == app->session.processId();
    };
    switch (phase) {
    case 0: {
        if (!app->gfx->loaded() || !v.shown || v.m.amount < 1)
            return;
        std::cout << "material=" << v.glass << " dpi=" << v.s.scale << " items=" << app->items.size()
                  << std::endl;
        assertThat(v.layout.slots.size() >= 3, "not enough icons");
        auto first = v.layout.slots[0], third = v.layout.slots[2];
        auto at = [&](float x) { return MAKELPARAM(v.s.px(x), v.s.px(v.layout.bottom - 10)); };
        auto old = app->items.front();
        SendMessageW(v.h, WM_LBUTTONDOWN, 0, at(first.x));
        SendMessageW(v.h, WM_MOUSEMOVE, MK_LBUTTON, at(third.x + 4));
        SendMessageW(v.h, WM_LBUTTONUP, 0, at(third.x + 4));
        assertThat(app->config.pins[2] == old, "drag");
        next();
        break;
    }
    case 1: {
        for (int i = 0; i < 3; i++) {
            auto title = L"MacDock test " + std::to_wstring(i);
            auto h = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"Static", title.c_str(),
                                     WS_POPUP | SS_CENTER | SS_CENTERIMAGE | WS_BORDER, 70 + 260 * i, 80, 245,
                                     140, nullptr, nullptr, nullptr, nullptr);
            assertThat(h != nullptr, "source window");
            ShowWindow(h, SW_SHOWNOACTIVATE);
            windows.push_back(h);
            app->catalog.windows.push_back({Id(h), Id(v.s.monitor), key(app->items[0]), title});
        }
        v.setHover(0);
        next();
        break;
    }
    case 2: {
        if (!v.preview.open())
            return;
        assertThat(v.preview.size() == 3, "tile count");
        std::cout << "DWM thumbnails=" << v.preview.live() << std::endl;
        DestroyWindow(windows.back());
        windows.pop_back();
        app->catalog.windows.pop_back();
        v.preview.refresh(app->catalog.matching(app->items[0], v.s.monitor));
        assertThat(v.preview.size() == 2, "window removed while preview visible");
        auto popup = FindWindowW(L"MacDock2.Previews", nullptr);
        DWORD pid = 0;
        GetWindowThreadProcessId(popup, &pid);
        assertThat(pid == GetCurrentProcessId(), "preview owner");
        SendMessageW(popup, WM_LBUTTONUP, 0, MAKELPARAM(v.s.px(55), v.s.px(60)));
        assertThat(!v.preview.open() && v.preview.live() == 0 && !IsWindow(popup), "unregister previews");
        if (GetForegroundWindow() == windows[0]) {
            v.click(0);
            phase = 12;
            retries = 0;
            return;
        }
        std::cout << "SKIP foreground activation denied by Windows" << std::endl;
        phase = 14;
        return;
    }
    case 12: {
        if (!IsIconic(windows[0]))
            return;
        v.click(0);
        next();
        break;
    }
    case 13: {
        if (IsIconic(windows[0]))
            return;
        auto slot = v.layout.slots.front();
        POINT p{v.s.px(slot.x), v.s.px(v.layout.bottom - 10)};
        ClientToScreen(v.h, &p);
        SendMessageW(v.h, WM_MOUSEWHEEL, MAKEWPARAM(0, -WHEEL_DELTA), MAKELPARAM(p.x, p.y));
        std::cout << "restored; wheel switched=" << (GetForegroundWindow() == windows[1]) << std::endl;
        next();
        break;
    }
    case 14: {
        v.setHover(-1);
        for (auto h : windows)
            DestroyWindow(h);
        windows.clear();
        app->catalog.windows.clear();
        app->settings();
        phase = 3;
        retries = 0;
        break;
    }
    case 3:
    case 5:
    case 7: {
        if (!waitForSettings())
            return;
        int q = phase == 7 ? 0 : 2;
        SendDlgItemMessageW(dlg, 10, CB_SETCURSEL, q, 0);
        PostMessageW(dlg, WM_COMMAND, MAKEWPARAM(10, CBN_SELCHANGE), LPARAM(GetDlgItem(dlg, 10)));
        next();
        break;
    }
    case 4:
    case 6:
    case 8: {
        if (!waitForSettings() || app->prefs.quality != (phase == 8 ? 0 : 2))
            return;
        if (phase != 8)
            command(dlg, phase == 4 ? IDCANCEL : IDOK);
        else {
            HANDLE ownTest = OpenProcess(PROCESS_TERMINATE, FALSE, app->session.processId());
            assertThat(ownTest && TerminateProcess(ownTest, 42), "test settings close");
            CloseHandle(ownTest);
        }
        next();
        break;
    }
    case 9:
    case 10:
    case 11: {
        if (app->session.active())
            return;
        Config saved;
        assertThat(loadConfig(app->file, saved), "config file");
        int expected = phase == 9 ? 1 : 2;
        assertThat(app->prefs.quality == expected && saved.prefs.quality == expected, "restore/apply");
        if (phase == 11) {
            std::cout << "PASS isolated app + preview + settings" << std::endl;
            PostQuitMessage(0);
        } else {
            app->settings();
            phase = phase == 9 ? 5 : 7;
            retries = 0;
        }
        break;
    }
    }
}
void CALLBACK tick(HWND, UINT, UINT_PTR, DWORD) {
    try {
        int before = phase;
        pumpTest();
        if (phase == before + 1 && (before == 4 || before == 6 || before == 8))
            phase = 9 + (before - 4) / 2;
    } catch (const std::exception &e) {
        problem = e.what();
        PostQuitMessage(1);
    }
}
} // namespace
int main() try {
    if (FindWindowW(hostClass, nullptr) || FindWindowW(L"#32770", L"MacDock 设置"))
        return 77;
    check(OleInitialize(nullptr));
    check(RoInitialize(RO_INIT_SINGLETHREADED));
    auto dir = fs::current_path() / (L"integration-" + std::to_wstring(GetCurrentProcessId()));
    assertThat(fs::create_directory(dir), "temp directory");
    int result;
    {
        App instance;
        app = &instance;
        app->testing = true;
        app->file = dir / L"dock.json";
        app->config.pins = defaults(true);
        app->create();
        auto timer = SetTimer(nullptr, 0, 120, tick);
        result = app->run();
        KillTimer(nullptr, timer);
        if (phase != 11 || !problem.empty()) {
            std::cerr << "FAIL phase " << phase << " " << problem << std::endl;
            return 1;
        }
        fs::remove(app->file);
        fs::remove(dir);
    }
    RoUninitialize();
    OleUninitialize();
    return result;
} catch (std::exception &e) {
    std::cerr << e.what();
    return 1;
}
