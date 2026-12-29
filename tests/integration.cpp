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
HWND plateTest;
constexpr COLORREF blue = RGB(37, 107, 192);
LRESULT CALLBACK paintPlate(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg != WM_PAINT)
        return DefWindowProcW(h, msg, wp, lp);
    PAINTSTRUCT ps{};
    auto dc = BeginPaint(h, &ps);
    RECT r{};
    GetClientRect(h, &r);
    FillRect(dc, &r, HBRUSH(GetStockObject(BLACK_BRUSH)));
    r.left = r.right / 2;
    SetDCBrushColor(dc, blue);
    FillRect(dc, &r, HBRUSH(GetStockObject(DC_BRUSH)));
    EndPaint(h, &ps);
    return 0;
}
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
    case 0:
    case 15:
    case 16:
    case 17: {
        if (!app->gfx->loaded() || !v.shown || v.m.amount < 1)
            return;
        std::cout << "material=" << v.glass << " dpi=" << v.s.scale << " items=" << app->items.size()
                  << std::endl;
        assertThat(v.layout.slots.size() >= 3, "not enough icons");
        if (app->style.transparency) {
            DwmFlush();
            HDC screen = GetDC(nullptr);
            RECT r = v.rest;
            auto px = v.s.px(2);
            bool clear = true;
            for (auto x : {r.left + px, r.right - px})
                for (auto y : {r.top + px, r.bottom - px})
                    clear &= GetPixel(screen, x, y) == (x < (r.left + r.right)/2 ? RGB(0, 0, 0) : blue);
            auto fill = GetPixel(screen, (3*r.left + r.right) / 4, r.top + v.s.px(5));
            auto bright = GetPixel(screen, (r.left + 3*r.right) / 4, r.top + v.s.px(5));
            ReleaseDC(nullptr, screen);
            std::cout << "finish=" << int(app->prefs.finish) << " clear corners=" << clear
                      << " tint over black=" << int(GetRValue(fill)) << " blue=" << int(GetBValue(bright)) << std::endl;
            assertThat(clear && GetRValue(fill) < 100 && GetBValue(bright) > 130, "opaque rectangle or excessive tint");
            if (phase == 15)
                assertThat(!v.glass && fill == RGB(0,0,0) && bright == blue, "floating plate visible");
        }
        if (phase != 17) {
            auto prefs = app->prefs;
            prefs.finish = phase == 0 ? Finish::Floating : phase == 15 ? Finish::Liquid : Finish::Frosted;
            app->toggle(prefs);
            phase = phase == 0 ? 15 : phase + 1;
            return;
        }
        phase = 0;
        DestroyWindow(plateTest);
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
        SendDlgItemMessageW(dlg, 16, CB_SETCURSEL, phase == 7 ? 0 : 2, 0);
        PostMessageW(dlg, WM_COMMAND, MAKEWPARAM(16, CBN_SELCHANGE), LPARAM(GetDlgItem(dlg, 16)));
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
        assertThat(app->style.finish == (phase == 8 ? Finish::Floating : Finish::Liquid), "preview style");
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
        assertThat(int(app->style.finish) == expected && int(saved.prefs.finish) == expected, "style restore/apply");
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
        // Known background underneath the actual DWM-composited surface, including the four corners.
        WNDCLASSW black{};
        black.lpfnWndProc = paintPlate;
        black.hInstance = GetModuleHandleW(nullptr);
        black.lpszClassName = L"MacDock.TestBackground";
        black.hbrBackground = HBRUSH(GetStockObject(BLACK_BRUSH));
        RegisterClassW(&black);
        plateTest = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOPMOST | WS_EX_TOOLWINDOW, black.lpszClassName,
                                    L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, black.hInstance, nullptr);
        assertThat(plateTest != nullptr, "test background");
        app->create();
        auto& view = *app->views.front();
        auto r = view.rest;
        SetWindowPos(plateTest, view.h, r.left - 30, r.top - 30, r.right - r.left + 60, r.bottom - r.top + 60,
                     SWP_NOACTIVATE | SWP_SHOWWINDOW);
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
