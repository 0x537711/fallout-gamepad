/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#pragma once

/* HexWorld: a FakeHost with a hex map and a walking player (W02 stick-walk tests).
 *
 * The map is a parallelogram of cols x rows hexes in axial coordinates (q east, r south-east);
 * tile = r * cols + q. Screen positions follow Fallout's lattice (data/profiles/hex.json):
 * E = (+32, 0), SE = (+16, +12), so the centre of (q, r) is
 *   (origin_x + 32 q + 16 r - cam_x, origin_y + 12 r - cam_y).
 * The world callbacks are replaced:
 *   query_tile      centre, walkable (not a wall, not the player's own block list),
 * in_scroll_bounds screen_to_tile  nearest hex (axial rounding), -1 off the map query_path
 * breadth-first search from the player (neighbour order E, NE, NW, W, SW, SE), unreachable when the
 * destination is blocked (the hex cursor's rule) perform         MOVE_TO_TILE: path as query_path,
 * but a blocked destination walks to the hex before it (the engine's animateMoveObjectToTile); 0
 * when there is no path. A new move replaces the running one (interrupt_walk = 1). STOP_MOVE: the
 * walk ends when the player enters the next hex. Every perform is recorded in `performs` (FakeHost)
 * and `perform_ms`. get_state       FakeHost::state plus player_tile, player_x/y (the sprite
 * between hexes), player_flags (MOVING, RUNNING, CAN_RUN unless can_run is false, SNEAKING)
 * advance(ms) moves the player: walk_hps / run_hps hexes per second; the tile changes once the
 * sprite has covered a full hex. A next hex that has become a wall ends the move there
 * (keep_path) or re-paths to the target (the original engine's rule).
 * Exit grids (set_exit): query_tile's occupant is an FGP_OBJ_EXIT_GRID object (in `objects`);
 * entering one leaves the map as the engine does (objectSetLocation sets the map transition):
 * the move ends, the player is placed on exit_arrival and map_generation goes up (or, with
 * exit_to_worldmap, the hex map goes away: state.player_tile = -1).
 * Motion trace (T1.1): query_int "player.pose" (moving: walk or run, else stand), "player.anim"
 * (1 walk, 19 run, 0 stand), "player.frame" (a cycle counter, +1 per advance while moving, 0..7)
 * and "frames.presented" (+1 per get_state); with pose_queries false none of them is answered.
 * stand_on_replace: a MOVE_TO_TILE that replaces a running move shows the standing pose for the
 * first get_state after it (a model of the engine's dude_stand on a re-issue, T3.1 §2); such
 * replaces are counted in `replaced`. seamless_supported (T3.1): query_int "move.seamless" answers
 * 1, and a replace with FGP_MOVE_SEAMLESS shows no stand, keeps the walk-cycle frame and, when
 * the new path's first hex is the one the sprite is walking into, the way covered (counted in
 * `seamless_replaced`). Other names go to FakeHost's tables. */

#include "fake_host/fake_host.h"

#include <cstdint>
#include <set>
#include <vector>

namespace fgp_test {

class HexWorld : public FakeHost {
public:
    HexWorld(int32_t cols, int32_t rows);

    /** FakeHost's vtable with the world callbacks replaced. */
    fgp_host host();

    int32_t tile(int32_t q, int32_t r) const { return r * cols_ + q; }
    int32_t q_of(int32_t t) const { return t % cols_; }
    int32_t r_of(int32_t t) const { return t / cols_; }
    bool on_map(int32_t q, int32_t r) const { return q >= 0 && r >= 0 && q < cols_ && r < rows_; }
    /** Centre of a tile on screen (camera applied). */
    void centre(int32_t t, int32_t *x, int32_t *y) const;
    /** Neighbour in lattice direction 0..5 = E, NE, NW, W, SW, SE; -1 off the map. */
    int32_t neighbour(int32_t t, int dir) const;
    /** Hex distance between two tiles. */
    int32_t distance(int32_t a, int32_t b) const;

    void set_wall(int32_t t, bool wall = true);
    bool is_wall(int32_t t) const { return walls_.count(t) != 0; }
    /** in_scroll_bounds = inside the axial rectangle [q0, q1] x [r0, r1]; default: everything. */
    void set_bounds(int32_t q0, int32_t r0, int32_t q1, int32_t r1);
    bool in_bounds(int32_t t) const;
    /** A single tile outside the scrollable area although walkable (a scroll-blocker object:
     *  Fallout 2 maps without EDG data). */
    void set_blocker(int32_t t) { blockers_.insert(t); }
    /** An exit grid on the tile (adds its object to `objects`). */
    void set_exit(int32_t t);
    bool is_exit(int32_t t) const { return exits_.count(t) != 0; }
    void place(int32_t t);

    /** Advance the walk by `ms`. */
    void advance(double ms);

    std::vector<int32_t> find_path(int32_t from, int32_t to, bool require_empty_dest) const;

    /* ---- scripted ---- */
    int32_t origin_x = 100, origin_y = 100;
    int32_t cam_x = 0, cam_y = 0;
    double walk_hps = 4, run_hps = 8; /* hexes per second */
    bool can_run = true;
    bool sneaking = false;
    double now_ms = 0;             /* set by the test rig; stamps perform_ms */
    int move_result_override = -1; /* >= 0: MOVE_TO_TILE returns this without moving */
    /* The engine's rule when the next hex of a move becomes blocked (a critter steps in):
     * true (the fork since R02): a MOVE_TO_TILE move or a stopped move ends on its tile;
     * false (the original engine): it re-paths from there to its target, which also undoes a
     * stop (W01 pitfall 4) and may cross tiles outside the scrollable area. */
    bool keep_path = true;
    /* Combat AP (M02): with combat_ap, query_path reports ap_cost = length x ap_per_hex (the hex
     * cursor's number) and a MOVE_TO_TILE spends that from state.ap when it starts. */
    bool combat_ap = false;
    int32_t ap_per_hex = 1;
    /* The game's Preferences > Running (T2.2): query_int "prefs.running" answers it when >= 0;
     * -1 leaves the query unanswered (an adapter older than the query). */
    int32_t pref_running = -1;
    bool pose_queries = true;
    bool stand_on_replace = false;
    bool seamless_supported = false;

    /* ---- recorded ---- */
    std::vector<double> perform_ms;
    std::vector<int32_t> entered;     /* tiles entered, in order */
    std::vector<int32_t> exits_taken; /* exit-grid tiles entered (each one a map change) */
    int replaced = 0;                 /* accepted MOVE_TO_TILEs that replaced a running move */
    int seamless_replaced = 0;        /* of those, with FGP_MOVE_SEAMLESS on a seamless host */
    int32_t presented = 0;            /* frames.presented */
    int32_t exit_arrival = 0;         /* the player's tile on the new map */
    bool exit_to_worldmap = false;    /* exits open the world map: player_tile -1, same map */

    /* ---- walk state ---- */
    int32_t player = 0;
    bool moving = false, running = false;
    std::vector<int32_t> path; /* hexes still to enter; path[0] = next */
    int32_t target = -1;       /* the move's destination */
    struct Move {
        int32_t from;              /* the player's tile when the move was sent */
        std::vector<int32_t> path; /* the path the move took then */
    };
    std::vector<Move> moves;      /* every MOVE_TO_TILE that started a move, in order */
    size_t stop_after = SIZE_MAX; /* stop when this many more hexes have been entered */
    double progress = 0;          /* 0..1 of the hex towards path[0] */
    int32_t frame = 0;            /* walk cycle frame */
    int stand_pending = 0;        /* stand_on_replace: get_states still to show standing */
    bool stand_now = false;       /* the last get_state shows the standing pose */

private:
    int32_t cols_, rows_;
    std::set<int32_t> walls_;
    std::set<int32_t> blockers_;
    std::set<int32_t> exits_;
    int32_t bq0_ = -1, br0_ = -1, bq1_ = -1, br1_ = -1;
    void sprite(int32_t *x, int32_t *y) const;
};

} // namespace fgp_test
