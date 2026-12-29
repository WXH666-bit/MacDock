#include "preview.h"
#include <windowsx.h>
namespace dock {
bool Preview::containsPoint(POINT p) const {
    if (!popup)
        return false;
    RECT r{};
    GetWindowRect(popup, &r);
    InflateRect(&r, px(5), px(10));
    r.bottom += px(52);
    return PtInRect(&r, p);
}
void Preview::close() {
    sources.clear();
    directory = nullptr;
    page(0);
}
void Preview::refresh(std::vector<Id> ids) {
    if (!open() || std::is_permutation(ids.begin(), ids.end(), sources.begin(), sources.end()))
        return;
    sources = std::move(ids);
    page(offset < sources.size() ? offset : 0);
}
void Preview::show(const Screen &s, POINT anchor, std::vector<Id> ids, const Catalog &catalog) {
    screen = s;
    origin = anchor;
    directory = &catalog;
    sources = std::move(ids);
    page(0);
}
void Preview::page(size_t first) {
    for (auto &t : tiles)
        if (t.thumbnail)
            DwmUnregisterThumbnail(t.thumbnail);
    tiles.clear();
    if (popup)
        DestroyWindow(popup);
    popup = nullptr;
    hovered = -1;
    offset = first;
    if (sources.empty() || !directory)
        return;
    auto &ids = sources;
    const auto &catalog = *directory;
    auto &s = screen;
    POINT anchor = origin;
    scale = s.scale;
    WNDCLASSW cls{};
    cls.hInstance = GetModuleHandleW(nullptr);
    cls.lpszClassName = L"MacDock2.Previews";
    cls.hCursor = LoadCursor(nullptr, IDC_ARROW);
    cls.lpfnWndProc = proc;
    RegisterClassW(&cls);
    int maxWidth = s.work.right - s.work.left - px(24);
    int cols = std::min(int(ids.size()), std::max(1, maxWidth / px(200)));
    int rows = std::min((int(ids.size()) + cols - 1) / cols,
                        std::max(1, int(anchor.y - s.work.top - px(20)) / px(148)));
    int tw = std::min(px(226), (maxWidth - px(10)) / cols), th = px(146);
    int w = tw * cols + px(10), h = th * rows + px(10);
    int left = std::clamp(int(anchor.x) - w / 2, int(s.work.left) + px(8), int(s.work.right) - w - px(8));
    popup =
        CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_TOPMOST, cls.lpszClassName, L"窗口预览",
                        WS_POPUP, left, anchor.y - h, w, h, nullptr, nullptr, cls.hInstance, this);
    if (!popup)
        return;
    DWM_WINDOW_CORNER_PREFERENCE round = DWMWCP_ROUND;
    DwmSetWindowAttribute(popup, DWMWA_WINDOW_CORNER_PREFERENCE, &round, sizeof(round));
    capacity = size_t(cols) * rows;
    for (int i = 0; i < int(std::min(ids.size() - offset, capacity)); ++i) {
        HWND source = HWND(ids[offset + i]);
        if (!IsWindow(source))
            continue;
        auto it = std::find_if(catalog.windows.begin(), catalog.windows.end(),
                               [source](auto &a) { return a.handle == Id(source); });
        if (it == catalog.windows.end())
            continue;
        int x = px(5) + tw * (i % cols), y = px(5) + th * (i / cols);
        Tile tile{source, {x, y, x + tw, y + th}, it->title};
        if (SUCCEEDED(DwmRegisterThumbnail(popup, source, &tile.thumbnail))) {
            SIZE natural{};
            if (SUCCEEDED(DwmQueryThumbnailSourceSize(tile.thumbnail, &natural)) && natural.cx > 0 &&
                natural.cy > 0) {
                double k = std::min(double(tw - px(20)) / natural.cx, double(th - px(42)) / natural.cy);
                int a = int(k * natural.cx), b = int(k * natural.cy);
                int l = x + (tw - a) / 2, t = y + (th - px(25) - b) / 2;
                DWM_THUMBNAIL_PROPERTIES props{};
                props.dwFlags = DWM_TNP_RECTDESTINATION | DWM_TNP_VISIBLE | DWM_TNP_OPACITY;
                props.fVisible = TRUE;
                props.opacity = 255;
                props.rcDestination = {l, t, l + a, t + b};
                if (FAILED(DwmUpdateThumbnailProperties(tile.thumbnail, &props))) {
                    DwmUnregisterThumbnail(tile.thumbnail);
                    tile.thumbnail = nullptr;
                }
            } else {
                DwmUnregisterThumbnail(tile.thumbnail);
                tile.thumbnail = nullptr;
            }
        }
        tiles.push_back(tile);
    }
    if (tiles.empty()) {
        close();
        return;
    }
    ShowWindow(popup, SW_SHOWNOACTIVATE);
}
void Preview::paint() {
    PAINTSTRUCT p{};
    auto dc = BeginPaint(popup, &p);
    RECT rc{};
    GetClientRect(popup, &rc);
    bool light = lightTheme();
    auto fill = [&](RECT r, COLORREF color) {
        SetDCBrushColor(dc, color);
        FillRect(dc, &r, HBRUSH(GetStockObject(DC_BRUSH)));
    };
    fill(rc, light ? RGB(245, 246, 250) : RGB(34, 36, 42));
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, light ? RGB(33, 35, 41) : RGB(247, 247, 250));
    auto f = CreateFontW(-px(12), 0, 0, 0, 500, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0,
                         L"Microsoft YaHei UI");
    auto old = SelectObject(dc, f);
    for (int i = 0; i < int(tiles.size()); i++) {
        auto &t = tiles[i];
        auto r = t.rect;
        if (i == hovered)
            fill(r, light ? RGB(217, 229, 249) : RGB(62, 70, 88));
        if (!t.thumbnail) {
            HICON icon = (HICON)GetClassLongPtrW(t.source, GCLP_HICON);
            DrawIconEx(dc, (r.left + r.right - px(40)) / 2, r.top + px(42),
                       icon ? icon : LoadIcon(nullptr, IDI_APPLICATION), px(40), px(40), 0, nullptr,
                       DI_NORMAL);
        }
        r.top = r.bottom - px(28);
        InflateRect(&r, -px(6), 0);
        DrawTextW(dc, t.title.c_str(), -1, &r,
                  DT_SINGLELINE | DT_VCENTER | DT_CENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
    }
    SelectObject(dc, old);
    DeleteObject(f);
    EndPaint(popup, &p);
}
LRESULT CALLBACK Preview::proc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE)
        SetWindowLongPtrW(h, GWLP_USERDATA, LONG_PTR(reinterpret_cast<CREATESTRUCTW *>(lp)->lpCreateParams));
    auto self = reinterpret_cast<Preview *>(GetWindowLongPtrW(h, GWLP_USERDATA));
    if (self && self->popup) {
        if (msg == WM_PAINT) {
            self->paint();
            return 0;
        }
        if (msg == WM_MOUSEWHEEL && self->sources.size() > self->capacity) {
            bool up = GET_WHEEL_DELTA_WPARAM(wp) > 0;
            if (up && self->offset)
                self->page(self->offset - self->capacity);
            else if (!up && self->offset + self->capacity < self->sources.size())
                self->page(self->offset + self->capacity);
            return 0;
        }
        if (msg == WM_MOUSEACTIVATE)
            return MA_NOACTIVATE;
        if (msg == WM_MOUSEMOVE || msg == WM_LBUTTONUP) {
            POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            int i = 0;
            for (auto &t : self->tiles) {
                if (PtInRect(&t.rect, p)) {
                    if (msg == WM_LBUTTONUP) {
                        HWND source = t.source;
                        self->close();
                        activate(source);
                        return 0;
                    }
                    if (self->hovered != i) {
                        self->hovered = i;
                        InvalidateRect(h, nullptr, FALSE);
                    }
                    return 0;
                }
                ++i;
            }
        }
    }
    return DefWindowProcW(h, msg, wp, lp);
}
} // namespace dock
