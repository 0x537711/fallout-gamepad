/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* D-pad stepping. See cycle.h. */

#include "world/cycle.h"

#include "tuning/tunables.h"
#include "world/candidates.h"
#include "world/geometry.h"

#include <algorithm>
#include <cmath>

namespace fgp {
namespace world {
namespace cyc {

Params params(Ctx &ctx) {
    Params p;
    const int o = static_cast<int>(tunables::get(ctx, "cycle.order", 0));
    p.order = o == int(Order::Clockwise)     ? Order::Clockwise
              : o == int(Order::LeftToRight) ? Order::LeftToRight
                                             : Order::Distance;
    p.freeze_ms = tunables::get(ctx, "cycle.freeze_ms", 0);
    p.freeze_hexes = tunables::get(ctx, "cycle.freeze_hexes", 0);
    const int e = static_cast<int>(tunables::get(ctx, "cycle.empty_loot", 0));
    p.empty_loot = e == int(EmptyLoot::Demote) ? EmptyLoot::Demote
                   : e == int(EmptyLoot::Skip) ? EmptyLoot::Skip
                                               : EmptyLoot::Off;
    return p;
}

const char *empty_loot_name(EmptyLoot e) {
    switch (e) {
    case EmptyLoot::Demote:
        return "demote";
    case EmptyLoot::Skip:
        return "skip";
    case EmptyLoot::Off:
        break;
    }
    return "off";
}

const char *filter_name(Filter f) {
    return f == Filter::Loot ? "loot" : "all";
}

void step_filter(std::vector<fgp_object> *set, std::vector<int> *groups, EmptyLoot e, Filter f,
                 const std::vector<fgp_handle> &d_pad_only) {
    if (e == EmptyLoot::Off && f == Filter::All)
        return;
    const bool had_groups = !groups->empty();
    bool remap = e == EmptyLoot::Demote;
    std::vector<fgp_object> keep;
    std::vector<int> kg;
    keep.reserve(set->size());
    kg.reserve(set->size());
    for (size_t i = 0; i < set->size(); ++i) {
        const fgp_object &o = (*set)[i];
        const int g = i < groups->size() ? (*groups)[i] : 0;
        if (f == Filter::Loot && !is_lootable(o))
            continue;
        const bool empty = is_empty_loot(o);
        bool last = e == EmptyLoot::Demote && empty;
        if (e == EmptyLoot::Skip && empty) {
            if (std::find(d_pad_only.begin(), d_pad_only.end(), o.handle) == d_pad_only.end())
                continue;
            last = remap = true; /* only the D-pad reaches it: kept, last */
        }
        keep.push_back(o);
        kg.push_back(2 * g + (last ? 1 : 0));
    }
    set->swap(keep);
    if (remap) {
        groups->swap(kg);
    } else if (had_groups) {
        for (int &g : kg)
            g /= 2;
        groups->swap(kg);
    } else {
        groups->clear();
    }
}

std::vector<int> target_groups(const std::vector<fgp_object> &set) {
    std::vector<int> g;
    g.reserve(set.size());
    for (const fgp_object &ob : set)
        g.push_back(std::max(0, target_group(ob)));
    return g;
}

std::vector<fgp_handle> order(const std::vector<fgp_object> &set, Order o, double ox, double oy,
                              bool groups) {
    return order(set, o, ox, oy, groups ? target_groups(set) : std::vector<int>());
}

std::vector<fgp_handle> order(const std::vector<fgp_object> &set, Order o, double ox, double oy,
                              const std::vector<int> &groups) {
    struct E {
        fgp_handle h;
        int group, hex, x, y;
        double deg;
    };
    std::vector<E> es;
    es.reserve(set.size());
    for (size_t i = 0; i < set.size(); ++i) {
        const fgp_object &ob = set[i];
        const int g = i < groups.size() ? groups[i] : 0;
        es.push_back({ob.handle, g, ob.hex_distance, ob.hot_x, ob.hot_y,
                      angle_deg(double(ob.hot_x) - ox, double(ob.hot_y) - oy)});
    }
    std::sort(es.begin(), es.end(), [o](const E &a, const E &b) {
        if (a.group != b.group)
            return a.group < b.group;
        switch (o) {
        case Order::Distance:
            if (a.hex != b.hex)
                return a.hex < b.hex;
            if (a.deg != b.deg)
                return a.deg < b.deg;
            break;
        case Order::Clockwise:
            if (a.deg != b.deg)
                return a.deg < b.deg;
            if (a.hex != b.hex)
                return a.hex < b.hex;
            break;
        case Order::LeftToRight:
            if (a.x != b.x)
                return a.x < b.x;
            if (a.y != b.y)
                return a.y < b.y;
            break;
        }
        return a.h < b.h;
    });
    std::vector<fgp_handle> out;
    out.reserve(es.size());
    for (const E &e : es)
        out.push_back(e.h);
    return out;
}

bool Stepper::frozen(uint64_t now_us, double walked, const Params &p) const {
    if (order_.empty())
        return false;
    if (ms_between(last_press_us_, now_us) > p.freeze_ms)
        return false;
    if (p.freeze_hexes > 0 && walked - walked_at_ >= p.freeze_hexes)
        return false;
    return true;
}

StepResult Stepper::step(int dir, fgp_handle current, const std::vector<fgp_object> &set, double ox,
                         double oy, bool groups, uint64_t now_us, double walked, const Params &p) {
    return step(dir, current, set, ox, oy, groups ? target_groups(set) : std::vector<int>(), now_us,
                walked, p);
}

StepResult Stepper::step(int dir, fgp_handle current, const std::vector<fgp_object> &set, double ox,
                         double oy, const std::vector<int> &groups, uint64_t now_us, double walked,
                         const Params &p) {
    const std::vector<fgp_handle> fresh = order(set, p.order, ox, oy, groups);
    if (!frozen(now_us, walked, p)) {
        order_ = fresh;
        walked_at_ = walked;
    } else {
        /* vanished entries drop out, newcomers append (in their own order) */
        std::vector<fgp_handle> kept;
        for (fgp_handle h : order_)
            if (std::find(fresh.begin(), fresh.end(), h) != fresh.end())
                kept.push_back(h);
        for (fgp_handle h : fresh)
            if (std::find(kept.begin(), kept.end(), h) == kept.end())
                kept.push_back(h);
        order_.swap(kept);
    }
    last_press_us_ = now_us;
    StepResult r;
    r.count = static_cast<int>(order_.size());
    if (order_.empty())
        return r;
    const int n = r.count;
    const auto it = std::find(order_.begin(), order_.end(), current);
    int idx;
    if (it == order_.end() || current == FGP_HANDLE_NONE) {
        idx = dir > 0 ? 0 : n - 1;
    } else {
        const int at = static_cast<int>(it - order_.begin());
        idx = at + (dir > 0 ? 1 : -1);
        if (idx >= n) {
            idx = 0;
            r.wrapped = true;
        } else if (idx < 0) {
            idx = n - 1;
            r.wrapped = true;
        }
    }
    r.handle = order_[size_t(idx)];
    r.pos = idx + 1;
    return r;
}

} // namespace cyc
} // namespace world
} // namespace fgp
