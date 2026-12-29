#pragma once
#include "shell.h"
namespace dock {
class Preview {
    HWND popup = nullptr;
    struct Tile {
        HWND source;
        RECT rect;
        wstring title;
        HTHUMBNAIL thumbnail{};
    };
    std::vector<Tile> tiles;
    std::vector<Id> sources;
    Screen screen{};
    POINT origin{};
    const Catalog *directory = nullptr;
    size_t offset = 0, capacity = 0;
    void page(size_t);
    int hovered = -1;
    float scale = 1;
    int px(float v) const { return int(std::round(v * scale)); }
    void paint();
    static LRESULT CALLBACK proc(HWND, UINT, WPARAM, LPARAM);

  public:
    void show(const Screen &, POINT, std::vector<Id>, const Catalog &);
    void refresh(std::vector<Id> ids);
    void close();
    bool open() const { return popup != nullptr; }
    bool containsPoint(POINT p) const;
    size_t size() const { return tiles.size(); }
    size_t live() const {
        return std::count_if(tiles.begin(), tiles.end(), [](auto &t) { return t.thumbnail != nullptr; });
    }
    ~Preview() { close(); }
};
} // namespace dock
