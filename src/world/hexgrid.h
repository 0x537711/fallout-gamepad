/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * Twelve-direction hex stepping on the lattice of data/profiles/hex.json (architecture §3.10,
 * "Fallout's hex lattice"). Pure functions plus one host helper; the combat destination
 * (dest.cc) uses them.
 *
 * Directions are indices into Lattice::directions (lattice order: e, ene, ne, n, nw, wnw, w, wsw,
 * sw, s, se, ese). Six are neighbours; the six "between" directions alternate two neighbours.
 *
 * Angles here are the lattice's own convention: degrees counter-clockwise from screen east with
 * screen up positive (LatticeDirection::angle_deg). A stick (+y down) at (sx, sy) has the angle
 * stick_deg(sx, sy).
 *
 * Sector modes (dest.sectors):
 *   screen  the direction whose true screen angle (the angle of its net offset) is nearest. The
 *           lattice angles are uneven (0, 14, 37, 90, ...), so N and S own wide sectors and E/W
 *           narrow ones.
 *   even    twelve equal 30 degree sectors centred on 0, 30, 60, ... in lattice order.
 * A hysteresis keeps the current direction until another one is nearer by more than
 * `hysteresis_deg` (in the mode's own angle space), so a stick resting on a border does not flip.
 *
 * Stepping: Stepper holds a direction and its alternation phase. The first step of a "between"
 * direction goes to the neighbour whose own angle is nearer the stick; later steps alternate.
 * A neighbour direction always steps the same way.
 */
#ifndef FGP_WORLD_HEXGRID_H
#define FGP_WORLD_HEXGRID_H

#include "core/ctx_internal.h"
#include "world/lattice.h"

#include <cstdint>

namespace fgp {
namespace world {
namespace hexgrid {

enum class Sectors { Screen, Even };

/** "screen" / "even"; unknown text gives Screen. */
Sectors sectors_from_index(int enum_index);

/** Angle of a stick (+y down), degrees counter-clockwise from east, in (-180, 180]. */
double stick_deg(double sx, double sy);

/** Angle of a lattice step, same convention. */
double step_deg(const LatticeStep &s);

/** The direction the angle points to, -1 for an empty lattice. `current` (or -1) is kept unless
 *  another direction is nearer by more than hysteresis_deg. */
int direction_for(const Lattice &lat, Sectors mode, double deg, int current = -1,
                  double hysteresis_deg = 0);

/** One direction being stepped. */
struct Stepper {
    int dir = -1;
    bool second_next = false; /* between: the next step uses `second` */

    /** Start stepping in `dir`; for a between direction, the first step is the neighbour nearer
     *  `stick_deg`. */
    void start(const Lattice &lat, int dir, double stick_deg);
    /** The next step (and advances the alternation). An invalid direction gives (0, 0). */
    LatticeStep next(const Lattice &lat);
    /** The step next() would return, without advancing. */
    LatticeStep peek(const Lattice &lat) const;
};

/** Neighbour of `tile` by one lattice step, through the host: screen_to_tile of the tile centre
 *  plus (dx, dy). -1 when the host has no query_tile/screen_to_tile, the tile is not valid, or
 *  the point is off the grid. */
int32_t neighbour(Ctx &ctx, int32_t tile, const LatticeStep &step);

} // namespace hexgrid
} // namespace world
} // namespace fgp

#endif
