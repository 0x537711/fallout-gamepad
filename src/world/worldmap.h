/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * World map (architecture §3.12, UX §4.16; task WM1). Module `worldmap`: there is no marker.
 * Active while the context chain contains `worldmap` and the host reports the world map up
 * (query_worldmap: active). Every feel value is a tunable (worldmap.*, stick.menu_*,
 * cycle.freeze_ms).
 *
 *   STEERING. While the left stick has the `steer_party` role and is deflected past
 *     stick.menu_engage (released below stick.menu_release), FGP_CMD_WORLDMAP_TRAVEL goes to the
 *     party position plus worldmap.steer_lookahead_px along the stick angle (+y is down on the
 *     map as on the screen), clamped to the world. Re-issued when the angle has turned by more
 *     than worldmap.steer_reissue_deg, when less than half the look-ahead remains, or when the
 *     host reports the party no longer travelling; never sooner than worldmap.steer_min_issue_ms
 *     after the last one. A destination within the click radius of the party (kEnterRadius,
 *     the world map's "click on the party" test) is never sent: that click would enter a
 *     location. Steering clears the chosen place. Release: FGP_CMD_STOP_MOVE, performed at the
 *     WORLDMAP safe point, where it means "stop travelling".
 *   SETTLING. Once the party has stopped after steering: the place the host reports the party
 *     on (FGP_MP_CURRENT), else the nearest known place within worldmap.settle_px, becomes the
 *     chosen place, so A enters it.
 *   PLACE STEPPING. worldmap.place_next / place_prev (D-pad right / left) step through the
 *     known places (enum_map_points), nearest to the party first (ties by id), frozen like world
 *     stepping (cycle.h): the order is kept until cycle.freeze_ms after the last step or until
 *     the party moves; with no chosen place in the order, next takes the first and prev the
 *     last; both wrap. The chosen place gets a ring (radius worldmap.settle_px) and its name with
 *     the A glyph on the overlay.
 *   LIST SYNC. A step moves the focus graph's focus to the location-list row whose item_key
 *     answers the place's id (the world-map list panel graph, data/screens/<p>/worldmap.json);
 *     focus landing on such a row by other means (D-pad up/down, also the row a move at the
 *     visible end scrolls onto) chooses that place. One selection throughout. A place whose row
 *     is scrolled out of view is scrolled into it first: query_int("worldmap.list_index", id)
 *     (the place's position in the full list) against the visible rows' gives the direction
 *     and the number of line steps, focus::request_scroll clicks the list's own scroll control,
 *     and the row gets the focus once it shows (dropped at the list's true end).
 *   A  (worldmap.activate) while travelling to the chosen place: stop. With none chosen and
 *      the list focus on a place row: that place becomes the chosen one first (A acts on the
 *      focused row). With a place chosen that the party is on (FGP_MP_CURRENT): enter it
 *      (WORLDMAP_TRAVEL to the party's own position, the map's click on the party). With a
 *      place chosen elsewhere: travel to it. With none chosen (no list focus) and the party on
 *      a place: enter it.
 *   B  (worldmap.cancel) while travelling: stop; otherwise clear the chosen place.
 *   X  (worldmap.town) the Town/World key (host key "t").
 *
 * MEASUREMENT (state JSON modules.worldmap, for the live checks): off_map counts ticks that
 * start a run of party positions outside the world; stuck counts steering episodes in which the
 * party did not move for kStuckUs while the stick was engaged and its destination not clamped
 * against the world edge; runaway counts releases after which the party still moved kStuckUs
 * later; rest_ms is the time since the party position last changed; steer_dx / steer_dy are
 * the party's displacement over the last steering episode.
 */
#ifndef FGP_WORLD_WORLDMAP_H
#define FGP_WORLD_WORLDMAP_H

#include "core/ctx_internal.h"

#include <cstdint>
#include <vector>

namespace fgp {
namespace world {
namespace worldmap {

/** The world map's own "click on the party" radius (engine worldmap.cc): a travel destination
 *  closer than this on both axes enters the location the party is on. */
constexpr int32_t kEnterRadius = 5;

struct Point {
    double x = 0, y = 0;
};

/** Steering destination: `party` plus `lookahead` along (ax, ay) (any length, not 0), clamped
 *  to [0, w-1] x [0, h-1] (no clamp when w or h <= 0). *clamped tells whether the clamp moved
 *  it. Pure. */
Point steer_target(Point party, double ax, double ay, double lookahead, int32_t w, int32_t h,
                   bool *clamped);

/** Ids of `pts` ordered by distance from `party`, nearest first, ties by id. Pure. */
std::vector<int32_t> place_order(const std::vector<fgp_map_point> &pts, Point party);

/** Smallest absolute difference of two angles in degrees (0..180). Pure. */
double angle_diff_deg(double a_rad, double b_rad);

struct Info {
    bool active = false;
    bool engaged = false;   /* steering */
    int32_t chosen = -1;    /* chosen place id, -1 none */
    int32_t travel_to = -1; /* place A sent the party to, until it arrives or stops */
    int issues = 0, stops = 0, enters = 0, travels = 0;
    int stuck = 0, off_map = 0, runaway = 0;
};
Info info(Ctx &ctx);

} // namespace worldmap
} // namespace world
} // namespace fgp

#endif
