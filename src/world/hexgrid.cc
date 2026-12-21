/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Twelve-direction hex stepping. See hexgrid.h. */

#include "world/hexgrid.h"

#include "world/geometry.h"

#include <cmath>
#include <cstring>

namespace fgp {
namespace world {
namespace hexgrid {

namespace {

constexpr double kRadToDeg = kHalfTurnDeg / 3.14159265358979323846;

/* Signed difference b - a folded into (-180, 180]; absolute value returned. */
double deg_dist(double a, double b) {
    double d = std::fmod(std::fabs(b - a), kTurnDeg);
    return d > kHalfTurnDeg ? kTurnDeg - d : d;
}

double centre_deg(const Lattice &lat, Sectors mode, size_t i) {
    if (mode == Sectors::Even)
        return kTurnDeg * double(i) / double(lat.directions.size());
    return step_deg(lat.directions[i].net);
}

} // namespace

Sectors sectors_from_index(int enum_index) {
    return enum_index == 1 ? Sectors::Even : Sectors::Screen;
}

double stick_deg(double sx, double sy) {
    return std::atan2(-sy, sx) * kRadToDeg;
}

double step_deg(const LatticeStep &s) {
    return std::atan2(-double(s.dy), double(s.dx)) * kRadToDeg;
}

int direction_for(const Lattice &lat, Sectors mode, double deg, int current,
                  double hysteresis_deg) {
    const size_t n = lat.directions.size();
    if (n == 0)
        return -1;
    int best = 0;
    double best_d = kTurnDeg;
    for (size_t i = 0; i < n; ++i) {
        const double d = deg_dist(deg, centre_deg(lat, mode, i));
        if (d < best_d) {
            best_d = d;
            best = int(i);
        }
    }
    if (current >= 0 && size_t(current) < n && current != best) {
        const double dc = deg_dist(deg, centre_deg(lat, mode, size_t(current)));
        if (dc - best_d <= hysteresis_deg)
            return current;
    }
    return best;
}

void Stepper::start(const Lattice &lat, int d, double stick) {
    dir = d;
    second_next = false;
    if (d < 0 || size_t(d) >= lat.directions.size())
        return;
    const LatticeDirection &ld = lat.directions[size_t(d)];
    if (ld.between)
        second_next = deg_dist(stick, step_deg(ld.second)) < deg_dist(stick, step_deg(ld.first));
}

LatticeStep Stepper::peek(const Lattice &lat) const {
    if (dir < 0 || size_t(dir) >= lat.directions.size())
        return LatticeStep();
    const LatticeDirection &ld = lat.directions[size_t(dir)];
    return ld.between && second_next ? ld.second : ld.first;
}

LatticeStep Stepper::next(const Lattice &lat) {
    const LatticeStep s = peek(lat);
    if (dir >= 0 && size_t(dir) < lat.directions.size() && lat.directions[size_t(dir)].between)
        second_next = !second_next;
    return s;
}

int32_t neighbour(Ctx &ctx, int32_t tile, const LatticeStep &step) {
    if (tile < 0 || !ctx.host.query_tile || !ctx.host.screen_to_tile)
        return -1;
    fgp_tile_info ti;
    std::memset(&ti, 0, sizeof ti);
    if (ctx.host.query_tile(ctx.host.user, tile, &ti) != 1 || !ti.valid)
        return -1;
    return ctx.host.screen_to_tile(ctx.host.user, ti.x + step.dx, ti.y + step.dy);
}

} // namespace hexgrid
} // namespace world
} // namespace fgp
