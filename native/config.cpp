#include "model.h"
#include <windows.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Data.Json.h>
#include <fstream>
#include <limits>
namespace dock {
using namespace winrt::Windows::Data::Json;
bool loadConfig(const fs::path &path, Config &out) try {
    std::ifstream in(path, std::ios::binary);
    if (!in)
        return false;
    std::string raw{std::istreambuf_iterator<char>(in), {}};
    auto root = JsonObject::Parse(winrt::to_hstring(raw));
    auto number = [](const JsonObject &o, const wchar_t *key) {
        double x = o.GetNamedNumber(key);
        if (x < INT_MIN || x > INT_MAX || std::floor(x) != x)
            throw std::invalid_argument("integer");
        return int(x);
    };
    if (number(root, L"version") != 1)
        return false;
    Config next;
    next.prefs = {number(root, L"quality"), number(root, L"size"), number(root, L"zoom"),
                  number(root, L"hide"), number(root, L"monitors"),
                  root.HasKey(L"finish") ? Finish(number(root, L"finish")) : Finish::Frosted};
    if (!next.prefs.valid())
        return false;
    for (auto v : root.GetNamedArray(L"pins")) {
        auto obj = v.GetObject();
        if (obj.GetNamedBoolean(L"separator", false)) {
            next.pins.push_back(Item::line());
            continue;
        }
        Item i;
        i.name = obj.GetNamedString(L"name");
        i.path = obj.GetNamedString(L"path");
        i.args = obj.GetNamedString(L"args");
        i.icon = obj.GetNamedString(L"icon");
        i.iconIndex = number(obj, L"index");
        if (i.path.empty())
            return false;
        next.pins.push_back(std::move(i));
    }
    out = std::move(next);
    return true;
} catch (...) {
    return false;
}
bool storeConfig(const fs::path &path, const Config &c) try {
    if (!c.prefs.valid())
        return false;
    JsonObject root;
    auto num = JsonValue::CreateNumberValue;
    root.Insert(L"version", num(1));
    root.Insert(L"quality", num(c.prefs.quality));
    root.Insert(L"finish", num(int(c.prefs.finish)));
    root.Insert(L"size", num(c.prefs.size));
    root.Insert(L"zoom", num(c.prefs.zoom));
    root.Insert(L"hide", num(c.prefs.hide));
    root.Insert(L"monitors", num(c.prefs.monitors));
    JsonArray arr;
    for (auto &i : c.pins) {
        JsonObject obj;
        if (i.separator)
            obj.Insert(L"separator", JsonValue::CreateBooleanValue(true));
        else {
            obj.Insert(L"name", JsonValue::CreateStringValue(i.name));
            obj.Insert(L"path", JsonValue::CreateStringValue(i.path));
            obj.Insert(L"args", JsonValue::CreateStringValue(i.args));
            obj.Insert(L"icon", JsonValue::CreateStringValue(i.icon));
            obj.Insert(L"index", num(i.iconIndex));
        }
        arr.Append(obj);
    }
    root.Insert(L"pins", arr);
    auto data = winrt::to_string(root.Stringify());
    fs::create_directories(path.parent_path());
    fs::path tmp = path;
    tmp += L".new";
    std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
    f << data;
    f.close();
    if (f && MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        return true;
    DeleteFileW(tmp.c_str());
    return false;
} catch (...) {
    return false;
}
} // namespace dock
