#include "app.h"
#include <psapi.h>
#include <ole2.h>
#include <roapi.h>
#include <iostream>
using namespace dock;
namespace {
App *app;
constexpr int grades[]{1, 2, 0, 1};
int phase = 0, samples = -3;
bool fixedScene = false;
int singleGrade = -1;
std::vector<double> ws, commit;
double cpuStart;
Clock::time_point start;
uint64_t frames, animated;
void positionFixture() {
    if (!fixedScene)
        return;
    // Keep the benchmark away from the user's input and full-screen content.
    for (auto &v : app->views)
        for (auto h : {v->h, v->back})
            SetWindowPos(h, nullptr, GetSystemMetrics(SM_XVIRTUALSCREEN) - 4000, 0, 0, 0,
                         SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}
double cpu() {
    FILETIME a, b, k, u;
    GetProcessTimes(GetCurrentProcess(), &a, &b, &k, &u);
    auto seconds = [](FILETIME f) { return (f.dwHighDateTime * 4294967296. + f.dwLowDateTime) * 1e-7; };
    return seconds(k) + seconds(u);
}
void summary(std::vector<double> &values, const char *name) {
    std::sort(values.begin(), values.end());
    std::cout << " " << name << "_median=" << (values[29] + values[30]) / 2 << " max=" << values.back();
    values.clear();
}
void CALLBACK sample(HWND, UINT, UINT_PTR, DWORD) {
    if (++samples < 0)
        return;
    if (!samples) {
        if (app->views.empty()) {
            std::cerr << "No active monitor" << std::endl;
            PostQuitMessage(2);
            return;
        }
        auto active = std::find_if(app->views.begin(), app->views.end(), [](auto &view){ return view->active; });
        if (active == app->views.end()) {
            std::cerr << "No active view" << std::endl;
            PostQuitMessage(2);
            return;
        }
        const auto &v = **active;
        std::cout << "visible=" << v.shown << " blocked=" << v.blocked
                  << " taskbar=" << taskbarOpen(v.s) << " loaded=" << app->gfx->loaded()
                  << " paints since launch=" << app->paints << std::endl;
        if (!v.shown && !fixedScene && singleGrade >= 0) {
            std::cerr << "Visible desktop required. No samples collected." << std::endl;
            PostQuitMessage(77);
            return;
        }
        if (!app->gfx->loaded()) {
            static int pending = 0;
            if (++pending < 10) {
                samples = -1;
                return;
            }
            std::cerr << "Icon load timeout" << std::endl;
            PostQuitMessage(2);
            return;
        }
        start = Clock::now();
        cpuStart = cpu();
        frames = app->paints;
        animated = app->animated;
        std::cout << "q=" << app->prefs.quality << " pins=" << app->config.pins.size()
                  << " slots=" << app->items.size() << " shown=" << v.shown
                  << " material=" << v.glass << std::endl;
        return;
    }
    PROCESS_MEMORY_COUNTERS_EX2 p{};
    p.cb = sizeof(p);
    if (!GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&p),
                              sizeof(p))) {
        PostQuitMessage(3);
        return;
    }
    ws.push_back(p.PrivateWorkingSetSize / 1048576.);
    commit.push_back(p.PrivateUsage / 1048576.);
    if (samples < 60)
        return;
    double seconds = std::chrono::duration<double>(Clock::now() - start).count();
    std::cout << "n=" << samples << " seconds=" << seconds << " CPU%="
              << 100 * (cpu() - cpuStart) / seconds / GetActiveProcessorCount(ALL_PROCESSOR_GROUPS)
              << " paints=" << app->paints - frames << " animating=" << app->animated - animated;
    summary(ws, "private_WS");
    summary(commit, "commit");
    std::cout << " GPU_local=" << app->gfx->gpuBytes(DXGI_MEMORY_SEGMENT_GROUP_LOCAL) / 1048576.
              << " GPU_nonlocal=" << app->gfx->gpuBytes(DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL) / 1048576.
              << std::endl;
    if (++phase == std::size(grades) || singleGrade >= 0) {
        PostQuitMessage(0);
        return;
    }
    auto p2 = app->prefs;
    p2.quality = grades[phase];
    app->toggle(p2);
    positionFixture();
    samples = -3;
}
} // namespace
int wmain(int argc, wchar_t **argv) try {
    fixedScene = argc > 1 && wstring(argv[1]) == L"--fixed";
    if (argc > 2)
        singleGrade = _wtoi(argv[2]);
    if (FindWindowW(hostClass, nullptr))
        return 77;
    check(OleInitialize(nullptr));
    check(RoInitialize(RO_INIT_SINGLETHREADED));
    auto dir = fs::current_path() / (L"resident-" + std::to_wstring(GetCurrentProcessId()));
    if (!fs::create_directory(dir))
        return 4;
    int result;
    {
        App instance;
        app = &instance;
        app->file = dir / L"dock.json";
        Config config;
        config.pins = defaults(true);
        config.prefs.hide = 0;
        if (singleGrade >= 0)
            config.prefs.quality = singleGrade;
        if (config.pins.size() != 12 || !storeConfig(app->file, config))
            return 5;
        if (fixedScene) {
            app->testing = true;
            if (!loadConfig(app->file, app->config))
                return 5;
        }
        app->create();
        positionFixture();
        auto timer = SetTimer(nullptr, 0, 1000, sample);
        if (!timer)
            return 6;
        result = app->run();
        KillTimer(nullptr, timer);
        fs::remove(app->file);
        fs::remove(dir);
    }
    RoUninitialize();
    OleUninitialize();
    return result ? result : (phase == (singleGrade >= 0 ? 1 : 4) ? 0 : 7);
} catch (std::exception &e) {
    std::cerr << e.what();
    return 1;
}
