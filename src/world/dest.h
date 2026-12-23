/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * Combat destination hex (architecture §3.10, UX §4.4 "Destination hex", §1.3 "Hex steps").
 * Module `dest`, after `candidates` and before `world_focus` and `world_act` (it claims A and B
 * before they see them), before `camera` and `pointer_driver` (it sets the camera subject and
 * places the pointer). The destination names a floor hex to walk to and nothing else: it never
 * selects, highlights or acts on a thing.
 *
 * ACTIVE only in the base context `combat.turn` on the hex map, in pad input mode, while the
 * stick with role `dest` is live (bindings::stick; the hold-A wheel takes the left stick away).
 *
 * STEPPING (hexgrid.h). The first push of the stick puts the destination on the player's hex and
 * steps once at once. The stick angle picks one of twelve lattice directions (dest.sectors:
 * screen | even, with dest.sector_hysteresis_deg); a change of direction steps at once. Held,
 * the first repeat comes after dest.repeat_delay_ms, then every 1 / (dest.step_rate x
 * deflection) s, and never faster than the path-query budget: a step that made q path queries
 * is followed by the next no sooner than q / path.query_hz s. Nothing moves between hexes.
 *
 * FENCE. A hex passes when query_tile says valid, walkable and in_scroll_bounds (the camera must
 * be able to show it), and query_path says reachable with ap_cost <= ap (ap_cost -1 or ap < 0:
 * reachable is enough). The player's own hex passes (cost 0). A failing hex is skipped over when
 * one of the next dest.skip_hexes hexes further along the same direction (the alternation
 * continues) passes; otherwise the step is refused: the destination stays, a "bump" event, and
 * the tag is nudged dest.bump_nudge_px towards the refused step for dest.bump_nudge_ms. Path
 * results are cached per hex until the player's tile, AP or the map changes; then the shown
 * destination is checked again and cleared ("lapsed") if it no longer passes.
 *
 * DISPLAY. While shown and its centre is inside the view, the pointer is placed on the hex centre
 * (pointer::place, World space) and the engine cursor is shown in FGP_CURSOR_MOVE mode, so the
 * engine draws its own hex cursor and AP number there. Otherwise the engine cursor is hidden
 * (when this module had shown it). The hud draws "[A] Walk <n> AP" below the hex (info()).
 * camera::set_subject_tile follows the destination.
 *
 * COMMIT AND CLEAR. Tap A (world.interact) with a destination shown queues
 * FGP_CMD_MOVE_TO_TILE (phase COMBAT_TURN; the engine's combat AP rules apply) and clears it
 * (claimed: world_act does not interact). Cleared also by B (world.cancel, claimed: the focus
 * stays), tap LT (camera.center), the player moving, the end of the turn (base context leaves
 * combat.turn, or the host reported a turn boundary since the last tick: context::
 * turn_generation, B3), a map change, mouse input mode, and a lapse. After any clear, and on
 * entering a turn, the stick must pass through neutral before a new destination appears.
 *
 * State JSON `dest`: shown, tile, ap_cost, path_len, dir, engaged, gated, cursor, nudge, and
 * measure {steps, refused, skipped, path_queries, tile_queries, cache_hits, max_queries_per_step,
 * commits, clears{...}}. Events {"event":"dest","what":"show"|"step"|"refuse"|"clear"|"walk"...}
 * and {"event":"bump","module":"dest"}.
 */
#ifndef FGP_WORLD_DEST_H
#define FGP_WORLD_DEST_H

#include "core/ctx_internal.h"

#include <cstdint>

namespace fgp {
namespace world {
namespace dest {

struct Info {
    bool shown = false;
    int32_t tile = -1;
    int32_t x = 0, y = 0; /* hex centre, logical (valid when shown) */
    int32_t ap_cost = -1; /* query_path's, -1 unknown */
    int32_t path_len = 0; /* hexes */
    int32_t nudge_dx = 0; /* tag nudge now (bump), logical px */
    int32_t nudge_dy = 0;
    bool cursor = false; /* the engine hex cursor is shown on it */
};

/** The destination now (shown = false when the module is absent). */
Info info(Ctx &ctx);

/** True when, in this tick, the destination consumed the press of `action` ("world.interact":
 *  it walked; "world.cancel": it was cleared). Later modules skip their own handling then. */
bool claimed(Ctx &ctx, const char *action);

struct Measure {
    uint64_t steps = 0;        /* accepted steps (the first show included) */
    uint64_t refused = 0;      /* steps refused by the fence */
    uint64_t skipped = 0;      /* hexes skipped over */
    uint64_t path_queries = 0; /* fence query_path calls */
    uint64_t tile_queries = 0; /* fence query_tile calls */
    uint64_t cache_hits = 0;   /* fence answers from the per-turn cache */
    int32_t max_queries_per_step = 0;
    uint64_t commits = 0; /* MOVE_TO_TILE queued */
};
const Measure &measure(Ctx &ctx);

} // namespace dest
} // namespace world
} // namespace fgp

extern const fgp::Module fgp_module_dest;

#endif
