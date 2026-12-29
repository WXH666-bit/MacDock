#include "model.h"
namespace dock {
bool Prefs::valid() const {
    return quality >= 0 && quality <= 2 && size >= 36 && size <= 72 && zoom >= 60 && zoom <= 112 &&
           hide >= 0 && hide <= 1 && monitors >= 0 && monitors <= 2 &&
           finish >= Finish::Floating && finish <= Finish::Liquid;
}
void movePin(std::vector<Item> &pins, int from, int at) {
    int n = int(pins.size());
    if (from < 0 || from >= n || at < 0 || at > n)
        return;
    auto item = std::move(pins[from]);
    pins.erase(pins.begin() + from);
    pins.insert(pins.begin() + at - (from < at), std::move(item));
}
void Layout::reset(const std::vector<Item> &items, Prefs p, float available, int first) {
    slots.clear();
    int n = int(items.size()), apps = 0;
    for (auto &i : items)
        apps += !i.separator;
    const float fixed = 15.f * (n - apps) + 7.f * std::max(0, n - 1);
    const float limit = std::max(64.f, available - 24);
    icon = std::clamp((limit - fixed - 24) / std::max(1, apps), 36.f, float(p.size));
    paged = apps * icon + fixed + 24 > limit;
    const float pad = paged ? 36.f : 12.f;
    start = paged ? std::clamp(first, 0, std::max(0, n - 1)) : 0;
    float span = 0;
    for (next = start; next < n; ++next) {
        bool line = items[next].separator;
        float w = line ? 15.f : icon;
        if (next > start && span + 7 + w + 2 * pad > limit)
            break;
        if (next > start)
            span += 7;
        slots.push_back({next, line, span + w / 2, w, 0, w});
        span += w;
    }
    barWidth = std::max(88.f, span + 2 * pad);
    peak = std::max(icon, std::min(float(p.zoom), icon + (available - barWidth - 12) / 3.8f));
    width = std::min(available, barWidth + 2 * std::ceil(1.9f * (peak - icon) + 10));
    height = peak + 62;
    bottom = height - 19;
    for (auto &s : slots) {
        s.rest += (width - span) / 2;
        s.x = s.rest;
    }
}
Box Layout::bar() const {
    float left = (width - barWidth) / 2, right = width - left;
    if (!slots.empty() && !paged) {
        left = std::min(left, slots.front().x - slots.front().size / 2 - 12);
        right = std::max(right, slots.back().x + slots.back().size / 2 + 12);
    }
    return {left, height - icon - 24, right, height - 8};
}
bool Layout::animate(float mouse, float seconds) {
    const bool active = mouse >= 0;
    const float alpha = 1 - std::exp(-std::min(.25f, seconds) * (active ? 32.f : 23.f));
    auto grow = [&](const Slot &s) {
        float dx = (mouse - s.rest) / (2.3f * (icon + 7));
        return active && !s.line && std::abs(dx) < 1 ? (peak - icon) * (1 + std::cos(dx * 3.14159265f)) * .5f
                                                     : 0.f;
    };
    // Anchor the continuous wave to static slots. Displaced icons never feed
    // back into the next frame's magnification.
    float extra = 0, anchor = 0;
    for (auto &s : slots) {
        float add = grow(s);
        anchor += add * std::clamp(.5f + (mouse - s.rest) / (s.base + 7), 0.f, 1.f);
        extra += add;
    }
    float room = std::max(extra / 2, (width - barWidth) / 2 - 2);
    float shift = -std::clamp(anchor, extra - room, room);
    bool moving = false;
    auto approach = [&](float &value, float target) {
        value += (target - value) * alpha;
        if (std::abs(target - value) < .025f)
            value = target;
        else
            moving = true;
    };
    for (auto &s : slots) {
        float add = grow(s);
        approach(s.x, s.rest + shift + add / 2);
        approach(s.size, s.base + add);
        shift += add;
    }
    return moving;
}
int Layout::hit(float x, float y) const {
    auto b = bar();
    if (paged && y >= b.t && y <= b.b) {
        if (x < b.l + 28 && x >= b.l)
            return -2;
        if (x > b.r - 28 && x < b.r)
            return -3;
    }
    for (auto &s : slots)
        if (std::abs(x - s.x) < s.size / 2 + 3.5f && y >= bottom - (s.line ? icon : s.size) - 4 && y < b.b)
            return s.index;
    return -1;
}
int Layout::boundary(float x) const {
    for (auto &s : slots)
        if (x < s.x)
            return s.index;
    return next;
}
float Layout::gap(int at) const {
    for (auto &s : slots)
        if (s.index >= at)
            return s.x - s.size / 2 - 3.5f;
    return slots.empty() ? width / 2 : slots.back().x + slots.back().size / 2 + 3.5f;
}
std::vector<Id> ordered(const std::vector<Window> &wins, const wstring &app, Id screen) {
    std::vector<Id> result;
    for (bool local : {true, false})
        for (auto &w : wins)
            if (w.app == app && (w.screen == screen) == local)
                result.push_back(w.handle);
    return result;
}
Id Wheel::step(const std::vector<Id> &list, Id fg, int delta, int64_t now) {
    if (list.empty())
        return 0;
    if (now - time > 900 || !std::is_permutation(list.begin(), list.end(), cycle.begin(), cycle.end())) {
        cycle = list;
        last = fg;
    }
    time = now;
    auto it = std::find(cycle.begin(), cycle.end(), last);
    auto n = int(cycle.size());
    auto idx = it == cycle.end() ? 0 : (int(it - cycle.begin()) + delta + n) % n;
    return last = cycle[idx];
}
bool useScreen(int mode, bool primary, bool selected) {
    return mode == 2 || (mode == 1 ? primary : selected);
}
} // namespace dock
