/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Browse on hold LB. See select.h. */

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

bool free_slot(const std::vector<double> &taken, double deg, double sep) {
    for (double a : taken)
        if (ang_dist(a, deg) < sep - kEps)
            return false;
    return true;
}

/* Middle of the widest gap between the taken angles (taken is not empty). */
double widest_gap_mid(std::vector<double> taken) {
    std::sort(taken.begin(), taken.end());
    double best_gap = -1, best_mid = 0;
    for (size_t i = 0; i < taken.size(); ++i) {
        const double a = taken[i];
        const double b = i + 1 < taken.size() ? taken[i + 1] : taken[0] + kTurnDeg;
        const double gap = b - a;
        if (gap > best_gap) {
            best_gap = gap;
            best_mid = wrap_deg(a + gap / 2);
        }
    }
    return best_mid;
}

} // namespace

Params params(Ctx &ctx) {
    Params p;
    p.engage = tunables::get(ctx, "select.engage", 0);
    p.release = tunables::get(ctx, "select.release", 0);
    p.max_angle_deg = tunables::get(ctx, "select.max_angle_deg", 0);
    p.min_sep_deg = tunables::get(ctx, "select.min_sep_deg", 0);
    p.hysteresis_deg = tunables::get(ctx, "select.hysteresis_deg", 0);
    p.smooth_ms = tunables::get(ctx, "select.smooth_ms", 0);
    p.latch_ms = tunables::get(ctx, "select.latch_ms", 0);
    p.radius_hexes = tunables::get(ctx, "select.radius_hexes", 0);
    p.max_slots = std::max(1, static_cast<int>(tunables::get(ctx, "select.max_slots", 1)));
    return p;
}

std::vector<fgp_object> scope(const std::vector<fgp_object> &set, double radius_hexes) {
    std::vector<fgp_object> out;
    for (const fgp_object &o : set)
        if (radius_hexes <= 0 || o.hex_distance <= radius_hexes)
            out.push_back(o);
    return out;
}

void assign(Page &page, double min_sep_deg) {
    const size_t n = page.size();
    if (n == 0)
        return;
    double sep = min_sep_deg;
    if (double(n) * sep > kTurnDeg)
        sep = kTurnDeg / double(n);
    std::vector<double> taken;
    taken.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        Slot &s = page[i];
        int anchor = -1;
        for (size_t j = 0; j < taken.size() && anchor < 0; ++j)
            if (ang_dist(taken[j], s.true_deg) < sep - kEps)
                anchor = static_cast<int>(j); /* the nearest thing it collides with */
        if (anchor < 0) {
            s.deg = s.true_deg;
        } else {
            const double base = taken[size_t(anchor)];
            const double side = ang_signed(base, s.true_deg) >= 0 ? 1.0 : -1.0;
            bool found = false;
            for (size_t k = 1; k <= n && !found; ++k) {
                for (double dir : {side, -side}) {
                    const double c = wrap_deg(base + dir * double(k) * sep);
                    if (free_slot(taken, c, sep)) {
                        s.deg = c;
                        found = true;
                        break;
                    }
                }
            }
            if (!found)
                s.deg = widest_gap_mid(taken);
        }
        taken.push_back(s.deg);
    }
    /* slices: between the midpoints to the neighbours (by assigned angle) */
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
    std::sort(all.begin(), all.end(), [](const Slot &a, const Slot &b) {
        if (a.dist_px != b.dist_px)
            return a.dist_px < b.dist_px;
        if (a.hex != b.hex)
            return a.hex < b.hex;
        if (a.true_deg != b.true_deg)
            return a.true_deg < b.true_deg; /* clockwise */
        return a.handle < b.handle;
    });
    std::vector<Page> pages;
    const size_t per = size_t(std::max(1, p.max_slots));
    for (size_t i = 0; i < all.size(); i += per) {
        Page pg(all.begin() + long(i), all.begin() + long(std::min(all.size(), i + per)));
        assign(pg, p.min_sep_deg);
        pages.push_back(pg);
    }
    return pages;
}

int pick(const Page &page, double deg, int current, const Params &p) {
    if (page.empty())
        return -1;
    int best = 0;
    double bd = ang_dist(deg, page[0].deg);
    for (size_t i = 1; i < page.size(); ++i) {
        const double d = ang_dist(deg, page[i].deg);
        if (d < bd) {
            bd = d;
            best = static_cast<int>(i);
        }
    }
    if (current >= 0 && current < int(page.size()) && best != current) {
        const double dc = ang_dist(deg, page[size_t(current)].deg);
        const double gap = ang_dist(page[size_t(best)].deg, page[size_t(current)].deg);
        const double h = std::min(p.hysteresis_deg, gap / 2);
        if (bd + h >= dc) {
            best = current;
            bd = dc;
        }
    }
    return bd <= p.max_angle_deg ? best : -1;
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
