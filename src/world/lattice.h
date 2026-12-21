/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * The hex lattice in screen space (architecture §3.10), loaded from the profile data file
 * data/profiles/hex.json (schema data/schema/hex.schema.json). The library never does engine tile
 * arithmetic: the neighbour of tile t in a direction is
 *   screen_to_tile(query_tile(t).x + dx, query_tile(t).y + dy)
 * with (dx, dy) from here. hexgrid.cc (M02) builds the twelve-direction stepper on this.
 */
#ifndef FGP_WORLD_LATTICE_H
#define FGP_WORLD_LATTICE_H

#include <cstdint>
#include <string>
#include <vector>

namespace fgp {
namespace world {

struct LatticeStep {
    int32_t dx = 0, dy = 0;
};

/** One of the twelve directions. A neighbour direction has first == second; a "between"
 *  direction alternates first, second, first, ... */
struct LatticeDirection {
    std::string name;
    double angle_deg = 0; /* screen angle, counter-clockwise from east (reference only) */
    bool between = false;
    LatticeStep first, second;
    LatticeStep net; /* between: first + second; neighbour: the step itself */
};

struct Lattice {
    std::string name;
    int32_t box_w = 0, box_h = 0;       /* the tile's drawn box */
    int32_t centre_x = 0, centre_y = 0; /* centre offset from the box's top-left */
    std::vector<LatticeDirection>
        directions; /* in lattice order, starting east, counter-clockwise */
    const LatticeDirection *find(const char *name) const;
};

/** Load the lattice of `profile` from the embedded data/profiles/hex.json. false with *err (file
 *  and JSON path) when the profile is unknown or the data is malformed. */
bool load_lattice(const char *profile, Lattice *out, std::string *err);

/** Same, from a given document text (tests, mod data). */
bool parse_lattice(const char *text, size_t len, const char *origin, const char *profile,
                   Lattice *out, std::string *err);

} // namespace world
} // namespace fgp

#endif
