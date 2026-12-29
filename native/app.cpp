#include "app.h"
#include <shlobj.h>
#include <ole2.h>
namespace dock {
static HWND sink;
static std::set<HWND> tracked;
static void CALLBACK change(HWINEVENTHOOK, DWORD ev, HWND h, LONG obj, LONG child, DWORD, DWORD) {
    if (!sink || !h || obj != OBJID_WINDOW || child != CHILDID_SELF)
        return;
    if (ev == EVENT_OBJECT_DESTROY && !tracked.contains(h))
        return;
    if (ev >= EVENT_OBJECT_CREATE && ev != EVENT_OBJECT_DESTROY && GetAncestor(h, GA_ROOT) != h)
        return;
    if (ev == EVENT_OBJECT_LOCATIONCHANGE) {
        if (h != GetForegroundWindow()) {
            wchar_t cls[80]{};
            GetClassNameW(h, cls, 80);
            if (wcscmp(cls, L"Shell_TrayWnd") && wcscmp(cls, L"Shell_SecondaryTrayWnd"))
                return;
        }
    }
    PostMessageW(sink, scanMsg, 0, 0);
}
void App::tray(bool add) {
    NOTIFYICONDATAW n{};
    n.cbSize = sizeof(n);
    n.hWnd = host;
    n.uID = 1;
    n.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    n.uCallbackMessage = trayMsg;
    n.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1));
    wcscpy_s(n.szTip, L"MacDock 2");
    Shell_NotifyIconW(add ? NIM_ADD : NIM_DELETE, &n);
}
void App::notify(const wchar_t *message) {
    NOTIFYICONDATAW n{};
    n.cbSize = sizeof(n);
    n.hWnd = host;
    n.uID = 1;
    n.uFlags = NIF_INFO;
    wcscpy_s(n.szInfoTitle, L"MacDock");
    wcsncpy_s(n.szInfo, message, _TRUNCATE);
    n.dwInfoFlags = NIIF_WARNING;
    Shell_NotifyIconW(NIM_MODIFY, &n);
}
void App::create() {
    auto module = GetModuleHandleW(nullptr);
    WNDCLASSW wc{};
    wc.hInstance = module;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(module, MAKEINTRESOURCEW(1));
    wc.lpfnWndProc = App::proc;
    wc.lpszClassName = hostClass;
    RegisterClassW(&wc);
    wc.lpfnWndProc = View::proc;
    wc.lpszClassName = viewClass;
    RegisterClassW(&wc);
    host = CreateWindowExW(WS_EX_TOOLWINDOW, hostClass, L"MacDock 2", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr,
                           module, this);
    if (!host)
        throw std::runtime_error("Control window");
    if (!testing) {
        if (file.empty()) {
            PWSTR path{};
            check(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &path));
            file = fs::path(path) / L"MacDock2" / L"dock.json";
            CoTaskMemFree(path);
        }
        tray(true);
        if (!loadConfig(file, config)) {
            config.pins = defaults();
            readOnly = fs::exists(file);
            if (readOnly)
                notify(L"配置读取失败，保留原文件，本次使用临时布局。");
        }
        catalog.scan();
    }
    prefs = config.prefs;
    style.quality = prefs.quality;
    style.finish = prefs.finish;
    items = catalog.combined(config.pins);
    gfx = std::make_unique<Graphics>(host);
    updateScreens();
    if (testing)
        return;
    sink = host;
    for (const auto &win : catalog.windows)
        tracked.insert(HWND(win.handle));
    for (auto event : {EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND,
                       EVENT_SYSTEM_MOVESIZEEND, EVENT_OBJECT_SHOW, EVENT_OBJECT_HIDE, EVENT_OBJECT_DESTROY,
                       EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_NAMECHANGE}) {
        auto hook = SetWinEventHook(event, event, nullptr, change, 0, 0,
                                    WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
        if (hook)
            hooks.push_back(hook);
    }
    RAWINPUTDEVICE mouseDevice{1, 2, RIDEV_INPUTSINK, host};
    if (!RegisterRawInputDevices(&mouseDevice, 1, sizeof(mouseDevice)))
        throw std::runtime_error("Pointer tracking");
}
App::~App() {
    sink = nullptr;
    tracked.clear();
    for (auto h : hooks)
        UnhookWinEvent(h);
    views.clear();
    gfx.reset();
    if (host) {
        if (!testing)
            tray(false);
        DestroyWindow(host);
    }
}
void App::settings() {
    if (session.start(fs::path(modulePath()).parent_path() / L"MacDock.Settings.exe"))
        SetTimer(host, prefTimer, 20, nullptr);
    else
        notify(L"无法打开设置，请检查 MacDock.Settings.exe。");
}
bool App::packet(Packet &msg) {
    if (msg.action == Change::Read) {
        msg.prefs = prefs;
        return true;
    }
    if (msg.action == Change::Cancel) {
        toggle(config.prefs);
        return true;
    }
    if (!msg.prefs.valid())
        return false;
    if (msg.action == Change::Save) {
        auto edited = config;
        edited.prefs = msg.prefs;
        if (readOnly || !storeConfig(file, edited))
            return false;
        config.prefs = edited.prefs;
    } else if (msg.action != Change::Preview)
        return false;
    toggle(msg.prefs);
    return true;
}
void App::toggle(Prefs p) {
    if (prefs == p)
        return;
    prefs = p;
    style.quality = p.quality;
    style.finish = p.finish;
    for (auto &v : views)
        v->place(v->layout.start);
    sync();
}
void App::updateScreens() {
    auto all = screens();
    // Windows broadcasts unrelated settings changes too. Keep the swap chains
    // and settled animation state when the desktop geometry hasn't changed.
    bool unchanged =
        !all.empty() &&
        std::equal(all.begin(), all.end(), views.begin(), views.end(), [](const Screen &a, const auto &v) {
            const auto &b = v->s;
            return a.monitor == b.monitor && a.primary == b.primary && a.scale == b.scale && a.hz == b.hz &&
                   EqualRect(&a.work, &b.work) && EqualRect(&a.bounds, &b.bounds);
        });
    if (unchanged) {
        sync();
        return;
    }
    views.clear();
    if (all.empty()) {
        SetTimer(host, topologyTimer, 1000, nullptr);
        return;
    }
    if (std::none_of(all.begin(), all.end(), [&](auto &s) { return s.monitor == current; })) {
        current = all.front().monitor;
        for (auto &s : all)
            if (s.primary)
                current = s.monitor;
    }
    for (auto &s : all)
        views.push_back(std::make_unique<View>(*this, s));
    sync();
}
void App::sync() {
    for (auto &v : views) {
        v->active = useScreen(prefs.monitors, v->s.primary, v->s.monitor == current);
        v->visibility();
    }
}
void App::reload() {
    auto list = catalog.combined(config.pins);
    if (items != list) {
        items = std::move(list);
        for (auto &v : views)
            v->place(v->layout.start);
    }
    sync();
}
void App::scan() {
    scanning = false;
    if (tracking || std::any_of(views.begin(), views.end(), [](auto &v) { return v->held || v->dropping; })) {
        PostMessageW(host, scanMsg, 0, 0);
        return;
    }
    Catalog fresh;
    fresh.scan(&catalog);
    // Keep most recently activated windows first within the global list.
    std::map<Id, size_t> rank;
    for (auto &w : catalog.windows)
        rank.emplace(w.handle, rank.size());
    auto order = [&](Id id) {
        auto it = rank.find(id);
        return it == rank.end() ? rank.size() : it->second;
    };
    std::stable_sort(fresh.windows.begin(), fresh.windows.end(),
                     [&](const auto &a, const auto &b) { return order(a.handle) < order(b.handle); });
    HWND fg = GetForegroundWindow();
    auto pos = std::find_if(fresh.windows.begin(), fresh.windows.end(),
                            [fg](auto &w) { return w.handle == Id(fg); });
    if (pos != fresh.windows.end())
        std::rotate(fresh.windows.begin(), pos, pos + 1);
    if (fresh.windows != catalog.windows) {
        bool indicatorsChanged = catalog.apps != fresh.apps;
        catalog = std::move(fresh);
        tracked.clear();
        for (const auto &win : catalog.windows)
            tracked.insert(HWND(win.handle));
        reload();
        for (auto &v : views)
            if (v->preview.open() && v->hover >= 0)
                v->preview.refresh(catalog.matching(items[v->hover], v->s.monitor));
        if (indicatorsChanged)
            for (auto &v : views)
                if (v->wanted)
                    v->request();
    } else
        sync();
}
void App::mouse() {
    POINT p{};
    if (GetCursorPos(&p))
        for (auto &v : views)
            v->pointer(p);
}
bool App::save(std::vector<Item> pins) {
    auto edit = config;
    edit.pins = std::move(pins);
    if (readOnly || !storeConfig(file, edit)) {
        notify(L"无法保存 Dock，已保留原布局。");
        return false;
    }
    config = std::move(edit);
    reload();
    return true;
}
void App::context(View *view, int idx) {
    if (tracking)
        return;
    tracking = true;
    HMENU menu = CreatePopupMenu();
    auto entry = [&](int id, const wchar_t *name) { AppendMenuW(menu, MF_STRING, id, name); };
    bool pinned = idx >= 0 && idx < int(config.pins.size());
    if (view) {
        if (idx >= 0 && !items[idx].separator) {
            entry(1, L"打开");
            entry(2, L"新建窗口");
            entry(3, pinned ? L"从 Dock 移除" : L"保留在 Dock");
        } else if (pinned)
            entry(3, L"移除分隔线");
        entry(4, L"添加分隔线");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    }
    entry(5, L"MacDock 设置…");
    entry(6, L"退出 MacDock");
    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(host);
    int cmd =
        TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, pt.x, pt.y, host, nullptr);
    DestroyMenu(menu);
    PostMessageW(host, WM_NULL, 0, 0);
    auto pins = config.pins;
    switch (cmd) {
    case 1:
    case 2:
        view->click(idx, cmd == 2);
        break;
    case 3:
        if (pinned)
            pins.erase(pins.begin() + idx);
        else
            pins.push_back(items[idx]);
        save(std::move(pins));
        break;
    case 4:
        pins.insert(pinned ? pins.begin() + idx + 1 : pins.end(), Item::line());
        save(std::move(pins));
        break;
    case 5:
        settings();
        break;
    case 6:
        PostMessageW(host, WM_CLOSE, 0, 0);
        break;
    }
    tracking = false;
    sync();
    mouse();
}

LRESULT CALLBACK App::proc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    if (msg == WM_NCCREATE)
        SetWindowLongPtrW(h, GWLP_USERDATA, LONG_PTR(reinterpret_cast<CREATESTRUCTW *>(l)->lpCreateParams));
    auto a = reinterpret_cast<App *>(GetWindowLongPtrW(h, GWLP_USERDATA));
    if (!a || !a->host)
        return DefWindowProcW(h, msg, w, l);
    if (msg == a->taskbarMsg) {
        a->tray(true);
        SetTimer(h, topologyTimer, 200, nullptr);
        return 0;
    }
    switch (msg) {
    case WM_CLOSE:
        PostQuitMessage(0);
        return 0;
    case settingsMsg:
        a->settings();
        return 0;
    case WM_INPUT:
        a->mouse();
        break;
    case trayMsg:
        if (l == WM_LBUTTONUP)
            a->settings();
        if (l == WM_RBUTTONUP)
            a->context(nullptr, -1);
        return 0;
    case iconsReady:
        try {
            a->gfx->receive();
            for (auto &v : a->views)
                if (v->wanted)
                    v->request();
        } catch (const std::system_error &) {
            a->deviceLost = true;
        }
        return 0;
    case WM_SETTINGCHANGE:
    case WM_DISPLAYCHANGE:
    case WM_THEMECHANGED:
        SetTimer(h, topologyTimer, 200, nullptr);
        return 0;
    case scanMsg:
        if (!a->scanning) {
            a->scanning = true;
            SetTimer(h, scanTimer, 100, nullptr);
        }
        return 0;
    case WM_TIMER:
        if ((w == prefTimer || w == topologyTimer) &&
            std::any_of(a->views.begin(), a->views.end(), [](auto &v) { return v->held || v->dropping; }))
            return 0;
        if (w == scanTimer) {
            KillTimer(h, w);
            a->scan();
        }
        if (w == topologyTimer && !a->tracking) {
            KillTimer(h, w);
            bool day = lightTheme(), trans = transparent();
            if (day != a->style.light || trans != a->style.transparency) {
                a->style = {day, trans, a->prefs.quality, a->prefs.finish};
                for (auto &v : a->views)
                    v->place(v->layout.start);
            }
            a->updateScreens();
            if (!a->testing)
                PostMessageW(h, scanMsg, 0, 0);
        }
        if (w == prefTimer && !a->tracking && !a->session.poll([&](Packet &p) { return a->packet(p); })) {
            a->session.end();
            KillTimer(h, w);
            a->toggle(a->config.prefs);
        }
        return 0;
    }
    return DefWindowProcW(h, msg, w, l);
}
int App::run() {
    HANDLE timer =
        CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    if (!timer)
        throw std::runtime_error("Animation timer");
    bool retry = false;
    for (;;) {
        MSG msg;
        for (int n = 0; n < 128 && PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE); n++) {
            if (msg.message == WM_QUIT) {
                CloseHandle(timer);
                return int(msg.wParam);
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (deviceLost) {
            if (retry)
                throw std::runtime_error("Rendering device");
            retry = true;
            deviceLost = false;
            views.clear();
            gfx.reset();
            gfx = std::make_unique<Graphics>(host);
            updateScreens();
        }
        auto earliest = Clock::time_point::max();
        try {
            for (auto &v : views) {
                if (v->next != Clock::time_point{} && v->next <= Clock::now())
                    v->paint();
                if (v->next != Clock::time_point{})
                    earliest = std::min(earliest, v->next);
            }
            retry = false;
        } catch (const std::system_error &) {
            deviceLost = true;
            continue;
        }
        bool animate = earliest != Clock::time_point::max();
        if (animate) {
            auto delay =
                std::chrono::duration_cast<std::chrono::nanoseconds>(earliest - Clock::now()).count();
            if (delay <= 0)
                continue;
            LARGE_INTEGER due{};
            due.QuadPart = -std::max<long long>(1, delay / 100);
            SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE);
        }
        MsgWaitForMultipleObjectsEx(animate ? 1 : 0, &timer, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
    }
}
} // namespace dock
