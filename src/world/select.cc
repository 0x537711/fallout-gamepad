/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Browse with the right stick. See select.h. */

#include "world/select.h"

#include "tuning/tunables.h"
#include "world/geometry.h"

#include <algorithm>
#include <cmath>

namespace fgp {
namespace world {
namespace sel {
namespace {

/* Angles closer than this count as equal (floating point slack, not a feel value). */
constexpr double kEps = 1e-6;

/* Page order: screen distance, then hex distance, then bearing (clockwise), then handle. */
bool nearer(const Slot &a, const Slot &b) {
    if (a.dist_px != b.dist_px)
        return a.dist_px < b.dist_px;
    if (a.hex != b.hex)
        return a.hex < b.hex;
    if (a.true_deg != b.true_deg)
        return a.true_deg < b.true_deg;
    return a.handle < b.handle;
}

} // namespace

Params params(Ctx &ctx) {
    Params p;
    p.engage = tunables::get(ctx, "select.engage", 0);
    p.release = tunables::get(ctx, "select.release", 0);
    p.max_angle_deg = tunables::get(ctx, "select.max_angle_deg", 0);
    p.tie_deg = tunables::get(ctx, "select.tie_deg", 0);
    p.hysteresis_deg = tunables::get(ctx, "select.hysteresis_deg", 0);
    p.smooth_ms = tunables::get(ctx, "select.smooth_ms", 0);
    p.latch_ms = tunables::get(ctx, "select.latch_ms", 0);
    p.radius_hexes = tunables::get(ctx, "select.radius_hexes", 0);
    p.max_slots = std::max(0, static_cast<int>(tunables::get(ctx, "select.max_slots", 0)));
    return p;
}

std::vector<fgp_object> scope(const std::vector<fgp_object> &set, double radius_hexes) {
    std::vector<fgp_object> out;
    for (const fgp_object &o : set)
        if (radius_hexes <= 0 || o.hex_distance <= radius_hexes)
            out.push_back(o);
    return out;
}

std::vector<fgp_handle> unpointable(const std::vector<fgp_object> &set, double ox, double oy,
                                    const Params &p) {
    std::vector<fgp_object> pointable;
    std::vector<fgp_handle> out;
    for (const fgp_object &o : set) {
        if (o.kind == FGP_OBJ_PLAYER)
            out.push_back(o.handle);
        else if (p.radius_hexes > 0 && o.hex_distance > p.radius_hexes)
            out.push_back(o.handle);
        else
            pointable.push_back(o);
    }
    for (const Page &pg : paginate(pointable, ox, oy, p))
        for (const Slot &sl : pg)
            if (sl.shadowed)
                out.push_back(sl.handle);
    return out;
}

bool sprite_origin(const fgp_rect &r, double *x, double *y) {
    if (r.w <= 0 || r.h <= 0)
        return false;
    /* the adapter's hotPoint starts at the middle column, 3/5 of the way down */
    constexpr int kHotNum = 3, kHotDen = 5;
    *x = double(r.x) + double((r.w - 1) / 2);
    *y = double(r.y) + double((r.h - 1) * kHotNum / kHotDen);
    return true;
}

void assign(Page &page, double tie_deg) {
    const size_t n = page.size();
    if (n == 0)
        return;
    for (size_t i = 0; i < n; ++i) {
        Slot &s = page[i];
        s.deg = s.true_deg;
        s.shadowed = false;
        for (size_t j = 0; j < i && !s.shadowed; ++j)
            if (ang_dist(page[j].true_deg, s.true_deg) <= tie_deg + kEps)
                s.shadowed = true;
    }
    /* slices: the stick angles nearer to this bearing than to any other (midpoints) */
    if (n == 1) {
        page[0].lo = wrap_deg(page[0].deg - kHalfTurnDeg);
        page[0].width = kTurnDeg;
        return;
    }
    std::vector<size_t> idx(n);
    for (size_t i = 0; i < n; ++i)
        idx[i] = i;
    std::sort(idx.begin(), idx.end(), [&](size_t a, size_t b) {
        if (page[a].deg != page[b].deg)
            return page[a].deg < page[b].deg;
        return a < b;
    });
    for (size_t k = 0; k < n; ++k) {
        Slot &s = page[idx[k]];
        const Slot &prev = page[idx[(k + n - 1) % n]];
        const Slot &next = page[idx[(k + 1) % n]];
        const double gp = wrap_deg(s.deg - prev.deg);
        const double gn = wrap_deg(next.deg - s.deg);
        s.lo = wrap_deg(s.deg - gp / 2);
        s.width = (gp + gn) / 2;
    }
}

std::vector<Page> paginate(const std::vector<fgp_object> &sc, double ox, double oy,
                           const Params &p) {
    std::vector<Slot> all;
    all.reserve(sc.size());
    for (const fgp_object &o : sc) {
        Slot s;
        s.handle = o.handle;
        s.hex = o.hex_distance;
        const double dx = double(o.hot_x) - ox, dy = double(o.hot_y) - oy;
        s.dist_px = std::hypot(dx, dy);
        s.true_deg = angle_deg(dx, dy);
        all.push_back(s);
    }
    std::sort(all.begin(), all.end(), nearer);
    std::vector<Page> pages;
    const size_t per = p.max_slots > 0 ? size_t(p.max_slots) : std::max<size_t>(1, all.size());
    for (size_t i = 0; i < all.size(); i += per) {
        Page pg(all.begin() + long(i), all.begin() + long(std::min(all.size(), i + per)));
        assign(pg, p.tie_deg);
        pages.push_back(pg);
    }
    return pages;
}

int pick(const Page &page, double deg, int current, const Params &p) {
    /* THE RULE: the smallest angle to the stick, within max_angle_deg ... */
    double bd = kTurnDeg;
    for (const Slot &s : page)
        bd = std::min(bd, ang_dist(deg, s.deg));
    if (page.empty() || bd > p.max_angle_deg + kEps)
        return -1;
    /* ... near-ties (within tie_deg of it) to the nearest: the page is in distance order */
    int best = -1;
    for (size_t i = 0; i < page.size() && best < 0; ++i) {
        const double d = ang_dist(deg, page[i].deg);
        if (d <= bd + p.tie_deg + kEps && d <= p.max_angle_deg + kEps)
            best = static_cast<int>(i);
    }
    /* hysteresis: the current thing stays unless the pick is closer by the margin, capped at
       half the angle between the two so a stick held on the pick's bearing still reaches it */
    if (current >= 0 && current < int(page.size()) && best != current) {
        const double db = ang_dist(deg, page[size_t(best)].deg);
        const double dc = ang_dist(deg, page[size_t(current)].deg);
        const double gap = ang_dist(page[size_t(best)].deg, page[size_t(current)].deg);
        const double h = std::min(p.hysteresis_deg, gap / 2);
        if (dc <= p.max_angle_deg + kEps && dc < db + h)
            best = current;
    }
    return best;
}

/* ---- Browser ---- */

bool Browser::begin(const std::vector<fgp_object> &set, double ox, double oy, fgp_handle previous,
                    const Params &p, uint64_t now_us) {
    *this = Browser();
    active_ = true;
    ox_ = ox;
    oy_ = oy;
    previous_ = previous;
    last_us_ = now_us;
    pages_ = paginate(scope(set, p.radius_hexes), ox, oy, p);
    for (const Page &pg : pages_)
        total_ += static_cast<int>(pg.size());
    return total_ > 0;
}

const Page *Browser::current_page() const {
    if (page_ < 0 || page_ >= int(pages_.size()))
        return nullptr;
    return &pages_[size_t(page_)];
}

fgp_handle Browser::highlighted() const {
    const Page *pg = current_page();
    if (!active_ || !engaged_ || !pg || cur_ < 0 || cur_ >= int(pg->size()))
        return FGP_HANDLE_NONE;
    return (*pg)[size_t(cur_)].handle;
}

int Browser::first_pos() const {
    int n = 0;
    for (int i = 0; i < page_ && i < int(pages_.size()); ++i)
        n += static_cast<int>(pages_[size_t(i)].size());
    return total_ > 0 ? n + 1 : 0;
}

int Browser::last_pos() const {
    const Page *pg = current_page();
    return pg ? first_pos() + static_cast<int>(pg->size()) - 1 : 0;
}

bool Browser::page(int delta) {
    const int n = static_cast<int>(pages_.size());
    if (!active_ || n <= 1)
        return false;
    page_ = ((page_ + delta) % n + n) % n;
    latched_ = FGP_HANDLE_NONE;
    cur_ = -1;
    return true;
}

void Browser::drop(fgp_handle h) {
    const fgp_handle hl = highlighted();
    for (size_t i = 0; i < pages_.size(); ++i) {
        Page &pg = pages_[i];
        auto it = std::find_if(pg.begin(), pg.end(), [h](const Slot &s) { return s.handle == h; });
        if (it == pg.end())
            continue;
        pg.erase(it);
        --total_;
        if (pg.empty()) {
            pages_.erase(pages_.begin() + long(i));
            if (page_ > int(i) || page_ >= int(pages_.size()))
                page_ = page_ > 0 ? page_ - 1 : 0;
        }
        break;
    }
    if (latched_ == h)
        latched_ = FGP_HANDLE_NONE;
    cur_ = -1;
    const Page *pg = current_page();
    if (pg && hl != FGP_HANDLE_NONE && hl != h)
        for (size_t i = 0; i < pg->size(); ++i)
            if ((*pg)[i].handle == hl)
                cur_ = static_cast<int>(i);
    /* the highlighted thing vanished: the stick has to move again (directions stay fixed) */
}

void Browser::update(float x, float y, uint64_t now_us, const Params &p) {
    if (!active_)
        return;
    const double dt = ms_between(last_us_, now_us);
    last_us_ = now_us;
    const double mag = std::hypot(double(x), double(y));
    const Page *pg = current_page();
    if (!engaged_) {
        if (mag < p.engage || mag <= 0)
            return;
        engaged_ = true;
        sx_ = x / mag;
        sy_ = y / mag;
        deg_ = angle_deg(sx_, sy_);
        latched_ = FGP_HANDLE_NONE;
        cur_ = pg ? pick(*pg, deg_, -1, p) : -1;
        return;
    }
    if (mag < p.release || mag <= 0) {
        latched_ = highlighted();
        let_go_us_ = now_us;
        engaged_ = false;
        cur_ = -1;
        return;
    }
    const double ux = x / mag, uy = y / mag;
    const double a = p.smooth_ms <= 0 ? 1.0 : 1.0 - std::exp(-dt / p.smooth_ms);
    sx_ += a * (ux - sx_);
    sy_ += a * (uy - sy_);
    if (sx_ != 0 || sy_ != 0)
        deg_ = angle_deg(sx_, sy_);
    cur_ = pg ? pick(*pg, deg_, cur_, p) : -1;
}

fgp_handle Browser::release(uint64_t now_us, const Params &p) {
    fgp_handle out = FGP_HANDLE_NONE;
    if (active_) {
        if (engaged_)
            out = highlighted();
        else if (latched_ != FGP_HANDLE_NONE && ms_between(let_go_us_, now_us) <= p.latch_ms)
            out = latched_;
    }
    active_ = false;
    engaged_ = false;
    cur_ = -1;
    return out;
}

void Browser::cancel() {
    active_ = false;
    engaged_ = false;
    cur_ = -1;
    latched_ = FGP_HANDLE_NONE;
}

} // namespace sel
} // namespace world
} // namespace fgp
