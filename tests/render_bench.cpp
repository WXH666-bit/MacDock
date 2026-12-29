#include "renderer.h"
#include <psapi.h>
#include <chrono>
#include <iostream>
#include <roapi.h>
using namespace dock;
using Clock = std::chrono::steady_clock;
static void pump() {
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
        DispatchMessageW(&msg);
}
static double sec(Clock::time_point t) {
    return std::chrono::duration<double>(Clock::now() - t).count();
}
static void waitUntil(Clock::time_point t) {
    static HANDLE timer =
        CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    auto n = std::chrono::duration_cast<std::chrono::nanoseconds>(t - Clock::now()).count();
    if (n <= 0)
        return;
    LARGE_INTEGER due{};
    due.QuadPart = -std::max<long long>(1, n / 100);
    SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE);
    WaitForSingleObject(timer, 100);
}
static double cpu() {
    FILETIME a, b, k, u;
    GetProcessTimes(GetCurrentProcess(), &a, &b, &k, &u);
    auto value = [](FILETIME f) { return (f.dwHighDateTime * 4294967296. + f.dwLowDateTime) * 1e-7; };
    return value(k) + value(u);
}
static void report(std::vector<double> &v, double unit, const char *title) {
    if (v.empty()) {
        std::cout << title << " unavailable\n";
        return;
    }
    std::sort(v.begin(), v.end());
    double slow =
        100. * std::count_if(v.begin(), v.end(), [&](auto x) { return x > 2 * unit; }) / double(v.size());
    std::cout << title << " n=" << v.size() << " p50=" << v[v.size() / 2] << " p95=" << v[v.size() * 95 / 100]
              << " max=" << v.back() << " over2T%=" << slow << "\n";
}
int wmain(int argc, wchar_t **argv) try {
    check(RoInitialize(RO_INIT_SINGLETHREADED));
    auto all = screens();
    auto screen = *std::find_if(all.begin(), all.end(), [](auto &s) { return s.primary; });
    auto items = defaults(true);
    Layout layout;
    layout.reset(items, {}, (screen.work.right - screen.work.left) / screen.scale, 0);
    Style style;
    style.quality = argc > 1 ? _wtoi(argv[1]) : 1;
    if (argc > 3)
        style.finish = Finish(_wtoi(argv[3]));
    int seconds = argc > 2 ? _wtoi(argv[2]) : 0;
    std::cout << "quality=" << style.quality << " items=" << items.size() << " scale=" << screen.scale
              << " Hz=" << screen.hz << std::endl;
    int width = screen.px(layout.width), height = screen.px(layout.height);
    HWND h = CreateWindowExW(
        WS_EX_NOREDIRECTIONBITMAP | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_TRANSPARENT, L"Static",
        L"MacDock renderer test", WS_POPUP, (screen.work.left + screen.work.right - width) / 2,
        screen.work.bottom - height, width, height, nullptr, nullptr, nullptr, nullptr);
    Graphics gfx(h);
    Surface surface;
    gfx.resize(surface, h, width, height);
    Motion motion;
    Catalog catalog;
    auto draw = [&](const wchar_t *name = L"") {
        gfx.draw(surface, layout, style, motion, items, catalog, screen.scale, false, name);
    };
    draw();
    auto t = Clock::now();
    while (!gfx.loaded() && sec(t) < 12) {
        pump();
        gfx.receive();
        Sleep(10);
    }
    if (!gfx.loaded())
        return 2;
    draw(L"idle.png");
    motion.cursor = layout.slots[3].rest;
    motion.label = 3;
    for (int i = 0; i < 60; ++i)
        layout.animate(motion.cursor, 1.f / 120);
    draw(L"hover.png");
    if (!seconds) {
        style.light = true;
        draw(L"light.png");
        style.light = false;
        draw(L"dark.png");
        style.transparency = false;
        draw(L"opaque.png");
    }
    motion = {};
    layout.animate(-1, .25f);
    layout.animate(-1, .25f);
    draw();
    std::cout << "GPU icon bytes=" << gfx.textureBytes() << std::endl;
    if (!seconds) {
        DestroyWindow(h);
        return 0;
    }
    ShowWindow(h, SW_SHOWNOACTIVATE);
    Sleep(400);
    auto start = Clock::now(), last = start;
    const double ms = 1000. / screen.hz;
    std::vector<double> submits, displays;
    DXGI_FRAME_STATISTICS prev{};
    unsigned valid = 0;
    auto frames = screen.hz * 15;
    for (int i = 0; i < frames; i++) {
        waitUntil(start + std::chrono::nanoseconds(1000000000LL * i / screen.hz));
        pump();
        auto now = Clock::now();
        double dt = std::chrono::duration<double>(now - last).count();
        last = now;
        float x = float(1 - std::abs(std::fmod(i * 2. / screen.hz, 2.) - 1.));
        motion.cursor = std::lerp(layout.slots.front().rest, layout.slots.back().rest, x);
        layout.animate(motion.cursor, float(dt));
        draw();
        if (i)
            submits.push_back(dt * 1000);
        DXGI_FRAME_STATISTICS stats{};
        if (SUCCEEDED(surface.chain->GetFrameStatistics(&stats)) && stats.PresentRefreshCount &&
            stats.PresentCount != prev.PresentCount) {
            if (prev.PresentCount && stats.PresentRefreshCount > prev.PresentRefreshCount) {
                displays.push_back((stats.PresentRefreshCount - prev.PresentRefreshCount) * ms);
            }
            prev = stats;
            valid++;
        }
    }
    report(submits, ms, "app tick ms");
    report(displays, ms, "DXGI refresh ms");
    std::cout << "DXGI unique reports=" << valid << std::endl;
    motion = {};
    while (layout.animate(-1, 1.f / screen.hz))
        draw();
    draw();
    Sleep(1000);
    std::vector<double> mem, commit;
    auto base = cpu();
    start = Clock::now();
    for (int i = 0; i < seconds; i++) {
        Sleep(1000);
        pump();
        PROCESS_MEMORY_COUNTERS_EX2 p{};
        p.cb = sizeof(p);
        if (!GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&p),
                                  sizeof(p)))
            return 3;
        mem.push_back(p.PrivateWorkingSetSize / 1048576.);
        commit.push_back(p.PrivateUsage / 1048576.);
    }
    std::cout << "CPU%=" << 100 * (cpu() - base) / sec(start) / GetActiveProcessorCount(ALL_PROCESSOR_GROUPS)
              << std::endl;
    report(mem, 1000, "private WS MiB");
    report(commit, 1000, "commit MiB");
    std::cout << "DXGI local=" << gfx.gpuBytes(DXGI_MEMORY_SEGMENT_GROUP_LOCAL) / 1048576.
              << " MiB nonlocal=" << gfx.gpuBytes(DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL) / 1048576. << " MiB\n";
    DestroyWindow(h);
    return 0;
} catch (const std::exception &e) {
    std::cerr << e.what();
    return 1;
}
