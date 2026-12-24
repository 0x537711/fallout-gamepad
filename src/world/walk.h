/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * Stick-walk (architecture §3.8, UX §1.3). Module `walk`: while the left stick has the `walk` role
 * (bindings::stick), the player walks in the stick's screen direction by repeatedly sending the
 * engine a destination a few hexes ahead (FGP_CMD_MOVE_TO_TILE, the native click path).
 *
 *   1. Projection. From the player's hot point (host_state.player_x/y), a screen point
 *      walk.lookahead_hexes hexes along the stick angle. "Hexes" are measured in the lattice of
 *      data/profiles/hex.json (hex_length below), so the look-ahead is the same number of hex
 *      steps in every direction although a hex is 32 px wide and 12 px per row tall.
 *      screen_to_tile turns the point into a tile.
 *   2. Validity. query_tile: valid, walkable and in_scroll_bounds (the clamp is the scrollable
 *      area, not the view). Otherwise the next shorter point on the ray, hex by hex. After the
 *      path query (3) every hex of the path must be in_scroll_bounds too: without EDG data the
 *      host's bounds are lines of scroll-blocker tiles (W01 pitfall 6), and a destination beyond
 *      such a line passes the tile test while its path crosses the line.
 *      Exit grids are the exception (owner: walking onto one leaves the map, as a click would):
 *      a destination on an exit grid, and a path that enters one, pass the clamp. Fallout 2 maps
 *      put the exit grids beyond the scroll-blocker line, so the way out crosses it; the engine
 *      changes the map on the first exit-grid hex entered. When the clamp refuses every point of
 *      the stick's ray, the ray is followed beyond the look-ahead to the first exit grid along
 *      it (the band between the line and the grids can be wider than the look-ahead). The
 *      hexes of such a path are not counted as bounds violations.
 *      The view rule (owner bugs "can't approach Tandi", "can't leave the room", NCR council):
 *      scroll blockers only limit the camera centre (tileSetCenter), the engine's pathing ignores
 *      them, and Fallout 2 maps draw their lines through buildings. So a path whose hexes are all
 *      on screen passes, across such a line too (as a click on a hex on screen would); such a
 *      path's hexes are not bounds violations either (cross_moves, cross_path_frames). A path
 *      that leaves the screen passes only when it is in bounds and the camera is not following
 *      the player (camera module in look/parked/return, or camera.follow off): a following
 *      camera keeps the player near the view centre, so leaving the view means the camera is held
 *      at a scroll limit, typically with the player past a line, where tiles count as in bounds
 *      again. The view is the camera module's (screen_w wide, twice the camera centre tile's y
 *      high); without a camera centre tile the in-bounds rule alone applies.
 *   3. Detour limit. query_path from the player: reachable and
 *      length <= walk.detour_factor x straight + walk.detour_add (straight = hex_length between
 *      the tile centres). A rejected point also falls back to the next shorter one, so pushing at
 *      a wall walks up to it. When the stick's own ray has no point, the two rays at
 *      +-walk.slide_deg are tried (wall-slide) and the one that advances further along the stick
 *      wins. Nothing valid: STOP_MOVE, and the walk is "blocked" until the stick turns by
 *      walk.reissue_deg, walk/run changes, or walk.blocked_retry_ms passes.
 *   4. Cadence. A destination is sent when no move of ours is running, the stick turned by more
 *      than walk.reissue_deg since the last one, <= walk.reissue_remaining_hexes of its path
 *      remain, or walk/run changed; never sooner than walk.min_issue_ms after the last attempt. A
 *      re-issue that lands on the current destination with the same walk/run, or a "remaining"
 *      re-issue whose path is no longer than what is left of the running one, is skipped (it
 *      would only restart the animation; W02 live run: a 2-hex destination by a wall restarted
 *      every 120 ms without the player entering a hex). With walk.seamless (T3.1, default on) and
 *      a host answering query_int "move.seamless" = 1 (asked once per map), a re-issue over a
 *      running move of ours carries FGP_MOVE_SEAMLESS: the host continues the running walk cycle
 *      instead of standing and restarting. The cadence is the same either way; without host
 *      support the walk logs once and sends plain moves (Measure.seamless_sent counts the bit).
 *   5. Walk/run: deflection >= walk.run_on runs, below walk.run_off walks again, walk.always_run
 *      always runs. With walk.run_source = game_pref and the game's Preferences > Running on
 *      (T2.2), the band is walk.pref_run_on/off instead (F3): a light push walks, a fuller push
 *      runs, the mouse's Shift-click-walks inverted onto deflection; never when
 * the host clears FGP_PF_CAN_RUN (sneaking without the game's permission: W01 pitfall 2, a run
 * would end sneaking). The run request is FGP_MOVE_RUN in arg2, and the host's own walk/run rules
 * decide the gait: overloaded or with a crippled leg the engine walks, and an overloaded player
 * gets its "You are overloaded." (F2). A run request that repeats the accepted run of the same
 * engagement (the stick has asked for a run since) carries FGP_MOVE_RUN_REPEAT, so the host gives
 * such once-per-click notices once per stick push or walk-to-run change, as the mouse gives them
 * once per run click.
 *   6. Release (stick neutral), and any loss of the walk role (a screen, dialogue, combat, the
 *      hold-A action wheel taking the left stick, release-all): STOP_MOVE once, which ends the
 *      walk when the player enters the next hex. The stick must then pass through neutral before
 *      it walks again; the gesture engine's left-stick gate (release_all, gate_ls) enforces that,
 *      and this module sees a zero stick until then.
 *
 *   7. Hand-over to an act: when the focus is acted on while walking (tap A world.interact, a
 *      wheel pick), the game walks to the thing itself. The walk then drops its queued
 *      destination, sends no stop (it would cancel that walk) and gates the left stick until
 *      neutral, so it never re-issues over the act. The automatic focus (focus.cc) only reads the
 *      player's movement; this module never changes the focus.
 *
 * Commands are performed at fgp_safe_point: MOVE_TO_TILE in FGP_PHASE_WORLD only, STOP_MOVE in
 * WORLD or COMBAT_TURN. Commands of an older map_generation are dropped.
 *
 * MEASUREMENT HOOKS (architecture §3.8 item 8, consumed by the R02 walk report). Every attempt
 * produces an IssueRecord (accepted, refused by the host, or rejected with per-reason counts),
 * every stop a StopRecord (with overshoot once the player has come to rest), and every tick
 * while the walk is active (stick engaged, or a move of ours running or settling) a FrameRecord
 * with the player's tile, hot point, camera-independent position and in_scroll_bounds of the
 * player's tile. They go to the observer (set_observer), to aggregate counters (measure(); state
 * JSON modules.walk.measure), and as low-rate events to the event sink / session report
 * ("event":"walk"). Frames are not sent as events.
 */
#ifndef FGP_WORLD_WALK_H
#define FGP_WORLD_WALK_H

#include "core/ctx_internal.h"
#include "world/lattice.h"

#include <cstdint>
#include <vector>

namespace fgp {
namespace world {
namespace walk {

/* ---- pure geometry (tests, offline tools) ---- */

struct Vec2 {
    double x = 0, y = 0;
};

/** Hex steps needed to cover the screen offset (dx, dy) on the lattice: (dx, dy) is written as
 *  a * n1 + b * n2 with n1, n2 the two neighbour steps whose directions bracket it (a, b >= 0),
 *  and the result is a + b. Exact for offsets between tile centres. 0 for an empty lattice. */
double hex_length(const Lattice &lat, double dx, double dy);

/** Screen offset of the point `hexes` hex steps from the origin along screen angle `rad`
 *  (radians, atan2 of a +y-down vector). */
Vec2 project(const Lattice &lat, double rad, double hexes);

/** The detour rule: a path of `path_len` hexes to a tile `straight` hexes away is accepted. */
bool detour_ok(int32_t path_len, double straight, double factor, double add);

/** Walk/run with hysteresis. can_run = FGP_PF_CAN_RUN. */
bool decide_run(bool was_running, double deflection, double run_on, double run_off, bool always_run,
                bool can_run);

/** walk.run_source: what makes the pad run besides walk.always_run (T2.2). */
enum class RunSource { Deflection = 0, GamePref = 1 };

/** The game's Preferences > Running as the host answers query_int("prefs.running"): 1 on, 0 off,
 *  -1 unknown (no answer: an adapter older than the query). Asks the host every call. */
int32_t query_pref_running(Ctx &ctx);

/** True only when walk.run_source = game_pref and the game's Running preference is on, the
 *  preference that makes a plain mouse move click run (engine game_mouse.cc:1081-1093). Asks the
 *  host only with game_pref; an unknown answer is false (deflection rules). The FGP_PF_CAN_RUN
 *  gate is the caller's. Used by the combat destination commit (dest.cc), which has no
 *  deflection; stick-walk uses the walk.pref_run_on/off band instead. */
bool pref_run(Ctx &ctx);

/** Absolute difference of two angles in degrees, 0..180. */
double angle_diff_deg(double a_rad, double b_rad);

/* ---- measurement hooks ---- */

/** Why an attempt was made. */
enum class Why : uint8_t { Start, Idle, Angle, Remaining, Run, Retry };
constexpr int kWhyCount = 6;
const char *why_name(Why w);

/** How an attempt ended. Pending = queued, not performed yet (never reported). */
enum class Result : uint8_t {
    Pending,
    Accepted, /* MOVE_TO_TILE performed, host returned 1 */
    Refused,  /* MOVE_TO_TILE performed, host returned 0 */
    Rejected, /* no destination passed the checks: STOP_MOVE instead */
    Same,     /* the destination equals the running one: nothing sent */
    Dropped   /* queued but dropped (stick released first, map changed, or the path from the
                 tile the player entered before the safe point leaves the scrollable area) */
};
const char *result_name(Result r);

/** Per-candidate rejection reasons of one attempt (counts). */
struct Rejections {
    int32_t off_grid = 0;     /* screen_to_tile -1, or query_tile not valid */
    int32_t blocked = 0;      /* not walkable */
    int32_t bounds = 0;       /* not in_scroll_bounds */
    int32_t path_bounds = 0;  /* a hex of the path is not in_scroll_bounds */
    int32_t unreachable = 0;  /* query_path: no path */
    int32_t detour = 0;       /* path longer than the detour limit */
    int32_t query_budget = 0; /* candidates skipped: the attempt's path-query budget ran out */
};

struct IssueRecord {
    uint64_t seq = 0; /* 1, 2, ... per context */
    uint64_t t_us = 0;
    Why why = Why::Start;
    Result result = Result::Pending;
    int32_t from_tile = -1;
    int32_t tile = -1; /* chosen destination; -1 when rejected */
    bool run = false;
    double stick_deg = 0; /* stick angle, degrees, screen (+y down) */
    double ray_deg = 0;   /* ray that produced the tile */
    int32_t ray = 0;      /* 0 stick ray, -1 / +1 slide rays */
    double hexes = 0;     /* projection distance of the chosen point */
    double straight = 0;  /* hex_length from the player's tile to the destination */
    int32_t path_len = 0;
    int32_t path_queries = 0;
    int32_t tile_queries = 0;
    bool exit = false;  /* the path enters an exit grid (exempt from the bounds clamp) */
    bool cross = false; /* the path crosses a scroll-blocker line in view (exempt, path_view) */
    Rejections rejections;
};

/** Why a stop was sent. */
enum class StopCause : uint8_t { Release, Interrupt, Blocked, Reset };
constexpr int kStopCauseCount = 4;
const char *stop_cause_name(StopCause c);

struct StopRecord {
    uint64_t seq = 0;
    uint64_t t_us = 0; /* when the stick went neutral / the walk ended */
    StopCause cause = StopCause::Release;
    int32_t tile = -1;       /* player tile then */
    bool performed = false;  /* STOP_MOVE reached a safe point */
    bool settled = false;    /* the player has come to rest (overshoot valid) */
    int32_t overshoot = -1;  /* hexes entered after `tile` until rest; -1 until settled */
    int32_t final_tile = -1; /* tile at rest */
    uint64_t settle_us = 0;  /* time from t_us to rest */
};

struct FrameRecord {
    uint64_t t_us = 0;
    int32_t tile = -1;
    int32_t x = 0, y = 0;     /* host_state.player_x/y (screen, moves with the camera) */
    int32_t anchor_tile = -1; /* reference tile of wx/wy (fixed per map) */
    int32_t wx = 0, wy = 0;   /* player_x/y minus the anchor tile's centre: camera-free */
    bool anchor_valid = false;
    bool in_bounds = true; /* query_tile(tile).in_scroll_bounds (true when not queried) */
    bool moving = false, running = false;
    float stick_x = 0, stick_y = 0;
    bool engaged = false;
};

/** Aggregates since the context was created (or reset_measure). */
struct Measure {
    uint64_t attempts = 0, accepted = 0, refused = 0, rejected = 0, same_skipped = 0, dropped = 0;
    uint64_t why[kWhyCount] = {}; /* attempts by Why */
    Rejections rejections;        /* summed over every attempt */
    uint64_t slides = 0;          /* accepted destinations from a slide ray */
    uint64_t shortened = 0;       /* accepted destinations shorter than the look-ahead */
    uint64_t rechecked = 0; /* moves whose path was queried again at the safe point: the player
                               had entered a hex since the tick */
    uint64_t path_queries = 0, tile_queries = 0;
    uint64_t stops_sent = 0, stops_performed = 0;
    uint64_t stops_by_cause[kStopCauseCount] = {};
    uint64_t frames = 0;            /* frame records */
    uint64_t bounds_violations = 0; /* frames whose player tile is not in_scroll_bounds */
    int32_t last_violation_tile = -1;
    std::vector<int32_t> violation_tiles; /* distinct, in order of the first violation */
    uint64_t hexes_entered = 0;           /* player tile changes during active frames */
    uint64_t restarts = 0;                /* accepted issues that replaced a running move of ours */
    uint64_t seamless_sent = 0;    /* accepted issues sent with FGP_MOVE_SEAMLESS (walk.seamless) */
    uint64_t runs_sent = 0;        /* accepted issues sent with FGP_MOVE_RUN */
    uint64_t run_repeats_sent = 0; /* of those, with FGP_MOVE_RUN_REPEAT (F2) */
    uint64_t stuck = 0;            /* engaged, a destination accepted, no tile change for 1 s */
    int32_t last_stuck_tile = -1;
    uint64_t stuck_after_release = 0; /* still moving 1 s after a stop was performed */
    uint64_t map_changes = 0;         /* map_generation changed while the walk was active */
    uint64_t left_map = 0;   /* the hex map went away (player_tile < 0) while the walk was active */
    uint64_t exit_moves = 0; /* accepted moves whose path enters an exit grid */
    uint64_t exit_reach = 0; /* exit destinations found beyond the look-ahead (scan_exit) */
    uint64_t exit_path_frames = 0; /* frames out of bounds on the path of an exit move (not
                                      bounds violations) */
    uint64_t cross_moves = 0; /* accepted moves whose path crosses a scroll-blocker line in view */
    uint64_t cross_path_frames = 0;   /* frames out of bounds on the path of such a move (not
                                         bounds violations) */
    uint64_t handovers = 0;           /* an act on the focus took over the walk */
    std::vector<int32_t> overshoots;  /* settled release stops, in order */
    std::vector<uint32_t> latency_ms; /* attempt accepted -> first frame moving in its direction */
};

/** Observer of the measurement records (R02). Any member may be null. Called during fgp_tick
 *  (frames, attempts, settled stops) and fgp_safe_point (issue results, performed stops). */
struct Observer {
    void *user = nullptr;
    void (*frame)(void *user, const FrameRecord &f) = nullptr;
    void (*issue)(void *user, const IssueRecord &r) = nullptr;
    void (*stop)(void *user, const StopRecord &r) = nullptr;
};

void set_observer(Ctx &ctx, const Observer &o);
void clear_observer(Ctx &ctx);

/** Aggregates; a static empty Measure when the module is not running. */
const Measure &measure(Ctx &ctx);
void reset_measure(Ctx &ctx);

/** The walk's state for tests and tools. */
enum class Phase : uint8_t { Idle, Walking, Blocked, Stopping };
const char *phase_name(Phase p);
Phase phase(Ctx &ctx);
/** Destination of the move of ours in progress, -1 when none. */
int32_t destination(Ctx &ctx);
/** Hexes of the current path still ahead (estimate), -1 when no move of ours runs. */
int32_t remaining(Ctx &ctx);

/** Read-only view for measurement (harness/trace.h, T1.1). anchor_tile = the frames' reference
 *  tile (-1 before the first frame of a map). */
struct Probe {
    bool engaged = false;
    float sx = 0, sy = 0; /* the walk stick as the walk uses it (0 when not engaged) */
    Phase phase = Phase::Idle;
    bool move_active = false; /* a move of ours is running or settling */
    int32_t anchor_tile = -1;
};
Probe probe(Ctx &ctx);

} // namespace walk
} // namespace world
} // namespace fgp

extern const fgp::Module fgp_module_walk;

#endif
