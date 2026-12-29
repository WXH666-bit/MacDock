#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace dock {
using std::wstring;
namespace fs = std::filesystem;
enum class Finish : int { Floating, Frosted, Liquid };
struct Prefs {
    int quality = 1, size = 52, zoom = 84, hide = 1, monitors = 0;
    Finish finish = Finish::Frosted;
    bool valid() const;
    bool operator==(const Prefs &) const = default;
};
struct Item {
    wstring name, path, args, icon;
    int iconIndex = 0;
    bool separator = false;
    static Item line() {
        Item i;
        i.separator = true;
        return i;
    }
    bool operator==(const Item &) const = default;
};
struct Config {
    Prefs prefs;
    std::vector<Item> pins;
    bool operator==(const Config &) const = default;
};
bool loadConfig(const fs::path &, Config &);
bool storeConfig(const fs::path &, const Config &);
void movePin(std::vector<Item> &pins, int from, int boundary);

struct Box {
    float l = 0, t = 0, r = 0, b = 0;
    float width() const { return r - l; }
    float height() const { return b - t; }
    float cx() const { return (l + r) / 2; }
    bool contains(float x, float y) const { return x >= l && x < r && y >= t && y < b; }
};
struct Slot {
    int index;
    bool line;
    float rest, base, x, size;
    Box rect(float bottom) const { return {x - size / 2, bottom - size, x + size / 2, bottom}; }
};
struct Layout {
    float width = 0, height = 0, barWidth = 0, icon = 52, peak = 84, bottom = 0;
    int start = 0, next = 0;
    bool paged = false;
    std::vector<Slot> slots;
    void reset(const std::vector<Item> &items, Prefs p, float available, int first);
    bool animate(float mouse, float seconds);
    Box bar() const;
    int hit(float x, float y) const;
    int boundary(float x) const;
    float gap(int at) const;
};
using Id = uintptr_t;
struct Window {
    Id handle, screen;
    wstring app, title;
    bool operator==(const Window &) const = default;
};
std::vector<Id> ordered(const std::vector<Window> &windows, const wstring &app, Id screen);
struct Wheel {
    std::vector<Id> cycle;
    Id last = 0;
    int64_t time = 0;
    Id step(const std::vector<Id> &list, Id foreground, int delta, int64_t now);
};
struct Visibility {
    bool hidden, fullscreen, taskbar, interacting, revealed;
    bool show() const { return !fullscreen && !taskbar && (!hidden || interacting || revealed); }
};
bool useScreen(int mode, bool primary, bool selected);
} // namespace dock
