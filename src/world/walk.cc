/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Stick-walk and its measurement hooks. See walk.h. */

#include "world/walk.h"

#include "input/bindings.h"
#include "input/gesture.h"
#include "tuning/report.h"
#include "tuning/tunables.h"
#include "world/camera.h"

#include "cJSON.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <new>
#include <string>

namespace fgp {
namespace world {
namespace walk {

/* ---------------------------------------------------------------------------------------- */
/* Pure geometry                                                                             */
/* ---------------------------------------------------------------------------------------- */

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kDegPerRad = 180.0 / kPi;
constexpr double kUsPerMs = 1000.0; /* unit conversion */
constexpr double kEps = 1e-9;       /* floating-point tolerance of the cone test */

struct Step {
    double x, y, ang;
};

/* The six neighbour steps of the lattice, sorted by screen angle. */
std::vector<Step> neighbour_steps(const Lattice &lat) {
    std::vector<Step> s;
    for (const LatticeDirection &d : lat.directions)
        if (!d.between && (d.first.dx != 0 || d.first.dy != 0))
            s.push_back({double(d.first.dx), double(d.first.dy),
                         std::atan2(double(d.first.dy), double(d.first.dx))});
    std::sort(s.begin(), s.end(), [](const Step &a, const Step &b) { return a.ang < b.ang; });
    return s;
}

} // namespace

double hex_length(const Lattice &lat, double dx, double dy) {
    if (dx == 0 && dy == 0)
        return 0;
    const std::vector<Step> s = neighbour_steps(lat);
    const size_t n = s.size();
    if (n < 2)
        return 0;
    /* the adjacent pair whose cone holds (dx, dy): a, b >= 0 in (dx, dy) = a * n1 + b * n2 */
    double best = -1;
    for (size_t i = 0; i < n; ++i) {
        const Step &p = s[i], &q = s[(i + 1) % n];
        const double det = p.x * q.y - p.y * q.x;
        if (std::fabs(det) < kEps)
            continue;
        const double a = (dx * q.y - dy * q.x) / det;
        const double b = (p.x * dy - p.y * dx) / det;
        if (a >= -kEps && b >= -kEps) {
            const double len = std::max(0.0, a) + std::max(0.0, b);
            if (best < 0 || len < best)
                best = len;
        }
    }
    return best < 0 ? 0 : best;
}

Vec2 project(const Lattice &lat, double rad, double hexes) {
    const double ux = std::cos(rad), uy = std::sin(rad);
    const double per_px = hex_length(lat, ux, uy); /* hexes per px along the ray */
    Vec2 v;
    if (per_px <= 0)
        return v;
    const double px = hexes / per_px;
    v.x = ux * px;
    v.y = uy * px;
    return v;
}

bool detour_ok(int32_t path_len, double straight, double factor, double add) {
    return path_len > 0 && double(path_len) <= factor * straight + add + kEps;
}

bool decide_run(bool was_running, double deflection, double run_on, double run_off, bool always_run,
                bool can_run) {
    if (!can_run)
        return false;
    if (always_run)
        return true;
    return was_running ? deflection >= run_off : deflection >= run_on;
}

int32_t query_pref_running(Ctx &ctx) {
    int32_t v = 0;
    if (ctx.host.query_int && ctx.host.query_int(ctx.host.user, "prefs.running", 0, &v) == 1)
        return v != 0 ? 1 : 0;
    return -1;
}

bool pref_run(Ctx &ctx) {
    const int i = tunables::find(ctx, "walk.run_source");
    if (i < 0 || int(tunables::value(ctx, i)) != int(RunSource::GamePref))
        return false;
    return query_pref_running(ctx) == 1;
}

double angle_diff_deg(double a, double b) {
    double d = std::fmod(std::fabs(a - b), 2 * kPi);
    if (d > kPi)
        d = 2 * kPi - d;
    return d * kDegPerRad;
}

const char *why_name(Why w) {
    static const char *const kNames[] = {"start", "idle", "angle", "remaining", "run", "retry"};
    return kNames[int(w)];
}

const char *result_name(Result r) {
    static const char *const kNames[] = {"pending",  "accepted", "refused",
                                         "rejected", "same",     "dropped"};
    return kNames[int(r)];
}

const char *stop_cause_name(StopCause c) {
    static const char *const kNames[] = {"release", "interrupt", "blocked", "reset"};
    return kNames[int(c)];
}

const char *phase_name(Phase p) {
    static const char *const kNames[] = {"idle", "walking", "blocked", "stopping"};
    return kNames[int(p)];
}

/* ---------------------------------------------------------------------------------------- */
/* Module                                                                                    */
/* ---------------------------------------------------------------------------------------- */

namespace {

/* Ticks after a performed MOVE_TO_TILE during which the move counts as running although the host
 * does not report FGP_PF_MOVING yet (the engine may start the animation a frame later). */
constexpr uint64_t kIssueGraceTicks = 2;
/* Path queries one attempt may make (budget, architecture §2.4; W01: 15-65 us each, an
 * unreachable free tile up to ~0.3 ms). Candidates beyond it count as query_budget. */
constexpr int32_t kMaxPathQueries = 8;
/* Measurement definitions (UX §1.3 step 1), not feel values: "stuck" is a deflected stick with a
 * destination for more than this long without entering a hex, or a player still moving this long
 * after the stop was performed; latency ends at the first frame whose motion is within this angle
 * of the new destination's direction, and is abandoned after this long. */
constexpr uint64_t kStuckUs = 1000000;
constexpr double kLatencyMatchDeg = 60;
constexpr size_t kMaxSamples = 4096; /* cap of the overshoot / latency sample lists */

struct Tun {
    int lookahead = -1, detour_factor = -1, detour_add = -1, slide = -1, reissue_deg = -1,
        reissue_rem = -1, min_issue = -1, run_on = -1, run_off = -1, always_run = -1,
        blocked_retry = -1, hex_wait = -1, run_source = -1, seamless = -1, pref_run_on = -1,
        pref_run_off = -1;
    int cam_follow = -1; /* camera.follow (camera module), for the view rule of the clamp */
};

struct Cand {
    int32_t tile = -1;
    int32_t ray = 0;
    double rad = 0, hexes = 0, straight = 0;
    int32_t tx = 0, ty = 0; /* tile centre */
    fgp_path path{};
    bool exit = false;  /* the path enters an exit grid (exit_path_ok) */
    bool cross = false; /* the path crosses a scroll-blocker line in view (path_view) */
};

struct WalkState {
    Lattice lat;
    bool lat_ok = false;
    bool host_ok = false;
    Tun t;
    Observer obs;
    Measure m;

    uint32_t map_gen = 0;
    bool have_gen = false;

    /* stick */
    bool engaged = false;
    bool run = false;
    /* a run request of this engagement was accepted, and the stick has asked for a run ever
     * since: the next run requests repeat it (FGP_MOVE_RUN_REPEAT) */
    bool run_announced = false;
    int32_t pref_running = -1; /* last query_pref_running of a game_pref tick; -1 not asked */
    double run_on = -1, run_off = -1; /* the walk/run band of the last engaged tick; -1 none yet */
    double angle = 0, deflection = 0;
    float sx = 0, sy = 0;
    bool attempted_since_engage = false;
    uint64_t last_attempt_us = 0;
    uint64_t last_hex_us = 0; /* last tile change (or the start of the move of ours) */
    bool attempted = false;

    /* blocked: no destination on the last attempt */
    bool blocked = false;
    double blocked_angle = 0;
    bool blocked_run = false;

    /* the move of ours in progress */
    bool move_active = false;
    bool seen_moving = false;
    uint64_t move_tick = 0;
    int32_t dest = -1;
    bool dest_run = false;
    double issued_angle = 0;
    std::vector<int32_t> path;
    int32_t path_len = 0, path_start = -1;
    /* the path of the last accepted move that enters an exit grid (until the next move or map):
     * its hexes outside the scrollable area are the way out, not bounds violations */
    std::vector<int32_t> exit_path;
    /* the same for the last accepted move that crosses a scroll-blocker line in view: its hexes
     * on the line are allowed (path_view), not bounds violations */
    std::vector<int32_t> cross_path;

    /* queued for the safe point */
    bool pend_move = false;
    int32_t pend_tile = -1;
    bool pend_run = false;
    uint32_t pend_gen = 0;
    double pend_angle = 0;
    Vec2 pend_dir;
    std::vector<int32_t> pend_path;
    int32_t pend_len = 0;
    bool pend_exit = false;
    bool pend_cross = false;
    IssueRecord pend_rec;
    bool pend_stop = false;
    uint32_t pend_stop_gen = 0;
    uint64_t pend_stop_seq = 0;

    /* stop trial (overshoot) */
    bool stop_open = false;
    StopRecord stop;
    int32_t stop_last_tile = -1;
    uint64_t stop_performed_tick = 0;
    uint64_t stop_performed_us = 0;
    bool stop_stuck_counted = false;

    /* stuck */
    uint64_t progress_us = 0;
    bool stuck_counted = false;

    /* latency */
    bool lat_open = false;
    uint64_t lat_t0 = 0;
    Vec2 lat_dir;

    /* frames */
    int32_t anchor = -1;
    bool prev_valid = false;
    int32_t prev_wx = 0, prev_wy = 0;
    int32_t prev_tile = -1;
    bool was_active = false;

    uint64_t issue_seq = 0, stop_seq = 0;
    IssueRecord last_issue;
    bool have_issue = false;
    StopRecord last_stop;
    bool have_stop = false;
    FrameRecord last_frame;
    bool logged_disabled = false;
    /* walk.seamless (T3.1): the host answers query_int "move.seamless" with 1; asked on the first
     * tick of each map generation (-1 = not asked yet) */
    int host_seamless = -1;
    bool logged_no_seamless = false;
};

WalkState *state(Ctx &ctx) {
    return module_state<WalkState>(ctx, fgp_module_walk);
}

double tv(Ctx &ctx, int i) {
    return tunables::value(ctx, i);
}

bool on_map(const Ctx &ctx) {
    return ctx.host_state.player_tile >= 0 && ctx.host_state.screen_tag == nullptr;
}

bool tile_info(Ctx &ctx, WalkState &s, int32_t tile, fgp_tile_info *out, IssueRecord *rec) {
    std::memset(out, 0, sizeof *out);
    if (rec)
        rec->tile_queries++;
    s.m.tile_queries++;
    return tile >= 0 && ctx.host.query_tile(ctx.host.user, tile, out) == 1 && out->valid;
}

/* An exit grid on the tile: query_tile's occupant is an FGP_OBJ_EXIT_GRID object. */
bool exit_grid_at(Ctx &ctx, const fgp_tile_info &ti) {
    if (ti.occupant == FGP_HANDLE_NONE || !ctx.host.query_object)
        return false;
    fgp_object o;
    std::memset(&o, 0, sizeof o);
    return ctx.host.query_object(ctx.host.user, ti.occupant, &o) == 1 &&
           o.kind == FGP_OBJ_EXIT_GRID;
}

/* The view rule of the clamp. The map view is the iso view above the interface bar, as the camera
 * module reads it: screen_w wide, twice the camera centre tile's y high. A hex on screen is one a
 * mouse click can pick, and the engine's scroll blockers only limit where the camera centre may go
 * (tileSetCenter, tile.cc), not where the player may walk: the pathfinder and the move ignore them
 * (_make_path, _obj_blocking_at). Fallout 2 maps draw scroll-blocker lines through buildings (NCR
 * council: between the hallway and Tandi's office, and through a side room's doorway), so the
 * in-bounds test alone kept the stick out of rooms a click walks into.
 * View::Unknown: no camera centre tile (the in-bounds rule alone, as before). */
enum class View { Unknown, In, Out };

View path_view(Ctx &ctx, WalkState &s, IssueRecord &rec, const fgp_path &p) {
    const fgp_host_state &hs = ctx.host_state;
    const int32_t n = std::max(0, std::min(p.tile_count, FGP_PATH_MAX_TILES));
    fgp_tile_info c;
    if (hs.screen_w <= 0 || hs.camera_center_tile < 0 ||
        !tile_info(ctx, s, hs.camera_center_tile, &c, &rec))
        return View::Unknown;
    if (n <= 0 || p.tile_count < p.length)
        return View::Out;
    const int32_t vw = hs.screen_w;
    const int32_t vh = std::max(1, hs.screen_h > 0 ? std::min(hs.screen_h, 2 * c.y) : 2 * c.y);
    for (int32_t i = 0; i < n; ++i) {
        fgp_tile_info pi;
        if (!tile_info(ctx, s, p.tiles[i], &pi, &rec) || pi.x < 0 || pi.y < 0 || pi.x >= vw ||
            pi.y >= vh)
            return View::Out;
    }
    return View::In;
}

/* The camera follows the player (camera module in follow, camera.follow on): the player is kept
 * near the view centre wherever the camera may go, so a path leaving the view means the camera is
 * held at a scroll limit, typically with the player past a scroll-blocker line, where the tiles
 * count as in bounds again. No click reaches past the view there either. */
bool camera_follows(Ctx &ctx, WalkState &s) {
    return camera::mode(ctx) == camera::Mode::Follow &&
           (s.t.cam_follow < 0 || tv(ctx, s.t.cam_follow) != 0);
}

/* The clamp on a path (walk.h step 2).
 *   - A path that enters an exit grid passes (*exit). The engine leaves the map on the first
 *     exit-grid hex the player enters, as after a click (objectSetLocation sets the map
 *     transition), and Fallout 2 maps put their exit grids beyond the scroll-blocker line that
 *     bounds the scrollable area. So the way out may cross that line, and the hexes after the exit
 *     grid are never walked.
 *   - A path on screen passes (path_view), across a scroll-blocker line too (*cross).
 *   - A path that leaves the view passes when every hex is in_scroll_bounds, unless the camera
 *     follows the player (camera_follows): the camera is then held at a scroll limit.
 *   - With the view unknown: every hex in_scroll_bounds, as before. */
bool path_clamp_ok(Ctx &ctx, WalkState &s, IssueRecord &rec, const fgp_path &p, bool *exit,
                   bool *cross) {
    *exit = false;
    *cross = false;
    const int32_t n = std::max(0, std::min(p.tile_count, FGP_PATH_MAX_TILES));
    bool in = p.tile_count >= p.length;
    for (int32_t i = 0; in && i < n; ++i) {
        fgp_tile_info pi;
        in = tile_info(ctx, s, p.tiles[i], &pi, &rec) && pi.in_scroll_bounds;
    }
    if (!in) {
        for (int32_t i = 0; i < n; ++i) {
            fgp_tile_info pi;
            if (tile_info(ctx, s, p.tiles[i], &pi, &rec) && exit_grid_at(ctx, pi)) {
                *exit = true;
                return true;
            }
        }
    }
    const View v = path_view(ctx, s, rec, p);
    if (v == View::In) {
        *cross = !in;
        return true;
    }
    if (v == View::Out && camera_follows(ctx, s))
        return false;
    return in;
}

/* ---- events ---- */

void emit_issue(Ctx &ctx, WalkState &s, const IssueRecord &r) {
    s.last_issue = r;
    s.have_issue = true;
    switch (r.result) {
    case Result::Accepted:
        s.m.accepted++;
        break;
    case Result::Refused:
        s.m.refused++;
        break;
    case Result::Rejected:
        s.m.rejected++;
        break;
    case Result::Same:
        s.m.same_skipped++;
        break;
    case Result::Dropped:
        s.m.dropped++;
        break;
    case Result::Pending:
        break;
    }
    if (r.result == Result::Accepted && r.ray != 0)
        s.m.slides++;
    report::add(ctx, "walk", (std::string("issue.") + result_name(r.result)).c_str(), 1);
    char buf[512];
    std::snprintf(buf, sizeof buf,
                  "{\"event\":\"walk\",\"what\":\"issue\",\"seq\":%llu,\"why\":\"%s\","
                  "\"result\":\"%s\",\"from\":%d,\"tile\":%d,\"run\":%s,\"ray\":%d,"
                  "\"stick_deg\":%.1f,\"hexes\":%.2f,\"path_len\":%d,\"path_queries\":%d,"
                  "\"exit\":%s}",
                  static_cast<unsigned long long>(r.seq), why_name(r.why), result_name(r.result),
                  r.from_tile, r.tile, r.run ? "true" : "false", r.ray, r.stick_deg, r.hexes,
                  r.path_len, r.path_queries, r.exit ? "true" : "false");
    emit_event(ctx, buf);
    if (s.obs.issue)
        s.obs.issue(s.obs.user, r);
}

void emit_stop(Ctx &ctx, WalkState &s, const StopRecord &r, const char *what) {
    s.last_stop = r;
    s.have_stop = true;
    char buf[320];
    std::snprintf(buf, sizeof buf,
                  "{\"event\":\"walk\",\"what\":\"%s\",\"seq\":%llu,\"cause\":\"%s\","
                  "\"tile\":%d,\"overshoot\":%d,\"final_tile\":%d}",
                  what, static_cast<unsigned long long>(r.seq), stop_cause_name(r.cause), r.tile,
                  r.overshoot, r.final_tile);
    emit_event(ctx, buf);
    if (s.obs.stop)
        s.obs.stop(s.obs.user, r);
}

/* ---- stopping ---- */

void drop_pending_move(Ctx &ctx, WalkState &s) {
    if (!s.pend_move)
        return;
    s.pend_move = false;
    s.pend_rec.result = Result::Dropped;
    emit_issue(ctx, s, s.pend_rec);
}

/* Queue STOP_MOVE for the move of ours (if any). Release and Interrupt open an overshoot trial. */
void send_stop(Ctx &ctx, WalkState &s, StopCause cause, uint64_t now) {
    const bool ours = s.move_active || s.pend_move;
    drop_pending_move(ctx, s);
    if (!ours)
        return;
    s.pend_stop = true;
    s.pend_stop_gen = ctx.host_state.map_generation;
    s.m.stops_sent++;
    s.m.stops_by_cause[int(cause)]++;
    report::add(ctx, "walk", "stops", 1);
    StopRecord r;
    r.seq = ++s.stop_seq;
    r.t_us = now;
    r.cause = cause;
    r.tile = ctx.host_state.player_tile;
    s.pend_stop_seq = r.seq;
    if (cause == StopCause::Release || cause == StopCause::Interrupt) {
        s.stop_open = true;
        s.stop = r;
        s.stop.overshoot = 0;
        s.stop_last_tile = r.tile;
        s.stop_stuck_counted = false;
    }
    emit_stop(ctx, s, r, "stop");
}

void end_walk(Ctx &ctx, WalkState &s, StopCause cause, uint64_t now) {
    send_stop(ctx, s, cause, now);
    s.engaged = false;
    s.blocked = false;
    s.run = false;
    s.lat_open = false;
}

/* An action this tick that acts on the world focus and walks the player there natively. */
bool acted_on_focus(Ctx &ctx) {
    using bindings::Phase;
    for (const bindings::ActionEvent &e : bindings::actions(ctx)) {
        if (!e.action)
            continue;
        const std::string &t = e.action->text;
        const bool trigger = e.phase == Phase::Press || e.phase == Phase::Tap;
        if ((t == "world.interact" && trigger) || (t == "radial.pick" && trigger) ||
            (t.compare(0, std::strlen("radial.open:"), "radial.open:") == 0 &&
             e.phase == Phase::Release && e.aimed))
            return true;
    }
    return false;
}

/* ---- attempts ---- */

int32_t remaining_now(Ctx &ctx, WalkState &s);

/* One ray, far to near: the first point that is a valid, walkable, in-bounds tile with a path
 * inside the detour limit. */
bool scan_ray(Ctx &ctx, WalkState &s, IssueRecord &rec, double rad, int32_t ray, double lookahead,
              int32_t ptile, int32_t pcx, int32_t pcy, Cand *out) {
    const fgp_host_state &hs = ctx.host_state;
    const long n = std::max(1L, std::lround(lookahead));
    int32_t prev = -2;
    for (long i = n; i >= 1; --i) {
        const double k = lookahead * double(i) / double(n);
        const Vec2 off = project(s.lat, rad, k);
        const int32_t tile =
            ctx.host.screen_to_tile(ctx.host.user, int32_t(std::lround(hs.player_x + off.x)),
                                    int32_t(std::lround(hs.player_y + off.y)));
        if (tile == prev)
            continue;
        prev = tile;
        if (tile == ptile)
            continue;
        fgp_tile_info ti;
        if (tile < 0 || !tile_info(ctx, s, tile, &ti, &rec)) {
            rec.rejections.off_grid++;
            continue;
        }
        if (!ti.walkable) {
            rec.rejections.blocked++;
            continue;
        }
        /* an exit grid beyond the scroll-blocker line is a destination: the way out */
        if (!ti.in_scroll_bounds && !exit_grid_at(ctx, ti)) {
            rec.rejections.bounds++;
            continue;
        }
        if (rec.path_queries >= kMaxPathQueries) {
            rec.rejections.query_budget++;
            continue;
        }
        const double straight = hex_length(s.lat, ti.x - pcx, ti.y - pcy);
        fgp_path p;
        std::memset(&p, 0, sizeof p);
        rec.path_queries++;
        s.m.path_queries++;
        if (ctx.host.query_path(ctx.host.user, tile, &p) != 1 || !p.reachable || p.length <= 0) {
            rec.rejections.unreachable++;
            continue;
        }
        if (!detour_ok(p.length, straight, tv(ctx, s.t.detour_factor), tv(ctx, s.t.detour_add))) {
            rec.rejections.detour++;
            continue;
        }
        /* the clamp holds for the way there too: no hex of the path outside the scrollable area
         * (without EDG data the host's bounds are lines of scroll blockers, which a path to a
         * tile beyond them would cross; W01 pitfall 6), unless the path leaves the map */
        bool exit = false, cross = false;
        if (!path_clamp_ok(ctx, s, rec, p, &exit, &cross)) {
            rec.rejections.path_bounds++;
            continue;
        }
        out->exit = exit;
        out->cross = cross;
        out->tile = tile;
        out->ray = ray;
        out->rad = rad;
        out->hexes = k;
        out->straight = straight;
        out->tx = ti.x;
        out->ty = ti.y;
        out->path = p;
        return true;
    }
    return false;
}

/* The stick's ray beyond the look-ahead, near to far, for the way out of the map: the first
 * exit-grid tile with a path inside the detour limit. Only when the clamp turned the ray's own
 * points down (scan_ray found nothing and counted bounds or path_bounds rejections): the band
 * between the scroll-blocker line and the exit grids can be wider than the look-ahead, and every
 * point of it short of an exit grid is (rightly) refused. The ray goes as far as a path the host
 * reports in full (FGP_PATH_MAX_TILES hexes) and ends off the map. No new feel value: pushing
 * at the line behaves as before wherever no exit grid lies along the stick. */
bool scan_exit(Ctx &ctx, WalkState &s, IssueRecord &rec, double rad, double lookahead,
               int32_t ptile, int32_t pcx, int32_t pcy, Cand *out) {
    const fgp_host_state &hs = ctx.host_state;
    int32_t prev = -2;
    int32_t queries = 0;
    for (long i = std::max(1L, std::lround(lookahead)) + 1; i <= FGP_PATH_MAX_TILES; ++i) {
        const double k = double(i);
        const Vec2 off = project(s.lat, rad, k);
        const int32_t tile =
            ctx.host.screen_to_tile(ctx.host.user, int32_t(std::lround(hs.player_x + off.x)),
                                    int32_t(std::lround(hs.player_y + off.y)));
        if (tile < 0)
            return false; /* off the map */
        if (tile == prev || tile == ptile)
            continue;
        prev = tile;
        fgp_tile_info ti;
        if (!tile_info(ctx, s, tile, &ti, &rec) || !ti.walkable || !exit_grid_at(ctx, ti))
            continue;
        if (queries >= kMaxPathQueries)
            return false;
        const double straight = hex_length(s.lat, ti.x - pcx, ti.y - pcy);
        fgp_path p;
        std::memset(&p, 0, sizeof p);
        queries++;
        rec.path_queries++;
        s.m.path_queries++;
        if (ctx.host.query_path(ctx.host.user, tile, &p) != 1 || !p.reachable || p.length <= 0)
            continue;
        if (!detour_ok(p.length, straight, tv(ctx, s.t.detour_factor), tv(ctx, s.t.detour_add)))
            continue;
        bool exit = false;
        bool cross = false;
        if (!path_clamp_ok(ctx, s, rec, p, &exit, &cross) || !exit)
            continue;
        out->tile = tile;
        out->ray = 0;
        out->rad = rad;
        out->hexes = k;
        out->straight = straight;
        out->tx = ti.x;
        out->ty = ti.y;
        out->path = p;
        out->exit = true;
        return true;
    }
    return false;
}

void add_rejections(Rejections &sum, const Rejections &r) {
    sum.off_grid += r.off_grid;
    sum.blocked += r.blocked;
    sum.bounds += r.bounds;
    sum.path_bounds += r.path_bounds;
    sum.unreachable += r.unreachable;
    sum.detour += r.detour;
    sum.query_budget += r.query_budget;
}

void attempt(Ctx &ctx, WalkState &s, Why why, uint64_t now) {
    const fgp_host_state &hs = ctx.host_state;
    s.attempted = true;
    s.attempted_since_engage = true;
    s.last_attempt_us = now;
    s.m.attempts++;
    s.m.why[int(why)]++;

    IssueRecord rec;
    rec.seq = ++s.issue_seq;
    rec.t_us = now;
    rec.why = why;
    rec.from_tile = hs.player_tile;
    rec.run = s.run;
    rec.stick_deg = s.angle * kDegPerRad;

    fgp_tile_info pc;
    int32_t pcx = hs.player_x, pcy = hs.player_y;
    if (tile_info(ctx, s, hs.player_tile, &pc, &rec)) {
        pcx = pc.x;
        pcy = pc.y;
    }
    const double lookahead = tv(ctx, s.t.lookahead);
    const double slide = tv(ctx, s.t.slide) / kDegPerRad;

    Cand c;
    bool found = scan_ray(ctx, s, rec, s.angle, 0, lookahead, hs.player_tile, pcx, pcy, &c);
    if (!found && rec.rejections.bounds + rec.rejections.path_bounds > 0 &&
        scan_exit(ctx, s, rec, s.angle, lookahead, hs.player_tile, pcx, pcy, &c)) {
        found = true;
        s.m.exit_reach++;
    }
    if (!found && slide > 0) {
        Cand a, b;
        const bool fa =
            scan_ray(ctx, s, rec, s.angle - slide, -1, lookahead, hs.player_tile, pcx, pcy, &a);
        const bool fb =
            scan_ray(ctx, s, rec, s.angle + slide, 1, lookahead, hs.player_tile, pcx, pcy, &b);
        const double ux = std::cos(s.angle), uy = std::sin(s.angle);
        auto progress = [&](const Cand &k) { return (k.tx - pcx) * ux + (k.ty - pcy) * uy; };
        if (fa && (!fb || progress(a) >= progress(b))) {
            c = a;
            found = true;
        } else if (fb) {
            c = b;
            found = true;
        }
    }
    add_rejections(s.m.rejections, rec.rejections);
    report::add(ctx, "walk", "attempts", 1);

    if (!found) {
        rec.result = Result::Rejected;
        s.blocked = true;
        s.blocked_angle = s.angle;
        s.blocked_run = s.run;
        emit_issue(ctx, s, rec);
        send_stop(ctx, s, StopCause::Blocked, now);
        return;
    }
    s.blocked = false;
    rec.tile = c.tile;
    rec.ray = c.ray;
    rec.ray_deg = c.rad * kDegPerRad;
    rec.hexes = c.hexes;
    rec.straight = c.straight;
    rec.path_len = c.path.length;
    rec.exit = c.exit;
    rec.cross = c.cross;
    if (c.hexes + kEps < lookahead)
        s.m.shortened++;

    /* the same destination, or (for a "remaining" re-issue) one that would not take the walk
     * further than the running move: sending it would only restart the animation, and a short
     * look-ahead near a wall could then restart it forever without entering a hex */
    if (s.move_active && s.run == s.dest_run &&
        (c.tile == s.dest || (why == Why::Remaining && c.path.length <= remaining_now(ctx, s)))) {
        rec.result = Result::Same;
        s.issued_angle = s.angle; /* the turn is served by the running move */
        emit_issue(ctx, s, rec);
        return;
    }
    s.pend_move = true;
    s.pend_tile = c.tile;
    s.pend_run = s.run;
    s.pend_gen = hs.map_generation;
    s.pend_angle = s.angle;
    s.pend_len = c.path.length;
    s.pend_exit = c.exit;
    s.pend_cross = c.cross;
    s.pend_path.assign(c.path.tiles,
                       c.path.tiles + std::max(0, std::min(c.path.tile_count, FGP_PATH_MAX_TILES)));
    const double dl = std::hypot(double(c.tx - pcx), double(c.ty - pcy));
    s.pend_dir.x = dl > 0 ? (c.tx - pcx) / dl : 0;
    s.pend_dir.y = dl > 0 ? (c.ty - pcy) / dl : 0;
    s.pend_rec = rec;
}

int32_t remaining_now(Ctx &ctx, WalkState &s) {
    if (!s.move_active)
        return -1;
    const int32_t pt = ctx.host_state.player_tile;
    if (pt == s.path_start)
        return s.path_len;
    for (size_t i = 0; i < s.path.size(); ++i)
        if (s.path[i] == pt)
            return s.path_len - int32_t(i + 1);
    /* off the queried path (the engine re-pathed): straight estimate */
    fgp_tile_info a, b;
    if (tile_info(ctx, s, s.dest, &a, nullptr) && tile_info(ctx, s, pt, &b, nullptr))
        return int32_t(std::lround(hex_length(s.lat, a.x - b.x, a.y - b.y)));
    return s.path_len;
}

/* ---- frames ---- */

void frame(Ctx &ctx, WalkState &s, uint64_t now) {
    const fgp_host_state &hs = ctx.host_state;
    FrameRecord f;
    f.t_us = now;
    f.tile = hs.player_tile;
    f.x = hs.player_x;
    f.y = hs.player_y;
    f.moving = (hs.player_flags & FGP_PF_MOVING) != 0;
    f.running = (hs.player_flags & FGP_PF_RUNNING) != 0;
    f.stick_x = s.sx;
    f.stick_y = s.sy;
    f.engaged = s.engaged;
    fgp_tile_info ti;
    if (s.anchor < 0)
        s.anchor = hs.player_tile;
    f.anchor_tile = s.anchor;
    if (tile_info(ctx, s, s.anchor, &ti, nullptr)) {
        f.anchor_valid = true;
        f.wx = hs.player_x - ti.x;
        f.wy = hs.player_y - ti.y;
    }
    if (tile_info(ctx, s, hs.player_tile, &ti, nullptr))
        f.in_bounds = ti.in_scroll_bounds != 0;
    s.m.frames++;
    /* on the way out: a hex of the accepted path into an exit grid (path_clamp_ok) */
    if (!f.in_bounds &&
        std::find(s.exit_path.begin(), s.exit_path.end(), f.tile) != s.exit_path.end()) {
        f.in_bounds = true;
        s.m.exit_path_frames++;
    }
    /* crossing a scroll-blocker line in view: a hex of the accepted path (path_view) */
    if (!f.in_bounds &&
        std::find(s.cross_path.begin(), s.cross_path.end(), f.tile) != s.cross_path.end()) {
        f.in_bounds = true;
        s.m.cross_path_frames++;
    }
    if (!f.in_bounds) {
        s.m.bounds_violations++;
        s.m.last_violation_tile = f.tile;
        if (s.m.violation_tiles.size() < kMaxSamples &&
            std::find(s.m.violation_tiles.begin(), s.m.violation_tiles.end(), f.tile) ==
                s.m.violation_tiles.end())
            s.m.violation_tiles.push_back(f.tile);
        report::add(ctx, "walk", "bounds_violations", 1);
    }
    if (s.prev_tile >= 0 && f.tile != s.prev_tile)
        s.m.hexes_entered++;

    /* latency: the first frame moving towards the new destination */
    if (s.lat_open && f.anchor_valid && s.prev_valid) {
        const double dx = f.wx - s.prev_wx, dy = f.wy - s.prev_wy;
        const double len = std::hypot(dx, dy);
        if (len > 0) {
            const double c = (dx * s.lat_dir.x + dy * s.lat_dir.y) / len;
            if (std::acos(std::max(-1.0, std::min(1.0, c))) * kDegPerRad <= kLatencyMatchDeg) {
                s.lat_open = false;
                if (s.m.latency_ms.size() < kMaxSamples)
                    s.m.latency_ms.push_back(uint32_t((now - s.lat_t0) / uint64_t(kUsPerMs)));
            }
        }
    }
    if (s.lat_open && now - s.lat_t0 > kStuckUs)
        s.lat_open = false;

    s.prev_valid = f.anchor_valid;
    s.prev_wx = f.wx;
    s.prev_wy = f.wy;
    s.last_frame = f;
    if (s.obs.frame)
        s.obs.frame(s.obs.user, f);
}

/* ---- hooks ---- */

bool w_init(Ctx &ctx, void **state_out) {
    WalkState *s = new (std::nothrow) WalkState();
    if (!s) {
        fail(ctx, FGP_E_NO_MEMORY, "walk: out of memory");
        return false;
    }
    *state_out = s;
    std::string err;
    s->lat_ok = load_lattice(ctx.profile.c_str(), &s->lat, &err);
    if (!s->lat_ok)
        logf(ctx, FGP_LOG_INFO, "walk: no hex lattice for profile '%s' (%s); stick-walk is off",
             ctx.profile.c_str(), err.c_str());
    s->host_ok = ctx.host.query_tile && ctx.host.screen_to_tile && ctx.host.query_path;
    return true;
}

void w_start(Ctx &ctx, void *p) {
    WalkState &s = *static_cast<WalkState *>(p);
    Tun &t = s.t;
    t.lookahead = tunables::find(ctx, "walk.lookahead_hexes");
    t.detour_factor = tunables::find(ctx, "walk.detour_factor");
    t.detour_add = tunables::find(ctx, "walk.detour_add");
    t.slide = tunables::find(ctx, "walk.slide_deg");
    t.reissue_deg = tunables::find(ctx, "walk.reissue_deg");
    t.reissue_rem = tunables::find(ctx, "walk.reissue_remaining_hexes");
    t.min_issue = tunables::find(ctx, "walk.min_issue_ms");
    t.run_on = tunables::find(ctx, "walk.run_on");
    t.run_off = tunables::find(ctx, "walk.run_off");
    t.always_run = tunables::find(ctx, "walk.always_run");
    t.run_source = tunables::find(ctx, "walk.run_source");
    t.pref_run_on = tunables::find(ctx, "walk.pref_run_on");
    t.pref_run_off = tunables::find(ctx, "walk.pref_run_off");
    t.blocked_retry = tunables::find(ctx, "walk.blocked_retry_ms");
    t.hex_wait = tunables::find(ctx, "walk.reissue_hex_wait_ms");
    t.seamless = tunables::find(ctx, "walk.seamless");
    t.cam_follow = tunables::find(ctx, "camera.follow");
    const int all[] = {t.lookahead,   t.detour_factor, t.detour_add,    t.slide,
                       t.reissue_deg, t.reissue_rem,   t.min_issue,     t.run_on,
                       t.run_off,     t.always_run,    t.blocked_retry, t.hex_wait,
                       t.run_source,  t.seamless,      t.pref_run_on,   t.pref_run_off};
    for (int i : all)
        if (i < 0) {
            logf(ctx, FGP_LOG_WARN, "walk: a walk.* tunable is not declared; stick-walk is off");
            s.lat_ok = false;
            break;
        }
}

void w_tick(Ctx &ctx, void *p, uint64_t now) {
    WalkState &s = *static_cast<WalkState *>(p);
    const fgp_host_state &hs = ctx.host_state;

    /* a new map: everything of the old one is void (an exit grid taken while walking counts) */
    if (s.have_gen && hs.map_generation != s.map_gen) {
        if (s.engaged || s.move_active || s.pend_move || s.stop_open)
            s.m.map_changes++;
        s.exit_path.clear();
        s.cross_path.clear();
        drop_pending_move(ctx, s);
        s.pend_stop = false;
        s.move_active = false;
        s.dest = -1;
        s.stop_open = false;
        s.engaged = false;
        s.blocked = false;
        s.lat_open = false;
        s.anchor = -1;
        s.prev_valid = false;
        s.prev_tile = -1;
    }
    if (!s.have_gen || hs.map_generation != s.map_gen)
        s.host_seamless = -1; /* asked again on a new map (the host may have changed) */
    s.map_gen = hs.map_generation;
    s.have_gen = true;
    if (s.host_seamless < 0 && hs.player_tile >= 0) {
        int32_t v = 0;
        s.host_seamless = ctx.host.query_int &&
                                  ctx.host.query_int(ctx.host.user, "move.seamless", 0, &v) == 1 &&
                                  v == 1
                              ? 1
                              : 0;
    }

    /* the hex map is gone (the world map, after an exit grid to it): no stop can be performed
     * there and no overshoot trial settles. The move and the stop are void, as on a new map;
     * coming back loads a map (a new map_generation). */
    if (hs.player_tile < 0 &&
        (s.engaged || s.move_active || s.pend_move || s.pend_stop || s.stop_open)) {
        s.m.left_map++;
        drop_pending_move(ctx, s);
        s.pend_stop = false;
        s.move_active = false;
        s.dest = -1;
        s.stop_open = false;
        s.engaged = false;
        s.blocked = false;
        s.run = false;
        s.lat_open = false;
        s.exit_path.clear();
        s.cross_path.clear();
    }

    const bool moving = (hs.player_flags & FGP_PF_MOVING) != 0;
    if (s.move_active) {
        if (moving)
            s.seen_moving = true;
        else if (s.seen_moving || ctx.tick_count >= s.move_tick + kIssueGraceTicks) {
            s.move_active = false;
            s.dest = -1;
        }
    }

    float sx = 0, sy = 0;
    const bool has = bindings::stick(ctx, bindings::Role::Walk, &sx, &sy);
    const double defl = std::hypot(double(sx), double(sy));
    const bool usable = s.lat_ok && s.host_ok && ctx.host.perform;
    if (!usable && has && defl > 0 && !s.logged_disabled) {
        s.logged_disabled = true;
        logf(ctx, FGP_LOG_INFO,
             "walk: stick-walk unavailable (lattice or query_tile/screen_to_tile/query_path "
             "missing)");
    }
    const bool engage = usable && on_map(ctx) && has && defl > 0;
    s.sx = engage ? sx : 0;
    s.sy = engage ? sy : 0;

    /* an act on the focus (tap A, a wheel pick) makes the game walk to the thing itself: the walk
     * hands over without a stop (that would cancel the game's walk), forgets its move, and the
     * stick must pass through neutral before it walks again */
    if (s.engaged && acted_on_focus(ctx)) {
        drop_pending_move(ctx, s);
        s.move_active = false;
        s.dest = -1;
        s.engaged = false;
        s.blocked = false;
        s.run = false;
        s.lat_open = false;
        s.m.handovers++;
        if (gesture::Engine *eng = gesture::engine(ctx))
            eng->gate_ls();
        return;
    }

    if (!engage) {
        if (s.engaged)
            end_walk(ctx, s, has && on_map(ctx) ? StopCause::Release : StopCause::Interrupt, now);
        s.deflection = 0;
    } else {
        if (!s.engaged) {
            s.engaged = true;
            s.run = false;
            s.run_announced = false;
            s.attempted_since_engage = false;
            s.blocked = false;
            s.stop_open = false; /* re-engaged before rest: that overshoot trial is void */
            s.progress_us = now;
            s.stuck_counted = false;
        }
        s.deflection = defl;
        s.angle = std::atan2(double(sy), double(sx));
        /* walk.run_source = game_pref: with the game's Running preference on (T2.2, asked once
         * per tick) the band moves down to walk.pref_run_on/off, so a light push walks and a
         * fuller one runs: the mouse's Shift (game_mouse.cc:1081-1093) inverted onto deflection
         * (F3). A change while held flips s.run, and the Why::Run re-issue below sends it. */
        s.pref_running =
            int(tv(ctx, s.t.run_source)) == int(RunSource::GamePref) ? query_pref_running(ctx) : -1;
        const bool pref_band = s.pref_running == 1;
        s.run_on = tv(ctx, pref_band ? s.t.pref_run_on : s.t.run_on);
        s.run_off = tv(ctx, pref_band ? s.t.pref_run_off : s.t.run_off);
        s.run = decide_run(s.run, defl, s.run_on, s.run_off, tv(ctx, s.t.always_run) != 0,
                           (hs.player_flags & FGP_PF_CAN_RUN) != 0);
        if (!s.run)
            s.run_announced = false; /* the next run is a new run engagement */

        bool want = false;
        Why why = Why::Start;
        const double turn = tv(ctx, s.t.reissue_deg);
        const bool entered_now = s.prev_tile >= 0 && hs.player_tile != s.prev_tile;
        if (entered_now)
            s.last_hex_us = now;
        if (s.pend_move) {
            /* waiting for the safe point */
        } else if (s.blocked) {
            if (angle_diff_deg(s.angle, s.blocked_angle) > turn) {
                want = true;
                why = Why::Angle;
            } else if (s.run != s.blocked_run) {
                want = true;
                why = Why::Run;
            } else if (double(now - s.last_attempt_us) >= tv(ctx, s.t.blocked_retry) * kUsPerMs) {
                want = true;
                why = Why::Retry;
            }
        } else if (!s.move_active) {
            want = true;
            why = s.attempted_since_engage ? Why::Idle : Why::Start;
        } else if (angle_diff_deg(s.angle, s.issued_angle) > turn) {
            want = true;
            why = Why::Angle;
        } else if (remaining_now(ctx, s) <= int32_t(std::floor(tv(ctx, s.t.reissue_rem)))) {
            want = true;
            why = Why::Remaining;
        } else if (s.run != s.dest_run) {
            want = true;
            why = Why::Run;
        }
        /* A new move restarts the hex in progress (the engine re-paths from the tile the player
         * stands on), so while a move of ours runs, a change of direction or of walk/run waits
         * for the tick the player enters a hex, at most walk.reissue_hex_wait_ms (0 = at once).
         * R02: turning every 300 ms re-issued mid-hex each time and stalled the player. */
        if (want && s.move_active && moving && (why == Why::Angle || why == Why::Run)) {
            const double wait_us = tv(ctx, s.t.hex_wait) * kUsPerMs;
            const uint64_t since = std::max(s.last_hex_us, s.last_attempt_us);
            if (wait_us > 0 && !entered_now && double(now - since) < wait_us)
                want = false;
        }
        if (want &&
            (!s.attempted || double(now - s.last_attempt_us) >= tv(ctx, s.t.min_issue) * kUsPerMs))
            attempt(ctx, s, why, now);
    }

    /* overshoot trial: hexes entered after the release until the player is at rest */
    if (s.stop_open) {
        if (hs.player_tile >= 0 && hs.player_tile != s.stop_last_tile) {
            s.stop.overshoot++;
            s.stop_last_tile = hs.player_tile;
        }
        const bool performed = s.stop.performed;
        if (performed && !moving && ctx.tick_count >= s.stop_performed_tick + kIssueGraceTicks) {
            s.stop_open = false;
            s.stop.settled = true;
            s.stop.final_tile = hs.player_tile;
            s.stop.settle_us = now - s.stop.t_us;
            if (s.stop.cause == StopCause::Release && s.m.overshoots.size() < kMaxSamples)
                s.m.overshoots.push_back(s.stop.overshoot);
            if (s.stop.cause == StopCause::Release)
                report::add(ctx, "walk", "overshoot_hexes", s.stop.overshoot);
            emit_stop(ctx, s, s.stop, "settled");
        } else if (performed && moving && !s.stop_stuck_counted &&
                   now - s.stop_performed_us > kStuckUs) {
            s.stop_stuck_counted = true;
            s.m.stuck_after_release++;
            report::add(ctx, "walk", "stuck", 1);
        }
    }

    /* stuck: deflected, a destination to walk to, no hex entered */
    if (s.engaged && !s.blocked) {
        if (hs.player_tile != s.prev_tile && s.prev_tile >= 0) {
            s.progress_us = now;
            s.stuck_counted = false;
        } else if (!s.stuck_counted && now - s.progress_us > kStuckUs) {
            s.stuck_counted = true;
            s.m.stuck++;
            s.m.last_stuck_tile = hs.player_tile;
            report::add(ctx, "walk", "stuck", 1);
        }
    } else {
        s.progress_us = now;
    }

    const bool active = on_map(ctx) && (s.engaged || s.move_active || s.pend_move || s.stop_open);
    if (active) {
        if (!s.was_active)
            s.prev_tile = hs.player_tile; /* no "entered" count for the first frame */
        frame(ctx, s, now);
    } else {
        s.prev_valid = false;
    }
    s.was_active = active;
    s.prev_tile = hs.player_tile;
}

/* The engine paths a move from the player's tile when it is sent. The fork's main loop runs the
 * animations between the tick that chose the destination and this safe point, so the player may
 * have entered the next hex since: query the path again from there and hold it to the same
 * clamp. False: no path, or one leaving the scrollable area (the next tick chooses again). */
bool recheck_path(Ctx &ctx, WalkState &s, IssueRecord &rec) {
    if (!ctx.host.get_state || !ctx.host.query_path)
        return true;
    fgp_host_state now;
    std::memset(&now, 0, sizeof now);
    now.struct_size = sizeof now;
    ctx.host.get_state(ctx.host.user, &now);
    if (now.player_tile < 0 || now.player_tile == rec.from_tile)
        return true;
    s.m.rechecked++;
    fgp_path p;
    std::memset(&p, 0, sizeof p);
    s.m.path_queries++;
    if (ctx.host.query_path(ctx.host.user, s.pend_tile, &p) != 1 || !p.reachable || p.length <= 0) {
        rec.rejections.unreachable++;
        return false;
    }
    bool exit = false, cross = false;
    if (!path_clamp_ok(ctx, s, rec, p, &exit, &cross)) {
        rec.rejections.path_bounds++;
        return false;
    }
    s.pend_exit = exit;
    s.pend_cross = cross;
    rec.cross = cross;
    rec.exit = exit;
    rec.from_tile = now.player_tile;
    rec.path_len = p.length;
    s.pend_len = p.length;
    s.pend_path.assign(p.tiles, p.tiles + std::max(0, std::min(p.tile_count, FGP_PATH_MAX_TILES)));
    return true;
}

void w_safe_point(Ctx &ctx, void *p, fgp_phase phase) {
    WalkState &s = *static_cast<WalkState *>(p);
    if (!ctx.host.perform)
        return;
    const uint32_t gen = ctx.host_state.map_generation;
    if (s.pend_stop && (phase == FGP_PHASE_WORLD || phase == FGP_PHASE_COMBAT_TURN)) {
        s.pend_stop = false;
        if (s.pend_stop_gen == gen) {
            fgp_command c;
            std::memset(&c, 0, sizeof c);
            c.struct_size = sizeof c;
            c.type = FGP_CMD_STOP_MOVE;
            c.target = FGP_HANDLE_NONE;
            c.phases = FGP_PHASE_WORLD | FGP_PHASE_COMBAT_TURN;
            c.map_generation = gen;
            ctx.host.perform(ctx.host.user, &c);
            s.m.stops_performed++;
            if (s.stop_open && s.stop.seq == s.pend_stop_seq) {
                s.stop.performed = true;
                s.stop_performed_tick = ctx.tick_count;
                s.stop_performed_us = ctx.now_us;
            }
        }
    }
    if (s.pend_move && phase == FGP_PHASE_WORLD) {
        s.pend_move = false;
        IssueRecord rec = s.pend_rec;
        if (s.pend_gen != gen || !recheck_path(ctx, s, rec)) {
            rec.result = Result::Dropped;
            emit_issue(ctx, s, rec);
            return;
        }
        fgp_command c;
        std::memset(&c, 0, sizeof c);
        c.struct_size = sizeof c;
        c.type = FGP_CMD_MOVE_TO_TILE;
        c.target = FGP_HANDLE_NONE;
        c.arg = s.pend_tile;
        c.arg2 = s.pend_run ? int32_t(FGP_MOVE_RUN) : 0;
        /* a run re-issue of the same engagement is not a new run click: the host gives its
         * once-per-click run notices ("You are overloaded.") only for the first one */
        if (s.pend_run && s.run_announced)
            c.arg2 |= int32_t(FGP_MOVE_RUN_REPEAT);
        /* walk.seamless: a re-issue over a running move of ours may continue its walk cycle
         * (T3.1); the host still decides walk or run, AP and the path */
        if (s.move_active && s.t.seamless >= 0 && tv(ctx, s.t.seamless) != 0) {
            if (s.host_seamless == 1) {
                c.arg2 |= int32_t(FGP_MOVE_SEAMLESS);
            } else if (!s.logged_no_seamless) {
                s.logged_no_seamless = true;
                logf(ctx, FGP_LOG_INFO,
                     "walk: walk.seamless is on but the host does not answer move.seamless; "
                     "re-issues stay plain moves");
            }
        }
        c.phases = FGP_PHASE_WORLD;
        c.map_generation = gen;
        const int r = ctx.host.perform(ctx.host.user, &c);
        rec.result = r == 1 ? Result::Accepted : Result::Refused;
        if (r == 1) {
            if (s.move_active)
                s.m.restarts++;
            if ((c.arg2 & int32_t(FGP_MOVE_SEAMLESS)) != 0)
                s.m.seamless_sent++;
            if (s.pend_run) {
                s.m.runs_sent++;
                if ((c.arg2 & int32_t(FGP_MOVE_RUN_REPEAT)) != 0)
                    s.m.run_repeats_sent++;
                s.run_announced = true;
            }
            s.move_active = true;
            s.seen_moving = false;
            s.move_tick = ctx.tick_count;
            s.dest = s.pend_tile;
            s.dest_run = s.pend_run;
            s.issued_angle = s.pend_angle;
            s.path = s.pend_path;
            s.path_len = s.pend_len;
            /* a move on from a hex of the way out (a re-issue on the line, or past it with a
             * path in bounds) keeps that way: the player stands on it until the next hex */
            if (std::find(s.exit_path.begin(), s.exit_path.end(), rec.from_tile) ==
                s.exit_path.end())
                s.exit_path.clear();
            if (s.pend_exit) {
                for (int32_t t : s.pend_path)
                    if (std::find(s.exit_path.begin(), s.exit_path.end(), t) == s.exit_path.end())
                        s.exit_path.push_back(t);
                s.m.exit_moves++;
            }
            /* the same for a crossing in view: kept while the player stands on its hexes */
            if (std::find(s.cross_path.begin(), s.cross_path.end(), rec.from_tile) ==
                s.cross_path.end())
                s.cross_path.clear();
            if (s.pend_cross) {
                for (int32_t t : s.pend_path)
                    if (std::find(s.cross_path.begin(), s.cross_path.end(), t) ==
                        s.cross_path.end())
                        s.cross_path.push_back(t);
                s.m.cross_moves++;
            }
            s.path_start = rec.from_tile;
            if (rec.why != Why::Remaining && rec.why != Why::Run) {
                s.lat_open = true;
                s.lat_t0 = rec.t_us;
                s.lat_dir = s.pend_dir;
            }
        }
        emit_issue(ctx, s, rec);
    }
}

void w_reset(Ctx &ctx, void *p, ResetReason why) {
    WalkState &s = *static_cast<WalkState *>(p);
    if (why == ResetReason::MapChange)
        return; /* the generation check in tick voids the old map's walk */
    if (s.engaged || s.move_active || s.pend_move)
        end_walk(ctx, s, StopCause::Reset, ctx.now_us);
}

/* ---- state JSON ---- */

void add_rejections_json(cJSON *o, const Rejections &r) {
    cJSON_AddNumberToObject(o, "off_grid", r.off_grid);
    cJSON_AddNumberToObject(o, "blocked", r.blocked);
    cJSON_AddNumberToObject(o, "bounds", r.bounds);
    cJSON_AddNumberToObject(o, "path_bounds", r.path_bounds);
    cJSON_AddNumberToObject(o, "unreachable", r.unreachable);
    cJSON_AddNumberToObject(o, "detour", r.detour);
    cJSON_AddNumberToObject(o, "query_budget", r.query_budget);
}

void issue_json(cJSON *o, const IssueRecord &r) {
    cJSON_AddNumberToObject(o, "seq", double(r.seq));
    cJSON_AddNumberToObject(o, "t_ms", double(r.t_us) / kUsPerMs);
    cJSON_AddStringToObject(o, "why", why_name(r.why));
    cJSON_AddStringToObject(o, "result", result_name(r.result));
    cJSON_AddNumberToObject(o, "from", r.from_tile);
    cJSON_AddNumberToObject(o, "tile", r.tile);
    cJSON_AddBoolToObject(o, "run", r.run);
    cJSON_AddNumberToObject(o, "stick_deg", r.stick_deg);
    cJSON_AddNumberToObject(o, "ray", r.ray);
    cJSON_AddNumberToObject(o, "ray_deg", r.ray_deg);
    cJSON_AddNumberToObject(o, "hexes", r.hexes);
    cJSON_AddNumberToObject(o, "straight", r.straight);
    cJSON_AddNumberToObject(o, "path_len", r.path_len);
    cJSON_AddNumberToObject(o, "path_queries", r.path_queries);
    cJSON_AddNumberToObject(o, "tile_queries", r.tile_queries);
    cJSON_AddBoolToObject(o, "exit", r.exit);
    cJSON_AddBoolToObject(o, "cross", r.cross);
    add_rejections_json(cJSON_AddObjectToObject(o, "rejections"), r.rejections);
}

void stop_json(cJSON *o, const StopRecord &r) {
    cJSON_AddNumberToObject(o, "seq", double(r.seq));
    cJSON_AddNumberToObject(o, "t_ms", double(r.t_us) / kUsPerMs);
    cJSON_AddStringToObject(o, "cause", stop_cause_name(r.cause));
    cJSON_AddNumberToObject(o, "tile", r.tile);
    cJSON_AddBoolToObject(o, "performed", r.performed);
    cJSON_AddBoolToObject(o, "settled", r.settled);
    cJSON_AddNumberToObject(o, "overshoot", r.overshoot);
    cJSON_AddNumberToObject(o, "final_tile", r.final_tile);
    cJSON_AddNumberToObject(o, "settle_ms", double(r.settle_us) / kUsPerMs);
}

template <class T> void stats_json(cJSON *o, const char *name, std::vector<T> v) {
    cJSON *a = cJSON_AddObjectToObject(o, name);
    cJSON_AddNumberToObject(a, "count", double(v.size()));
    if (v.empty())
        return;
    std::sort(v.begin(), v.end());
    cJSON_AddNumberToObject(a, "min", double(v.front()));
    cJSON_AddNumberToObject(a, "median", double(v[v.size() / 2]));
    cJSON_AddNumberToObject(a, "max", double(v.back()));
    cJSON *all = cJSON_AddArrayToObject(a, "samples");
    for (T x : v)
        cJSON_AddItemToArray(all, cJSON_CreateNumber(double(x)));
}

void w_dump(Ctx &ctx, void *p, cJSON *o) {
    WalkState &s = *static_cast<WalkState *>(p);
    cJSON_AddBoolToObject(o, "available", s.lat_ok && s.host_ok);
    Phase ph = phase(ctx);
    cJSON_AddStringToObject(o, "phase", phase_name(ph));
    cJSON_AddBoolToObject(o, "engaged", s.engaged);
    cJSON_AddNumberToObject(o, "angle_deg", s.angle * kDegPerRad);
    cJSON_AddNumberToObject(o, "deflection", s.deflection);
    cJSON_AddBoolToObject(o, "run", s.run);
    const bool game_pref =
        s.t.run_source >= 0 && int(tv(ctx, s.t.run_source)) == int(RunSource::GamePref);
    cJSON_AddStringToObject(o, "run_source", game_pref ? "game_pref" : "deflection");
    cJSON_AddNumberToObject(o, "pref_running", game_pref ? s.pref_running : -1);
    cJSON_AddNumberToObject(o, "run_on", s.run_on);
    cJSON_AddNumberToObject(o, "run_off", s.run_off);
    cJSON_AddNumberToObject(o, "destination", s.move_active ? s.dest : -1);
    cJSON_AddNumberToObject(o, "path_len", s.move_active ? s.path_len : 0);
    cJSON_AddBoolToObject(o, "blocked", s.blocked);
    if (s.have_issue)
        issue_json(cJSON_AddObjectToObject(o, "last_issue"), s.last_issue);
    if (s.have_stop)
        stop_json(cJSON_AddObjectToObject(o, "last_stop"), s.last_stop);
    const FrameRecord &f = s.last_frame;
    cJSON *fr = cJSON_AddObjectToObject(o, "frame");
    cJSON_AddNumberToObject(fr, "t_ms", double(f.t_us) / kUsPerMs);
    cJSON_AddNumberToObject(fr, "tile", f.tile);
    cJSON_AddNumberToObject(fr, "x", f.x);
    cJSON_AddNumberToObject(fr, "y", f.y);
    cJSON_AddNumberToObject(fr, "anchor_tile", f.anchor_tile);
    cJSON_AddNumberToObject(fr, "wx", f.wx);
    cJSON_AddNumberToObject(fr, "wy", f.wy);
    cJSON_AddBoolToObject(fr, "in_bounds", f.in_bounds);

    const Measure &m = s.m;
    cJSON *mj = cJSON_AddObjectToObject(o, "measure");
    cJSON_AddNumberToObject(mj, "attempts", double(m.attempts));
    cJSON_AddNumberToObject(mj, "accepted", double(m.accepted));
    cJSON_AddNumberToObject(mj, "refused", double(m.refused));
    cJSON_AddNumberToObject(mj, "rejected", double(m.rejected));
    cJSON_AddNumberToObject(mj, "same_skipped", double(m.same_skipped));
    cJSON_AddNumberToObject(mj, "dropped", double(m.dropped));
    cJSON *wj = cJSON_AddObjectToObject(mj, "why");
    for (int i = 0; i < kWhyCount; ++i)
        cJSON_AddNumberToObject(wj, why_name(Why(i)), double(m.why[i]));
    add_rejections_json(cJSON_AddObjectToObject(mj, "rejections"), m.rejections);
    cJSON_AddNumberToObject(mj, "slides", double(m.slides));
    cJSON_AddNumberToObject(mj, "shortened", double(m.shortened));
    cJSON_AddNumberToObject(mj, "rechecked", double(m.rechecked));
    cJSON_AddNumberToObject(mj, "path_queries", double(m.path_queries));
    cJSON_AddNumberToObject(mj, "tile_queries", double(m.tile_queries));
    cJSON_AddNumberToObject(mj, "stops_sent", double(m.stops_sent));
    cJSON_AddNumberToObject(mj, "stops_performed", double(m.stops_performed));
    cJSON *sc = cJSON_AddObjectToObject(mj, "stops_by_cause");
    for (int i = 0; i < kStopCauseCount; ++i)
        cJSON_AddNumberToObject(sc, stop_cause_name(StopCause(i)), double(m.stops_by_cause[i]));
    cJSON_AddNumberToObject(mj, "frames", double(m.frames));
    cJSON_AddNumberToObject(mj, "bounds_violations", double(m.bounds_violations));
    cJSON_AddNumberToObject(mj, "last_violation_tile", m.last_violation_tile);
    cJSON *vt = cJSON_AddArrayToObject(mj, "violation_tiles");
    for (int32_t t : m.violation_tiles)
        cJSON_AddItemToArray(vt, cJSON_CreateNumber(t));
    cJSON_AddNumberToObject(mj, "hexes_entered", double(m.hexes_entered));
    cJSON_AddNumberToObject(mj, "restarts", double(m.restarts));
    cJSON_AddNumberToObject(mj, "seamless_sent", double(m.seamless_sent));
    cJSON_AddNumberToObject(mj, "runs_sent", double(m.runs_sent));
    cJSON_AddNumberToObject(mj, "run_repeats_sent", double(m.run_repeats_sent));
    cJSON_AddNumberToObject(mj, "stuck", double(m.stuck));
    cJSON_AddNumberToObject(mj, "last_stuck_tile", m.last_stuck_tile);
    cJSON_AddNumberToObject(mj, "stuck_after_release", double(m.stuck_after_release));
    cJSON_AddNumberToObject(mj, "map_changes", double(m.map_changes));
    cJSON_AddNumberToObject(mj, "left_map", double(m.left_map));
    cJSON_AddNumberToObject(mj, "exit_moves", double(m.exit_moves));
    cJSON_AddNumberToObject(mj, "exit_reach", double(m.exit_reach));
    cJSON_AddNumberToObject(mj, "exit_path_frames", double(m.exit_path_frames));
    cJSON_AddNumberToObject(mj, "cross_moves", double(m.cross_moves));
    cJSON_AddNumberToObject(mj, "cross_path_frames", double(m.cross_path_frames));
    cJSON_AddNumberToObject(mj, "handovers", double(m.handovers));
    stats_json(mj, "overshoot", m.overshoots);
    stats_json(mj, "latency_ms", m.latency_ms);
}

void w_shutdown(Ctx &, void *p) {
    delete static_cast<WalkState *>(p);
}

const Measure kEmpty;

} // namespace

void set_observer(Ctx &ctx, const Observer &o) {
    if (WalkState *s = state(ctx))
        s->obs = o;
}

void clear_observer(Ctx &ctx) {
    set_observer(ctx, Observer());
}

const Measure &measure(Ctx &ctx) {
    WalkState *s = state(ctx);
    return s ? s->m : kEmpty;
}

void reset_measure(Ctx &ctx) {
    if (WalkState *s = state(ctx))
        s->m = Measure();
}

Phase phase(Ctx &ctx) {
    WalkState *s = state(ctx);
    if (!s)
        return Phase::Idle;
    if (s->engaged)
        return s->blocked ? Phase::Blocked : Phase::Walking;
    if (s->stop_open || s->pend_stop || s->move_active)
        return Phase::Stopping;
    return Phase::Idle;
}

int32_t destination(Ctx &ctx) {
    WalkState *s = state(ctx);
    return s && s->move_active ? s->dest : -1;
}

int32_t remaining(Ctx &ctx) {
    WalkState *s = state(ctx);
    return s ? remaining_now(ctx, *s) : -1;
}

Probe probe(Ctx &ctx) {
    Probe p;
    WalkState *s = state(ctx);
    if (!s)
        return p;
    p.engaged = s->engaged;
    p.sx = s->sx;
    p.sy = s->sy;
    p.phase = phase(ctx);
    p.move_active = s->move_active;
    p.anchor_tile = s->anchor;
    return p;
}

} // namespace walk
} // namespace world
} // namespace fgp

extern const fgp::Module fgp_module_walk = {"walk",
                                            fgp::world::walk::w_init,
                                            fgp::world::walk::w_start,
                                            fgp::world::walk::w_tick,
                                            nullptr,
                                            fgp::world::walk::w_safe_point,
                                            fgp::world::walk::w_reset,
                                            fgp::world::walk::w_dump,
                                            fgp::world::walk::w_shutdown};
