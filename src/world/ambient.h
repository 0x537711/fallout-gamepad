/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * Automatic (ambient) focus (architecture §3.7 "Automatic focus", UX §4.3 "Automatic focus").
 * The thing the character is heading for is focused without input.
 *
 *   eligible  hex_distance <= ambient.radius_hexes; more than ambient.back_angle_deg off the
 *             heading only within ambient.back_radius_hexes. Without a heading yet (no step
 *             walked on this map) every thing in the radius is eligible.
 *   score     hex_distance + ambient.angle_penalty_hexes x sin^2(off-heading angle), the full
 *             penalty beyond 90 degrees. Lower is better; ties by handle.
 *   switch    a newcomer must beat the incumbent by ambient.switch_margin_hexes, continuously
 *             for ambient.switch_ms, and only while the character moves: standing still never
 *             changes it. An incumbent that vanished (no longer in the set) is dropped at once;
 *             a replacement is taken only while moving, or when `acquire` is set (first focus
 *             on a map).
 *
 * Pure: the caller passes the set, origin, heading, movement and clock.
 */
#ifndef FGP_WORLD_AMBIENT_H
#define FGP_WORLD_AMBIENT_H

#include "core/ctx_internal.h"

#include <cstdint>
#include <vector>

namespace fgp {
namespace world {
namespace amb {

struct Params {
    bool enabled = true;
    double radius_hexes = 0, penalty_hexes = 0, back_angle_deg = 0, back_radius_hexes = 0;
    double margin_hexes = 0, switch_ms = 0, press_guard_ms = 0;
};

Params params(Ctx &ctx);

/** Score of o (lower is better), or a negative value when o is not eligible. */
double score(const fgp_object &o, double ox, double oy, bool has_heading, double heading_deg,
             const Params &p);

struct Input {
    double ox = 0, oy = 0;
    bool has_heading = false;
    double heading_deg = 0;
    bool moving = false;
    bool acquire = false; /* take the best now even when standing (first focus on a map) */
    uint64_t now_us = 0;
};

class Ambient {
public:
    /** One tick. Returns the automatic focus (FGP_HANDLE_NONE: none). */
    fgp_handle update(const std::vector<fgp_object> &set, const Input &in, const Params &p);
    fgp_handle current() const { return cur_; }
    void reset() { *this = Ambient(); }
    /** Forget the incumbent (a chosen focus lapsed: start again from the best). */
    void clear() { cur_ = FGP_HANDLE_NONE, challenger_ = FGP_HANDLE_NONE; }
    fgp_handle challenger() const { return challenger_; }
    /** Make h the incumbent (the press guard put the focus back on it). */
    void force(fgp_handle h) { cur_ = h, challenger_ = FGP_HANDLE_NONE; }

private:
    fgp_handle cur_ = FGP_HANDLE_NONE;
    fgp_handle challenger_ = FGP_HANDLE_NONE;
    uint64_t challenger_since_ = 0;
};

} // namespace amb
} // namespace world
} // namespace fgp

#endif
