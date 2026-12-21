/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Automatic focus. See ambient.h. */

#include "world/ambient.h"

#include "tuning/tunables.h"
#include "world/geometry.h"

#include <cmath>

namespace fgp {
namespace world {
namespace amb {

Params params(Ctx &ctx) {
    Params p;
    p.enabled = tunables::get(ctx, "ambient.enabled", 1) != 0;
    p.radius_hexes = tunables::get(ctx, "ambient.radius_hexes", 0);
    p.penalty_hexes = tunables::get(ctx, "ambient.angle_penalty_hexes", 0);
    p.back_angle_deg = tunables::get(ctx, "ambient.back_angle_deg", kHalfTurnDeg);
    p.back_radius_hexes = tunables::get(ctx, "ambient.back_radius_hexes", 0);
    p.margin_hexes = tunables::get(ctx, "ambient.switch_margin_hexes", 0);
    p.switch_ms = tunables::get(ctx, "ambient.switch_ms", 0);
    p.press_guard_ms = tunables::get(ctx, "ambient.press_guard_ms", 0);
    return p;
}

double score(const fgp_object &o, double ox, double oy, bool has_heading, double heading_deg,
             const Params &p) {
    const double d = o.hex_distance;
    if (d > p.radius_hexes)
        return -1;
    if (!has_heading)
        return d;
    const double off = ang_dist(heading_deg, angle_deg(double(o.hot_x) - ox, double(o.hot_y) - oy));
    if (off > p.back_angle_deg && d > p.back_radius_hexes)
        return -1;
    double s2 = 1;
    if (off < kQuarterTurnDeg) {
        const double s = std::sin(deg_to_rad(off));
        s2 = s * s;
    }
    return d + p.penalty_hexes * s2;
}

fgp_handle Ambient::update(const std::vector<fgp_object> &set, const Input &in, const Params &p) {
    const fgp_object *inc = nullptr;
    for (const fgp_object &o : set)
        if (o.handle == cur_)
            inc = &o;
    if (!inc)
        cur_ = FGP_HANDLE_NONE; /* vanished */
    if (!in.moving && !in.acquire) {
        challenger_ = FGP_HANDLE_NONE;
        return cur_;
    }
    const fgp_object *best = nullptr;
    double bs = 0;
    for (const fgp_object &o : set) {
        const double s = score(o, in.ox, in.oy, in.has_heading, in.heading_deg, p);
        if (s < 0)
            continue;
        if (!best || s < bs || (s == bs && o.handle < best->handle)) {
            best = &o;
            bs = s;
        }
    }
    const double is = inc ? score(*inc, in.ox, in.oy, in.has_heading, in.heading_deg, p) : -1;
    if (!best) {
        if (is < 0)
            cur_ = FGP_HANDLE_NONE; /* walked away from everything */
        challenger_ = FGP_HANDLE_NONE;
        return cur_;
    }
    if (cur_ == FGP_HANDLE_NONE || is < 0) {
        /* no incumbent, or it fell out of range or behind: take the best at once */
        cur_ = best->handle;
        challenger_ = FGP_HANDLE_NONE;
        return cur_;
    }
    if (best->handle == cur_ || bs + p.margin_hexes > is) {
        challenger_ = FGP_HANDLE_NONE;
        return cur_;
    }
    if (challenger_ != best->handle) {
        challenger_ = best->handle;
        challenger_since_ = in.now_us;
    }
    if (ms_between(challenger_since_, in.now_us) >= p.switch_ms) {
        cur_ = challenger_;
        challenger_ = FGP_HANDLE_NONE;
    }
    return cur_;
}

} // namespace amb
} // namespace world
} // namespace fgp
