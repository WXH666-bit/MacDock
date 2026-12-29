#include "shell.h"
#include <fstream>
#include <iostream>
#include <roapi.h>
#include <shlobj.h>
#include <stdexcept>
using namespace dock;
#define REQUIRE(x)                                                                                           \
    do {                                                                                                     \
        if (!(x))                                                                                            \
            throw std::runtime_error(std::string("line ") + std::to_string(__LINE__) + " " + #x);            \
    } while (0)
static void layoutTests() {
    std::vector<Item> items(12);
    items[5] = Item::line();
    for (float screen : {360.f, 720.f, 1024.f, 1706.f, 2160.f}) {
        Layout l;
        for (int start = 0; start < int(items.size()); start = l.next) {
            l.reset(items, {}, screen, start);
            REQUIRE(l.width <= screen);
            REQUIRE(l.next > start);
            for (auto slot : l.slots) {
                for (int i = 0; i < 50; i++)
                    l.animate(slot.rest, 1.f / 144);
                float last = 0;
                for (auto &s : l.slots) {
                    auto rect = s.rect(l.bottom);
                    REQUIRE(rect.l >= last);
                    REQUIRE(rect.r <= l.width);
                    REQUIRE(l.hit(s.x, l.bottom - 12) == s.index);
                    REQUIRE(l.boundary(s.x - 1) == s.index);
                    REQUIRE(l.gap(s.index) < s.x);
                    if (s.line)
                        REQUIRE(s.size == 15);
                    last = rect.r;
                }
            }
            for (int i = 0; i < 100; i++)
                l.animate(-1, 1.f / 60);
            REQUIRE(!l.animate(-1, 1.f / 60));
            for (auto &s : l.slots)
                REQUIRE(s.x == s.rest && s.size == s.base);
        }
    }
    Layout a, b;
    a.reset(items, {}, 1200, 0);
    b = a;
    for (int i = 0; i < 6; i++)
        a.animate(320, 1.f / 60);
    for (int i = 0; i < 24; i++)
        b.animate(320, 1.f / 240);
    for (int i = 0; i < 12; ++i)
        REQUIRE(std::abs(a.slots[i].size - b.slots[i].size) < .03f);
    a.reset({}, {}, 1200, 0);
    REQUIRE(a.slots.empty() && a.bar().width() > 0 && a.boundary(80) == 0);
    items.resize(100);
    a.reset(items, {}, 900, 0);
    REQUIRE(a.paged && a.next < int(items.size()));
    REQUIRE(a.hit(a.bar().r - 8, a.bottom) == -3);
    std::cout << "PASS layout / hit test / time / paging\n";
}
static void stateTests() {
    std::vector<Item> pins{
        {L"编辑器", L"x.exe", L"\"test x\"", {}}, Item::line(), {L"浏览器", L"y.exe", {}, {}}};
    movePin(pins, 0, 3);
    REQUIRE(pins[0].separator && pins.back().path == L"x.exe");
    movePin(pins, 2, 0);
    REQUIRE(pins[1].separator);
    Catalog c;
    c.apps[L"x.exe"] = pins[0];
    c.apps[L"other"] = {L"其他", L"other", {}, {}};
    auto visible = c.combined(pins);
    REQUIRE(visible.size() == 5 && visible[3].separator && visible[4].path == L"other");
    c.apps.erase(L"other");
    REQUIRE(c.combined(pins) == pins);
    std::vector<Window> list{
        {1, 17, L"abc", {}}, {2, 18, L"abc", {}}, {3, 17, L"abc", {}}, {4, 17, L"xyz", {}}};
    REQUIRE(ordered(list, L"abc", 18) == std::vector<Id>({2, 1, 3}));
    REQUIRE(ordered(list, L"abc", 99) == std::vector<Id>({1, 2, 3}));
    Wheel wheel;
    REQUIRE(wheel.step({1, 2, 3}, 1, 1, 1000) == 2);
    REQUIRE(wheel.step({2, 1, 3}, 2, 1, 1300) == 3);
    REQUIRE(wheel.step({3, 2, 1}, 3, 1, 1400) == 1);
    REQUIRE(wheel.step({2, 1}, 1, -1, 1600) == 2);
    for (int mode = 0; mode < 3; mode++) {
        REQUIRE(useScreen(mode, true, false) == (mode != 0));
        REQUIRE(useScreen(mode, false, true) == (mode != 1));
    }
    for (int mask = 0; mask < 32; mask++) {
        Visibility v{bool(mask & 1), bool(mask & 2), bool(mask & 4), bool(mask & 8), bool(mask & 16)};
        if (mask & 6)
            REQUIRE(!v.show());
        else if (mask & 24)
            REQUIRE(v.show());
        else
            REQUIRE(v.show() == !(mask & 1));
    }
    std::cout << "PASS pins / transient / local first / MRU / visibility\n";
    auto dir = fs::current_path() / (L"test-" + std::to_wstring(GetCurrentProcessId()));
    REQUIRE(fs::create_directory(dir));
    auto old = dir / L"legacy.json";
    std::ofstream(old) << "legacy";
    auto file = dir / L"settings.json";
    REQUIRE(!resolve(dir / L"missing.exe"));
    REQUIRE(!resolve(old));
    auto target = resolve(modulePath());
    REQUIRE(target && !target->path.empty());
    ComPtr<IShellLinkW> shell;
    ComPtr<IPersistFile> persist;
    REQUIRE(
        SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&shell))));
    REQUIRE(SUCCEEDED(shell.As(&persist)));
    auto link = dir / L"示例.lnk";
    auto name = L"Local\\MacDock2.Launch." + std::to_wstring(GetCurrentProcessId());
    auto args = L"--signal " + name;
    REQUIRE(SUCCEEDED(shell->SetPath(target->path.c_str())));
    REQUIRE(SUCCEEDED(shell->SetArguments(args.c_str())));
    REQUIRE(SUCCEEDED(persist->Save(link.c_str(), TRUE)));
    auto shortcut = resolve(link);
    REQUIRE(shortcut && key(*shortcut) == key(*target) && shortcut->args == args);
    HANDLE event = CreateEventW(nullptr, TRUE, FALSE, name.c_str());
    REQUIRE(event && launch(*shortcut, nullptr));
    REQUIRE(WaitForSingleObject(event, 5000) == WAIT_OBJECT_0);
    CloseHandle(event);
    fs::remove(link);
    std::cout << "PASS shortcut / arguments / controlled application launch\n";
    Config saved{{2, 60, 105, 0, 1, Finish::Liquid}, pins}, out;
    std::ofstream(file) << R"({"version":1,"quality":2,"size":52,"zoom":84,"hide":1,"monitors":0,"pins":[]})";
    REQUIRE(loadConfig(file, out) && out.prefs.quality == 2 && out.prefs.finish == Finish::Frosted);
    for (int q = 0; q < 3; ++q) {
        for (int f = 0; f < 3; ++f) {
            auto variant = saved;
            variant.prefs.finish = Finish(f);
            variant.prefs.quality = q;
            REQUIRE(storeConfig(file, variant) && loadConfig(file, out) && out == variant);
        }
    }
    out.prefs.finish = Finish(3);
    REQUIRE(!storeConfig(file, out));
    REQUIRE(storeConfig(file, saved));
    REQUIRE(loadConfig(file, out) && out == saved);
    saved.pins.clear();
    REQUIRE(storeConfig(file, saved) && loadConfig(file, out) && out.pins.empty());
    saved.prefs.size = 0;
    REQUIRE(!storeConfig(file, saved));
    REQUIRE(loadConfig(file, out) && out.prefs.size == 60);
    std::ofstream(file) << "broken";
    REQUIRE(!loadConfig(file, out) && out.prefs.size == 60);
    REQUIRE(!storeConfig(file / L"child", out));
    std::string check;
    REQUIRE((std::ifstream(old) >> check) && check == "legacy");
    fs::remove(old);
    fs::remove(file);
    fs::remove(dir);
    std::cout << "PASS config / empty / write failure / corrupted JSON\n";
}
int wmain(int argc, wchar_t **argv) try {
    if (argc == 3 && wstring(argv[1]) == L"--signal" &&
        wstring(argv[2]).starts_with(L"Local\\MacDock2.Launch.")) {
        HANDLE event = OpenEventW(EVENT_MODIFY_STATE, FALSE, argv[2]);
        if (!event)
            return 2;
        SetEvent(event);
        CloseHandle(event);
        return 0;
    }
    RoInitialize(RO_INIT_SINGLETHREADED);
    layoutTests();
    stateTests();
    RoUninitialize();
    return 0;
} catch (std::exception &e) {
    std::cerr << e.what();
    return 1;
}
