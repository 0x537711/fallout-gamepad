/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * Screen-angle helpers shared by the world focus modules (ambient, cycle, select) and the
 * offline choose-audit. Angles are degrees clockwise from screen-up in [0, 360): screen +y is
 * down, so a thing straight below the origin is at 180 and one to the right at 90. Sticks use
 * the same convention (+y down).
 */
#ifndef FGP_WORLD_GEOMETRY_H
#define FGP_WORLD_GEOMETRY_H

#include <cmath>
#include <cstdint>

namespace fgp {
namespace world {

/* Unit constants (not feel values). */
constexpr double kTurnDeg = 360.0;
constexpr double kHalfTurnDeg = 180.0;
constexpr double kQuarterTurnDeg = 90.0;
constexpr double kUsPerMs = 1000.0;

inline double deg_to_rad(double d) {
    return d * std::acos(-1.0) / kHalfTurnDeg;
}

/** Wrap into [0, 360). */
inline double wrap_deg(double d) {
    d = std::fmod(d, kTurnDeg);
    if (d < 0)
        d += kTurnDeg;
    return d;
}

/** Angle of (dx, dy), clockwise from screen-up, in [0, 360). (0, 0) gives 0. */
inline double angle_deg(double dx, double dy) {
    if (dx == 0 && dy == 0)
        return 0;
    return wrap_deg(std::atan2(dx, -dy) * kHalfTurnDeg / std::acos(-1.0));
}

/** Smallest absolute difference between two angles, [0, 180]. */
inline double ang_dist(double a, double b) {
    double d = std::fabs(wrap_deg(a) - wrap_deg(b));
    return d > kHalfTurnDeg ? kTurnDeg - d : d;
}

/** Signed clockwise offset from a to b, (-180, 180]. */
inline double ang_signed(double a, double b) {
    double d = wrap_deg(b - a);
    return d > kHalfTurnDeg ? d - kTurnDeg : d;
}

inline double ms_between(uint64_t from_us, uint64_t to_us) {
    return to_us >= from_us ? double(to_us - from_us) / kUsPerMs : 0;
}

} // namespace world
} // namespace fgp

#endif
