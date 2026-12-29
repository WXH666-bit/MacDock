#include "app.h"
#include <windowsx.h>
#include <ole2.h>
#include <numbers>
namespace dock {
enum {
    Delay = 1,
    PreviewDelay,
    Wake,
    Retract
};
class FileDrop final : public IDropTarget {
    ULONG refs = 1;
    View &v;
    bool allowed = false;

  public:
    explicit FileDrop(View &view) : v(view) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void **result) override {
        *result = nullptr;
        if (id != IID_IUnknown && id != IID_IDropTarget)
            return E_NOINTERFACE;
        *result = this;
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
    ULONG STDMETHODCALLTYPE Release() override {
        auto n = --refs;
        if (!n)
            delete this;
        return n;
    }
    static FORMATETC format() { return {CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL}; }
    HRESULT STDMETHODCALLTYPE DragEnter(IDataObject *data, DWORD state, POINTL p, DWORD *effect) override {
        auto fmt = format();
        allowed = SUCCEEDED(data->QueryGetData(&fmt));
        return DragOver(state, p, effect);
    }
    HRESULT STDMETHODCALLTYPE DragOver(DWORD, POINTL p, DWORD *effect) override {
        *effect &= allowed ? DROPEFFECT_COPY : DROPEFFECT_NONE;
        if (*effect) {
            v.dropping = true;
            v.setHover(-1);
            v.m.insertion = v.target((p.x - v.base.left) / v.s.scale);
            v.request();
        }
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE DragLeave() override {
        v.dropping = false;
        v.m.insertion = -1;
        v.request();
        v.visibility();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Drop(IDataObject *data, DWORD, POINTL p, DWORD *effect) override {
        auto fmt = format();
        STGMEDIUM st{};
        *effect = DROPEFFECT_NONE;
        if (allowed && SUCCEEDED(data->GetData(&fmt, &st))) {
            v.drop(HDROP(st.hGlobal), v.target((p.x - v.base.left) / v.s.scale));
            ReleaseStgMedium(&st);
            *effect = DROPEFFECT_COPY;
        }
        return DragLeave();
    }
};
View::View(App &a, Screen screen) : app(a), s(screen) {
    auto ex = WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST;
    back = CreateWindowExW(ex | WS_EX_TRANSPARENT, L"Static", L"", WS_POPUP, 0, 0, 1, 1, nullptr, nullptr,
                           GetModuleHandleW(nullptr), nullptr);
    h = CreateWindowExW(ex | WS_EX_NOREDIRECTIONBITMAP, viewClass, L"MacDock", WS_POPUP, 0, 0, 1, 1, nullptr,
                        nullptr, GetModuleHandleW(nullptr), this);
    if (!h || !back)
        throw std::runtime_error("Dock window");
    auto drop = new FileDrop(*this);
    auto hr = RegisterDragDrop(h, drop);
    drop->Release();
    if (FAILED(hr))
        app.notify(L"当前无法接收文件拖放。");
    m.amount = 0;
    place();
}
View::~View() {
    RevokeDragDrop(h);
    surface = {};
    DestroyWindow(h);
    DestroyWindow(back);
}
void View::place(int first) {
    setHover(-1);
    m.cursor = -1;
    m.clicked = -1;
    m.pressed = -1;
    m.drag = -1;
    m.insertion = -1;
    layout.reset(app.items, app.prefs, (s.work.right - s.work.left) / s.scale, first);
    int w = s.px(layout.width), ht = s.px(layout.height);
    int left = (s.work.left + s.work.right - w) / 2;
    base = {left, s.work.bottom - ht, left + w, s.work.bottom};
    auto b = layout.bar();
    rest = {left + s.px(b.l), base.top + s.px(b.t), left + s.px(b.r), base.top + s.px(b.b)};
    clip = {};
    SetWindowPos(h, HWND_TOPMOST, left, base.top, w, ht, SWP_NOACTIVATE);
    if (app.prefs.quality && app.style.transparency) {
        MARGINS margin{-1};
        DwmExtendFrameIntoClientArea(back, &margin);
        BOOL dark = !app.style.light;
        DwmSetWindowAttribute(back, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
        auto type = DWMSBT_TRANSIENTWINDOW;
        glass = SUCCEEDED(DwmSetWindowAttribute(back, DWMWA_SYSTEMBACKDROP_TYPE, &type, sizeof(type)));
        int bw = rest.right - rest.left, bh = rest.bottom - rest.top, radius = s.px(42);
        SetWindowRgn(back, CreateRoundRectRgn(0, 0, bw + 1, bh + 1, radius, radius), FALSE);
        SetWindowPos(back, h, rest.left, rest.top, bw, bh, SWP_NOACTIVATE);
    } else
        glass = false;
    ShowWindow(back, SW_HIDE);
    request();
}
void View::request() {
    if (next == Clock::time_point{})
        next = Clock::now();
}
void View::paint() {
    auto now = Clock::now();
    float step = 1.f / s.hz;
    float dt = last == Clock::time_point{}
                   ? step
                   : std::min(2 * step, std::chrono::duration<float>(now - last).count());
    last = now;
    next = {};
    if (!wanted && !shown)
        return;
    bool animating = layout.animate(m.cursor, dt);
    if (m.insertion < 0)
        m.insertionX = -1;
    else {
        auto goal = layout.gap(m.insertion);
        if (m.insertionX < 0 || std::abs(goal - m.insertionX) < .1f)
            m.insertionX = goal;
        else {
            m.insertionX += (goal - m.insertionX) * (1 - std::exp(-dt * 38));
            animating = true;
        }
    }
    if (m.clicked >= 0) {
        auto progress = float(GetTickCount64() - bounce) / 360.f;
        if (progress >= 1) {
            m.clicked = -1;
            m.bounce = 0;
        } else {
            m.bounce = std::sin(progress * std::numbers::pi_v<float>) * 11.f;
            animating = true;
        }
    }
    float amount = wanted ? 1.f : 0.f;
    m.amount += (amount - m.amount) * (1 - std::exp(-dt * 28));
    if (std::abs(amount - m.amount) < .004f)
        m.amount = amount;
    else
        animating = true;
    if (m.amount == 0) {
        ShowWindow(h, SW_HIDE);
        ShowWindow(back, SW_HIDE);
        shown = false;
        return;
    }
    int w = base.right - base.left, ht = base.bottom - base.top;
    app.gfx->resize(surface, h, w, ht);
    auto b = layout.bar();
    RECT area{s.px(b.l) - 4, s.px(b.t) - 4, s.px(b.r) + 4, ht};
    if (m.cursor >= 0 || m.drag >= 0 || animating || m.label >= 0)
        area = {0, 0, w, ht};
    if (!EqualRect(&area, &clip)) {
        clip = area;
        SetWindowRgn(h, CreateRectRgnIndirect(&area), FALSE);
    }
    bool bg = glass && m.amount == 1;
    if (bg != bool(IsWindowVisible(back))) {
        if (bg)
            SetWindowPos(back, h, 0, 0, 0, 0, SWP_SHOWWINDOW | SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOSIZE);
        else
            ShowWindow(back, SW_HIDE);
    }
    app.gfx->draw(surface, layout, app.style, m, app.items, app.catalog, s.scale, bg);
    ++app.paints;
    if (animating)
        ++app.animated;
    if (!shown) {
        ShowWindow(h, SW_SHOWNOACTIVATE);
        shown = true;
    }
    if (animating)
        next = now + std::chrono::duration_cast<Clock::duration>(std::chrono::duration<float>(step));
}
void View::visibility() {
    auto fg = GetForegroundWindow();
    if (MonitorFromWindow(fg, MONITOR_DEFAULTTONULL) != s.monitor) {
        fg = nullptr;
        for (auto &w : app.catalog.windows)
            if (w.screen == Id(s.monitor) && !IsIconic(HWND(w.handle))) {
                fg = HWND(w.handle);
                break;
            }
    }
    bool full = covers(fg, s);
    bool task = taskbarOpen(s);
    blocked = full || task;
    RECT shared{}, f = frame(fg);
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    bool desktop = fg == GetShellWindow() || fg == GetDesktopWindow();
    wchar_t cls[80]{};
    GetClassNameW(fg, cls, 80);
    desktop |= !wcscmp(cls, L"WorkerW") || !wcscmp(cls, L"Progman");
    bool overlaps =
        !desktop && pid != GetCurrentProcessId() && !IsIconic(fg) && IntersectRect(&shared, &rest, &f);
    bool visible =
        active &&
        Visibility{app.prefs.hide && overlaps, full, task, engaged() || app.tracking, revealed}.show();
    if (app.testing)
        visible = active;
    if (!visible && blocked && (shown || preview.open())) {
        setHover(-1);
        m.amount = 0;
        shown = false;
        ShowWindow(back, SW_HIDE);
        ShowWindow(h, SW_HIDE);
    }
    if (wanted == visible)
        return;
    wanted = visible;
    if (!wanted) {
        revealed = false;
        setHover(-1);
        m.cursor = -1;
        if (blocked || !active) {
            m.amount = 0;
            shown = false;
            ShowWindow(back, SW_HIDE);
            ShowWindow(h, SW_HIDE);
        }
    }
    request();
}

void View::setHover(int index) {
    if (hover == index && index >= 0)
        return;
    KillTimer(h, Delay);
    KillTimer(h, PreviewDelay);
    hover = index;
    preview.close();
    m.label = -1;
    if (index >= 0 && !app.items[index].separator) {
        SetTimer(h, Delay, 150, nullptr);
        SetTimer(h, PreviewDelay, 350, nullptr);
    }
    request();
}
int View::target(float pos) const {
    return std::min(layout.boundary(pos), int(app.config.pins.size()));
}
void View::pointer(POINT p) {
    x = (p.x - base.left) / s.scale;
    y = (p.y - base.top) / s.scale;
    auto b = layout.bar();
    bool trigger = p.x >= rest.left && p.x < rest.right && p.y >= s.work.bottom - s.px(17) &&
                   p.y < s.work.bottom - (s.bounds.bottom - s.work.bottom <= s.px(5) ? s.px(6) : 0);
    if (!blocked && trigger && (!wanted || !active) && (app.prefs.monitors != 1 || s.primary)) {
        if (!dwelling) {
            dwelling = true;
            SetTimer(h, Wake, (GetAsyncKeyState(VK_LBUTTON) & 0x8000) ? 35 : 165, nullptr);
        }
    } else if (dwelling) {
        KillTimer(h, Wake);
        dwelling = false;
    }
    if (!wanted || held || dropping || app.tracking)
        return;
    bool in = x >= b.l - 4 && x <= b.r + 4 &&
              y >= ((m.cursor >= 0) ? layout.bottom - layout.peak - 6 : b.t - 3) && y <= layout.height;
    if (!in && preview.containsPoint(p))
        return;
    if (!in) {
        if (m.cursor >= 0 || hover >= 0) {
            m.cursor = -1;
            setHover(-1);
        }
        if (revealed && !retracting) {
            retracting = true;
            SetTimer(h, Retract, 280, nullptr);
        }
        return;
    }
    if (retracting)
        KillTimer(h, Retract);
    retracting = false;
    auto idx = layout.hit(x, y);
    float cursor = idx < -1 ? -1 : x;
    if (m.cursor != cursor) {
        m.cursor = cursor;
        request();
    }
    if (hover != idx)
        setHover(idx);
}
void View::click(int i, bool middle) {
    if (i == -2 || i == -3) {
        if (i == -2 && layout.start)
            place(std::max(0, layout.start - std::max(1, layout.next - layout.start)));
        if (i == -3 && layout.next < int(app.items.size()))
            place(layout.next);
        return;
    }
    if (i < 0 || i >= int(app.items.size()) || app.items[i].separator)
        return;
    auto item = app.items[i];
    auto list = app.catalog.matching(item, s.monitor);
    setHover(-1);
    if (list.empty() || middle) {
        if (launch(item, h)) {
            m.clicked = i;
            bounce = GetTickCount64();
            request();
        } else
            app.notify(L"无法启动应用，请检查目标文件。");
    } else {
        auto win = HWND(list.front());
        if (!IsWindow(win)) {
            PostMessageW(app.host, scanMsg, 0, 0);
            return;
        }
        if (GetForegroundWindow() == win && MonitorFromWindow(win, MONITOR_DEFAULTTONULL) == s.monitor)
            ShowWindowAsync(win, SW_MINIMIZE);
        else
            activate(win);
    }
}
void View::drop(HDROP data, int at) {
    auto pins = app.config.pins;
    for (UINT i = 0; i < DragQueryFileW(data, 0xffffffff, nullptr, 0); ++i) {
        wchar_t buf[32768]{};
        if (!DragQueryFileW(data, i, buf, 32768))
            continue;
        auto item = resolve(buf);
        if (!item)
            continue;
        if (std::none_of(pins.begin(), pins.end(),
                         [&](auto &e) { return key(e) == key(*item) && e.args == item->args; }))
            pins.insert(pins.begin() + at++, *item);
    }
    if (pins != app.config.pins)
        app.save(std::move(pins));
}
void View::move(int dx, int dy) {
    if (!held || !insertable(press))
        return;
    if (m.drag < 0 && std::abs(dx - down.x) + std::abs(dy - down.y) < s.px(5))
        return;
    m.drag = press;
    m.dragX = dx / s.scale;
    m.insertion = target(m.dragX);
    request();
}
LRESULT CALLBACK View::proc(HWND h, UINT msg, WPARAM w, LPARAM l) {
    if (msg == WM_NCCREATE)
        SetWindowLongPtrW(h, GWLP_USERDATA, LONG_PTR(reinterpret_cast<CREATESTRUCTW *>(l)->lpCreateParams));
    auto ptr = reinterpret_cast<View *>(GetWindowLongPtrW(h, GWLP_USERDATA));
    if (!ptr || !ptr->h)
        return DefWindowProcW(h, msg, w, l);
    auto &v = *ptr;
    auto &app = v.app;
    int dx = GET_X_LPARAM(l), dy = GET_Y_LPARAM(l);
    auto index = [&]() { return v.layout.hit(dx / v.s.scale, dy / v.s.scale); };
    switch (msg) {
    case WM_NCHITTEST: {
        POINT pt{dx, dy};
        ScreenToClient(h, &pt);
        auto x = pt.x / v.s.scale, y = pt.y / v.s.scale;
        if (!v.held && !v.layout.bar().contains(x, y) && v.layout.hit(x, y) == -1)
            return HTTRANSPARENT;
        return HTCLIENT;
    }
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_ERASEBKGND:
        return 1;
    case WM_CLOSE:
        PostMessageW(app.host, WM_CLOSE, 0, 0);
        return 0;
    case WM_MOUSEMOVE:
        v.move(dx, dy);
        if (!v.held)
            app.mouse();
        return 0;
    case WM_LBUTTONDOWN:
        v.press = index();
        v.m.pressed = v.press;
        v.down = {dx, dy};
        v.setHover(-1);
        v.held = true;
        SetCapture(h);
        return 0;
    case WM_LBUTTONUP: {
        if (!v.held)
            return 0;
        auto press = v.press, drag = v.m.drag, to = v.m.insertion;
        v.held = false;
        v.m.drag = v.m.insertion = v.m.pressed = -1;
        ReleaseCapture();
        v.request();
        if (drag >= 0) {
            auto pins = app.config.pins;
            movePin(pins, drag, to);
            app.save(std::move(pins));
        } else if (press == index())
            v.click(press);
        v.visibility();
        return 0;
    }
    case WM_CAPTURECHANGED:
        if (v.held) {
            v.held = false;
            v.m.drag = v.m.insertion = v.m.pressed = -1;
            v.request();
        }
        return 0;
    case WM_MBUTTONUP:
        v.click(index(), true);
        return 0;
    case WM_RBUTTONUP:
        v.setHover(-1);
        app.context(&v, index());
        return 0;
    case WM_MOUSEWHEEL: {
        POINT p{dx, dy};
        ScreenToClient(h, &p);
        dx = p.x;
        dy = p.y;
        int i = index();
        if (i >= 0) {
            auto list = app.catalog.matching(app.items[i], v.s.monitor);
            auto id = v.wheel.step(list, Id(GetForegroundWindow()), GET_WHEEL_DELTA_WPARAM(w) > 0 ? -1 : 1,
                                   GetTickCount64());
            if (id)
                activate(HWND(id));
        }
        return 0;
    }
    case WM_TIMER: {
        KillTimer(h, w);
        if (w == Wake) {
            if (!v.dwelling)
                return 0;
            v.dwelling = false;
            for (auto &other : app.views)
                if (other->engaged() || app.tracking)
                    return 0;
            if (v.blocked)
                return 0;
            v.revealed = true;
            app.current = v.s.monitor;
            app.sync();
            app.mouse();
        } else if (w == Retract) {
            if (!v.retracting)
                return 0;
            v.retracting = false;
            v.revealed = false;
            v.visibility();
        } else if (v.hover >= 0 && v.hover < int(app.items.size()) && v.wanted) {
            if (w == Delay)
                v.m.label = v.hover;
            if (w == PreviewDelay) {
                auto ids = app.catalog.matching(app.items[v.hover], v.s.monitor);
                if (!ids.empty()) {
                    auto &slot = v.layout.slots[v.hover - v.layout.start];
                    POINT pt{v.base.left + v.s.px(slot.x),
                             v.base.top + v.s.px(v.layout.bottom - slot.size - 9)};
                    v.preview.show(v.s, pt, ids, app.catalog);
                    v.m.label = -1;
                }
            }
            v.request();
        }
        return 0;
    }
    case WM_DPICHANGED:
        SetTimer(app.host, topologyTimer, 160, nullptr);
        return 0;
    }
    return DefWindowProcW(h, msg, w, l);
}
} // namespace dock
