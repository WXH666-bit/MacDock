#pragma once
#include "model.h"
#include <windows.h>
#include <dwmapi.h>
#include <wrl/client.h>
#include <map>
#include <optional>
#include <set>
namespace dock {
using Microsoft::WRL::ComPtr;
struct Screen {
    HMONITOR monitor;
    RECT bounds, work;
    bool primary;
    float scale;
    int hz;
    int px(float v) const { return int(std::round(v * scale)); }
};
std::vector<Screen> screens();
bool covers(HWND h, const Screen &s);
bool taskbarOpen(const Screen &s);
RECT frame(HWND h);
wstring key(const Item &);
std::optional<Item> resolve(const fs::path &);
std::vector<Item> defaults(bool demo = false);
bool launch(const Item &, HWND parent);
void activate(HWND);
struct Catalog {
    std::vector<Window> windows;
    std::map<wstring, Item> apps;
    void scan(const Catalog *previous = nullptr);
    std::vector<Item> combined(const std::vector<Item> &pins) const;
    std::vector<Id> matching(const Item &i, HMONITOR mon) const { return ordered(windows, key(i), Id(mon)); }
};
struct Pixels {
    UINT width = 0, height = 0;
    std::vector<uint32_t> data;
    Box content;
};
Pixels extract(const Item &, int);
bool lightTheme();
bool transparent();
wstring modulePath();
constexpr UINT settingsMsg = WM_APP + 31;
} // namespace dock
