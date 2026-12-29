#include "shell.h"
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <shellscalingapi.h>
#include <appmodel.h>
#include <propkey.h>
#include <wincodec.h>
#include <cwctype>
namespace dock {
wstring modulePath() {
    wchar_t path[32768]{};
    GetModuleFileNameW(nullptr, path, 32768);
    return path;
}
static bool personalization(const wchar_t *value) {
    DWORD flag = 1, size = sizeof(flag);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                 value, RRF_RT_REG_DWORD, nullptr, &flag, &size);
    return flag != 0;
}
bool lightTheme() {
    return personalization(L"AppsUseLightTheme");
}
bool transparent() {
    return personalization(L"EnableTransparency");
}
std::vector<Screen> screens() {
    std::vector<Screen> result;
    EnumDisplayMonitors(
        nullptr, nullptr,
        [](HMONITOR m, HDC, LPRECT, LPARAM p) -> BOOL {
            MONITORINFOEXW mi{};
            mi.cbSize = sizeof(mi);
            if (!GetMonitorInfoW(m, &mi))
                return TRUE;
            UINT dpi = 96, y = 96;
            GetDpiForMonitor(m, MDT_EFFECTIVE_DPI, &dpi, &y);
            DEVMODEW dm{};
            dm.dmSize = sizeof(dm);
            EnumDisplaySettingsW(mi.szDevice, ENUM_CURRENT_SETTINGS, &dm);
            reinterpret_cast<std::vector<Screen> *>(p)->push_back(
                {m, mi.rcMonitor, mi.rcWork, (mi.dwFlags & 1) != 0, dpi / 96.f,
                 dm.dmDisplayFrequency < 24 ? 60 : int(dm.dmDisplayFrequency)});
            return TRUE;
        },
        LPARAM(&result));
    return result;
}
RECT frame(HWND h) {
    RECT r{};
    if (FAILED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r))))
        GetWindowRect(h, &r);
    return r;
}
static bool isDesktop(HWND h) {
    wchar_t cls[128]{};
    GetClassNameW(h, cls, 128);
    return !h || h == GetShellWindow() || !wcscmp(cls, L"WorkerW") || !wcscmp(cls, L"Progman") ||
           !wcscmp(cls, L"Shell_TrayWnd") || !wcscmp(cls, L"Shell_SecondaryTrayWnd");
}
bool covers(HWND h, const Screen &s) {
    if (isDesktop(h) || IsIconic(h))
        return false;
    auto r = frame(h), b = s.bounds;
    if (IsZoomed(h) && (GetWindowLongW(h, GWL_STYLE) & WS_CAPTION) == WS_CAPTION)
        return false;
    return r.left <= b.left && r.right >= b.right && r.top <= b.top && r.bottom >= b.bottom;
}
bool taskbarOpen(const Screen &s) {
    // The auto-hide preference alone does not say whether the bar is extended.
    if (s.bounds.bottom - s.work.bottom > s.px(5))
        return false;
    for (auto cls : {L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd"}) {
        HWND h = nullptr;
        while ((h = FindWindowExW(nullptr, h, cls, nullptr))) {
            RECT r{}, overlap{};
            GetWindowRect(h, &r);
            if (IsWindowVisible(h) && IntersectRect(&overlap, &s.bounds, &r) &&
                overlap.bottom == s.bounds.bottom && overlap.bottom - overlap.top > s.px(6) &&
                overlap.right - overlap.left > (s.bounds.right - s.bounds.left) / 2)
                return true;
        }
    }
    return false;
}
static wstring lower(wstring s) {
    CharLowerBuffW(s.data(), DWORD(s.size()));
    return s;
}
wstring key(const Item &i) {
    return lower(i.path);
}
static bool file(const fs::path &path) {
    std::error_code ec;
    return fs::is_regular_file(path, ec);
}
static wstring expand(const wchar_t *s) {
    wchar_t buf[32768]{};
    auto n = ExpandEnvironmentStringsW(s, buf, 32768);
    return n && n <= 32768 ? buf : s;
}
std::optional<Item> resolve(const fs::path &path) {
    auto ext = lower(path.extension().wstring());
    if ((ext != L".exe" && ext != L".lnk") || !file(path))
        return {};
    Item i{path.stem().wstring(), path.wstring(), {}, {}};
    if (ext == L".exe")
        return i;
    ComPtr<IShellLinkW> link;
    ComPtr<IPersistFile> persist;
    if (FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))) ||
        FAILED(link.As(&persist)) || FAILED(persist->Load(path.c_str(), STGM_READ)))
        return {};
    wchar_t buf[32768]{};
    if (link->GetPath(buf, 32768, nullptr, SLGP_RAWPATH) == S_OK && buf[0])
        i.path = expand(buf);
    else {
        ComPtr<IPropertyStore> properties;
        PROPVARIANT value{};
        if (SUCCEEDED(link.As(&properties)) &&
            SUCCEEDED(properties->GetValue(PKEY_AppUserModel_ID, &value)) && value.vt == VT_LPWSTR &&
            value.pwszVal && wcschr(value.pwszVal, L'!'))
            i.path = wstring(L"shell:AppsFolder\\") + value.pwszVal;
        PropVariantClear(&value);
    }
    if (link->GetArguments(buf, 32768) == S_OK)
        i.args = buf;
    if (link->GetIconLocation(buf, 32768, &i.iconIndex) == S_OK && buf[0])
        i.icon = expand(buf);
    if (i.icon.empty())
        i.icon = path;
    return i;
}
std::vector<Item> defaults(bool demo) {
    std::vector<Item> result;
    auto add = [&](const wchar_t *path, const wchar_t *name) {
        auto exe = expand(path);
        if (!file(exe))
            return false;
        result.push_back({name, exe, {}, {}});
        return true;
    };
    add(L"%windir%\\explorer.exe", L"文件资源管理器");
    add(L"%ProgramFiles(x86)%\\Microsoft\\Edge\\Application\\msedge.exe", L"Microsoft Edge") ||
        add(L"%ProgramFiles%\\Google\\Chrome\\Application\\chrome.exe", L"Chrome");
    auto store = [&](const wchar_t *id, const wchar_t *name, const wchar_t *fallback) {
        wstring path = wstring(L"shell:AppsFolder\\") + id;
        ComPtr<IShellItem> item;
        if (SUCCEEDED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&item))))
            result.push_back({name, path, {}, {}});
        else
            add(fallback, name);
    };
    store(L"Microsoft.WindowsNotepad_8wekyb3d8bbwe!App", L"记事本", L"%windir%\\system32\\notepad.exe");
    store(L"Microsoft.WindowsCalculator_8wekyb3d8bbwe!App", L"计算器", L"%windir%\\system32\\calc.exe");
    store(L"Microsoft.Paint_8wekyb3d8bbwe!App", L"画图", L"%windir%\\system32\\mspaint.exe");
    if (!demo)
        result.push_back(Item::line());
    store(L"Microsoft.WindowsTerminal_8wekyb3d8bbwe!App", L"终端", L"%windir%\\system32\\cmd.exe");
    add(L"%windir%\\system32\\Taskmgr.exe", L"任务管理器");
    if (demo) {
        add(L"%windir%\\system32\\SnippingTool.exe", L"截图工具");
        add(L"%windir%\\system32\\mstsc.exe", L"远程桌面");
        add(L"%windir%\\system32\\WindowsPowerShell\\v1.0\\powershell.exe", L"PowerShell");
        add(L"%windir%\\system32\\magnify.exe", L"放大镜");
        add(L"%windir%\\system32\\charmap.exe", L"字符映射表");
        add(L"%windir%\\system32\\osk.exe", L"屏幕键盘");
        add(L"%windir%\\system32\\mmc.exe", L"管理控制台");
        add(L"%windir%\\system32\\cleanmgr.exe", L"磁盘清理");
        if (result.size() > 12)
            result.resize(12);
    }
    return result;
}
bool launch(const Item &i, HWND parent) {
    if (i.separator || i.path.empty())
        return false;
    constexpr wchar_t prefix[] = L"shell:AppsFolder\\";
    if (i.path.starts_with(prefix)) {
        ComPtr<IApplicationActivationManager> activation;
        DWORD pid{};
        if (SUCCEEDED(CoCreateInstance(CLSID_ApplicationActivationManager, nullptr, CLSCTX_INPROC_SERVER,
                                       IID_PPV_ARGS(&activation))) &&
            SUCCEEDED(activation->ActivateApplication(i.path.c_str() + std::size(prefix) - 1, i.args.c_str(),
                                                      AO_NONE, &pid)))
            return true;
    }
    SHELLEXECUTEINFOW se{sizeof(se)};
    se.fMask = SEE_MASK_FLAG_NO_UI;
    se.hwnd = parent;
    se.lpFile = i.path.c_str();
    se.lpParameters = i.args.empty() ? nullptr : i.args.c_str();
    se.nShow = SW_SHOWNORMAL;
    return ShellExecuteExW(&se) != FALSE;
}
void activate(HWND h) {
    if (!IsWindow(h))
        return;
    if (IsIconic(h))
        ShowWindowAsync(h, SW_RESTORE);
    SetForegroundWindow(h);
}
static wstring appId(HANDLE proc) {
    wchar_t id[512]{};
    UINT32 n = 512;
    if (GetApplicationUserModelId(proc, &n, id) == ERROR_SUCCESS && id[0])
        return wstring(L"shell:AppsFolder\\") + id;
    return {};
}
static wstring processPath(DWORD pid) {
    if (pid == GetCurrentProcessId() || !pid)
        return {};
    HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!proc)
        return {};
    wstring path = appId(proc);
    if (path.empty()) {
        wchar_t buf[32768];
        DWORD len = 32768;
        if (QueryFullProcessImageNameW(proc, 0, buf, &len))
            path.assign(buf, len);
    }
    CloseHandle(proc);
    return path;
}
static wstring lookup(HWND h) {
    DWORD pid{};
    GetWindowThreadProcessId(h, &pid);
    auto path = processPath(pid);
    if (lower(fs::path(path).filename().wstring()) == L"applicationframehost.exe") {
        wstring package;
        EnumChildWindows(
            h,
            [](HWND child, LPARAM output) -> BOOL {
                DWORD p{};
                GetWindowThreadProcessId(child, &p);
                auto id = processPath(p);
                if (id.starts_with(L"shell:")) {
                    *reinterpret_cast<wstring *>(output) = id;
                    return FALSE;
                }
                return TRUE;
            },
            LPARAM(&package));
        return package;
    }
    return path;
}
void Catalog::scan(const Catalog *previous) {
    struct ScanContext {
        Catalog &out;
        const Catalog *previous;
    } scanContext{*this, previous};
    windows.clear();
    apps.clear();
    // EnumWindows supplies top-to-bottom Z order. Keep individual HWNDs, even
    // when several different windows are hosted by a single process.
    EnumWindows(
        [](HWND h, LPARAM ctx) -> BOOL {
            auto &context = *reinterpret_cast<ScanContext *>(ctx);
            auto &self = context.out;
            if (!IsWindowVisible(h) || isDesktop(h))
                return TRUE;
            LONG ex = GetWindowLongW(h, GWL_EXSTYLE);
            if (!(ex & WS_EX_APPWINDOW) &&
                ((ex & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE)) || GetWindow(h, GW_OWNER)))
                return TRUE;
            DWORD cloaked = 0;
            DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof(cloaked));
            if (cloaked)
                return TRUE;
            wchar_t title[512]{};
            if (!GetWindowTextW(h, title, 512))
                return TRUE;
            auto path = lookup(h);
            if (path.empty())
                return TRUE;
            wstring name = fs::path(path).stem().wstring();
            static const std::set<wstring> skip = {L"shellexperiencehost",
                                                   L"startmenuexperiencehost",
                                                   L"searchhost",
                                                   L"textinputhost",
                                                   L"systemsettingsadminflows",
                                                   L"rundll32",
                                                   L"dllhost",
                                                   L"svchost",
                                                   L"conhost",
                                                   L"macdock.settings"};
            if (skip.contains(lower(name)))
                return TRUE;
            auto id = lower(path);
            // Never persist a document or tab title as a packaged app's pinned name.
            if (context.previous && context.previous->apps.contains(id))
                name = context.previous->apps.at(id).name;
            else if (path.starts_with(L"shell:") && !self.apps.contains(id)) {
                ComPtr<IShellItem> item;
                PWSTR display{};
                if (SUCCEEDED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&item))) &&
                    SUCCEEDED(item->GetDisplayName(SIGDN_NORMALDISPLAY, &display))) {
                    name = display;
                    CoTaskMemFree(display);
                }
            }
            if (lower(name) == L"explorer")
                name = L"文件资源管理器";
            self.apps.try_emplace(id, Item{name, path, {}, {}});
            self.windows.push_back({Id(h), Id(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST)), id, title});
            return TRUE;
        },
        LPARAM(&scanContext));
}
std::vector<Item> Catalog::combined(const std::vector<Item> &pins) const {
    std::vector<Item> result = pins;
    std::set<wstring> seen;
    for (auto &i : pins)
        seen.insert(key(i));
    for (auto &[id, item] : apps)
        if (!seen.contains(id)) {
            if (!pins.empty() && result.size() == pins.size() && !pins.back().separator)
                result.push_back(Item::line());
            result.push_back(item);
        }
    return result;
}
Pixels extract(const Item &i, int size) {
    ComPtr<IWICImagingFactory> factory;
    if (FAILED(
            CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))))
        return {};
    ComPtr<IWICBitmap> bitmap;
    if (!i.icon.empty() && lower(fs::path(i.icon).extension().wstring()) != L".lnk") {
        HICON icon{};
        PrivateExtractIconsW(i.icon.c_str(), i.iconIndex, size, size, &icon, nullptr, 1, 0);
        if (icon) {
            factory->CreateBitmapFromHICON(icon, &bitmap);
            DestroyIcon(icon);
        }
    }
    for (auto path : {&i.icon, &i.path}) {
        if (bitmap || path->empty())
            continue;
        ComPtr<IShellItemImageFactory> image;
        HBITMAP bmp = nullptr;
        if (SUCCEEDED(SHCreateItemFromParsingName(path->c_str(), nullptr, IID_PPV_ARGS(&image))) &&
            SUCCEEDED(image->GetImage({size, size}, SIIGBF_ICONONLY | SIIGBF_BIGGERSIZEOK, &bmp))) {
            factory->CreateBitmapFromHBITMAP(bmp, nullptr, WICBitmapUsePremultipliedAlpha, &bitmap);
            DeleteObject(bmp);
        }
    }
    if (!bitmap)
        return {};
    Pixels result;
    UINT w = 0, h = 0;
    bitmap->GetSize(&w, &h);
    if (!w || !h || w > 2048 || h > 2048)
        return {};
    ComPtr<IWICBitmapSource> source;
    if (FAILED(WICConvertBitmapSource(GUID_WICPixelFormat32bppPBGRA, bitmap.Get(), &source)))
        return {};
    if (int(std::max(w, h)) > size) {
        ComPtr<IWICBitmapScaler> scaler;
        if (FAILED(factory->CreateBitmapScaler(&scaler)) ||
            FAILED(scaler->Initialize(source.Get(), size, size, WICBitmapInterpolationModeFant)))
            return {};
        source = scaler;
        w = h = size;
    }
    result.data.resize(w * h);
    if (FAILED(source->CopyPixels(nullptr, w * 4, w * h * 4, reinterpret_cast<BYTE *>(result.data.data()))))
        return {};
    int l = int(w), t = int(h), r = 0, b = 0;
    for (int y = 0; y < int(h); y++)
        for (int x = 0; x < int(w); x++)
            if ((result.data[y * w + x] >> 24) > 28) {
                l = std::min(l, x);
                t = std::min(t, y);
                r = std::max(r, x + 1);
                b = std::max(b, y + 1);
            }
    if (l >= r || t >= b)
        return {};
    result.width = w;
    result.height = h;
    result.content = {float(l), float(t), float(r), float(b)};
    return result;
}
} // namespace dock
