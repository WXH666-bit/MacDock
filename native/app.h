#pragma once
#include "renderer.h"
#include "preview.h"
#include "channel.h"
#include <chrono>
#include <memory>
#include <oleidl.h>
#include <shellapi.h>
namespace dock {
using Clock = std::chrono::steady_clock;
constexpr UINT trayMsg = WM_APP + 20;
constexpr UINT scanMsg = WM_APP + 21;
constexpr UINT resetMsg = WM_APP + 22;
constexpr UINT wakeMsg = WM_APP + 23;
constexpr wchar_t hostClass[] = L"MacDock2.Host";
constexpr wchar_t viewClass[] = L"MacDock2.Dock";
constexpr int scanTimer = 1, prefTimer = 2, topologyTimer = 3;
struct View;
struct Backdrop;
struct App {
    HWND host = nullptr;
    ComPtr<IUnknown> queue;
    std::unique_ptr<Graphics> gfx;
    Config config;
    Prefs prefs;
    fs::path file;
    Catalog catalog;
    Style style;
    Session session;
    HMONITOR current = nullptr;
    std::vector<Item> items;
    std::vector<std::unique_ptr<View>> views;
    std::vector<HWINEVENTHOOK> hooks;
    bool scanning = false, tracking = false, readOnly = false, testing = false, deviceLost = false;
    uint64_t paints = 0, animated = 0;
    UINT taskbarMsg = RegisterWindowMessageW(L"TaskbarCreated");
    void create();
    ~App();
    void tray(bool add);
    void notify(const wchar_t *);
    void settings();
    void reload();
    void scan();
    void sync();
    void mouse();
    void toggle(Prefs);
    bool packet(Packet &);
    bool save(std::vector<Item>);
    void context(View *, int);
    void updateScreens();
    int run();
    static LRESULT CALLBACK proc(HWND, UINT, WPARAM, LPARAM);
};
struct View {
    App &app;
    Screen s;
    HWND h = nullptr;
    std::shared_ptr<Backdrop> backdrop;
    bool blurUnavailable = false;
    Surface surface;
    Layout layout;
    Motion m;
    Wheel wheel;
    Preview preview;
    int hover = -1, press = -1;
    bool dwelling = false, retracting = false, active = false, wanted = false, shown = false,
         revealed = false, held = false, dropping = false, glass = false, blocked = false;
    float x = -1, y = -1;
    POINT down{};
    RECT base{}, rest{}, clip{};
    ULONGLONG bounce = 0;
    Clock::time_point next{}, last{};
    View(App &, Screen);
    ~View();
    void place(int first = 0);
    void request();
    void paint();
    void syncBackdrop(Box bounds);
    void visibility();
    void pointer(POINT);
    void setHover(int);
    void click(int, bool middle = false);
    void drop(HDROP, int);
    int target(float pos) const;
    bool insertable(int i) const { return i >= 0 && i < int(app.config.pins.size()); }
    void move(int dx, int dy);
    bool engaged() const { return held || dropping || preview.open(); }
    static LRESULT CALLBACK proc(HWND, UINT, WPARAM, LPARAM);
};
} // namespace dock
