/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Stick-walk (W02): geometry, projection, clamp, detour, cadence, stop, interrupts, hand-off with
 * the hold-A wheel, and the measurement hooks, on the HexWorld fake. Mechanics only. */

#include "doctest.h"

#include "bind_rig.h"
#include "core/ctx_internal.h"
#include "fake_host/hex_world.h"
#include "fallout_gamepad/fallout_gamepad.h"
#include "tuning/tunables.h"
#include "world/lattice.h"
#include "world/walk.h"

#include <cmath>
#include <string>
#include <vector>

using fgp_test::HexWorld;
namespace wk = fgp::world::walk;

namespace {

constexpr double kPi = 3.14159265358979323846;

fgp::world::Lattice lattice() {
    fgp::world::Lattice lat;
    std::string err;
    REQUIRE(fgp::world::load_lattice("fo2", &lat, &err));
    return lat;
}

struct WalkRig {
    HexWorld w{40, 40};
    fgp_ctx *ctx = nullptr;
    fgp_device_state pad{};
    uint64_t t_ms = 0;
    std::vector<wk::FrameRecord> frames;
    std::vector<wk::IssueRecord> issues;
    std::vector<wk::StopRecord> stops;

    explicit WalkRig(bool seamless_host = false) {
        w.seamless_supported = seamless_host;
        w.place(w.tile(20, 20));
        fgp_host h = w.host();
        fgp_init init;
        fgp_init_defaults(&init);
        init.profile = "fo2";
        ctx = fgp_create(&h, &init);
        REQUIRE(ctx);
        int bit = 0;
        for (const std::string &n : bindtest::condition_names())
            REQUIRE(fgp_register_condition(ctx, n.c_str(), uint64_t(1) << bit++) == FGP_OK);
        pad.struct_size = sizeof pad;
        pad.connected = 1;
        wk::Observer o;
        o.user = this;
        o.frame = [](void *u, const wk::FrameRecord &f) {
            static_cast<WalkRig *>(u)->frames.push_back(f);
        };
        o.issue = [](void *u, const wk::IssueRecord &r) {
            static_cast<WalkRig *>(u)->issues.push_back(r);
        };
        o.stop = [](void *u, const wk::StopRecord &r) {
            static_cast<WalkRig *>(u)->stops.push_back(r);
        };
        wk::set_observer(*ctx, o);
        tick();
    }
    ~WalkRig() { fgp_destroy(ctx); }

    /* the fork's main loop: input (fgp_tick), then the animation tickers, then the safe point;
     * false: the safe point straight after the tick */
    bool engine_order = false;

    void tick(uint64_t step = 16) {
        t_ms += step;
        w.now_ms = double(t_ms);
        fgp_feed_device(ctx, 0, &pad);
        fgp_tick(ctx, t_ms * 1000);
        if (engine_order)
            w.advance(double(step));
        fgp_safe_point(ctx, FGP_PHASE_WORLD);
        if (!engine_order)
            w.advance(double(step));
    }
    void run(uint64_t ms) {
        const uint64_t end = t_ms + ms;
        while (t_ms < end)
            tick(end - t_ms < 16 ? end - t_ms : 16);
    }
    void stick(double x, double y) {
        pad.axes[FGP_AXIS_LX] = float(x);
        pad.axes[FGP_AXIS_LY] = float(y);
    }
    /* full deflection scaled to `d` at screen angle `deg` (counter-clockwise from east, so y is
     * negated for the +y-down stick) */
    void push(double deg, double d = 1.0) {
        stick(d * std::cos(deg * kPi / 180), -d * std::sin(deg * kPi / 180));
    }
    void set(const char *key, double v) { REQUIRE(fgp_tunable_set(ctx, key, v) == FGP_OK); }

    std::vector<fgp_test::PerformRecord> moves() const {
        std::vector<fgp_test::PerformRecord> v;
        for (const auto &p : w.performs)
            if (p.cmd.type == FGP_CMD_MOVE_TO_TILE)
                v.push_back(p);
        return v;
    }
    int stops_performed() const {
        int n = 0;
        for (const auto &p : w.performs)
            n += p.cmd.type == FGP_CMD_STOP_MOVE;
        return n;
    }
    std::vector<double> move_times() const {
        std::vector<double> v;
        for (size_t i = 0; i < w.performs.size(); ++i)
            if (w.performs[i].cmd.type == FGP_CMD_MOVE_TO_TILE)
                v.push_back(w.perform_ms[i]);
        return v;
    }
    const wk::Measure &m() const { return wk::measure(*ctx); }
    void clear() {
        w.clear_recordings();
        w.perform_ms.clear();
        w.entered.clear();
        frames.clear();
        issues.clear();
        stops.clear();
    }
};

} // namespace

/* ---------------------------------------------------------------- geometry */

TEST_CASE("walk: hex_length is the hex distance between tile centres") {
    const auto lat = lattice();
    CHECK(wk::hex_length(lat, 32, 0) == doctest::Approx(1));
    CHECK(wk::hex_length(lat, 16, -12) == doctest::Approx(1));
    CHECK(wk::hex_length(lat, -16, 12) == doctest::Approx(1));
    CHECK(wk::hex_length(lat, 0, -24) == doctest::Approx(2)); /* NE + NW */
    CHECK(wk::hex_length(lat, 0, 48) == doctest::Approx(4));
    CHECK(wk::hex_length(lat, 48, -12) == doctest::Approx(2));
    CHECK(wk::hex_length(lat, 128, 0) == doctest::Approx(4));
    CHECK(wk::hex_length(lat, -80, -36) == doctest::Approx(4)); /* W + 3 NW */
    CHECK(wk::hex_length(lat, 0, 0) == 0);
    /* against the fake's own hex distance on a spread of tiles */
    HexWorld w(30, 30);
    const int32_t a = w.tile(15, 15);
    for (int32_t q = 5; q < 25; q += 3)
        for (int32_t r = 5; r < 25; r += 2) {
            int32_t ax, ay, bx, by;
            w.centre(a, &ax, &ay);
            w.centre(w.tile(q, r), &bx, &by);
            CHECK(wk::hex_length(lat, bx - ax, by - ay) ==
                  doctest::Approx(w.distance(a, w.tile(q, r))));
        }
}

TEST_CASE("walk: projection is the look-ahead in hexes in every direction") {
    const auto lat = lattice();
    wk::Vec2 e = wk::project(lat, 0, 4);
    CHECK(e.x == doctest::Approx(128));
    CHECK(e.y == doctest::Approx(0).epsilon(1e-9));
    wk::Vec2 n = wk::project(lat, -kPi / 2, 4); /* screen up */
    CHECK(n.x == doctest::Approx(0).epsilon(1e-9));
    CHECK(n.y == doctest::Approx(-48));
    wk::Vec2 ne = wk::project(lat, std::atan2(-12.0, 16.0), 3);
    CHECK(ne.x == doctest::Approx(48));
    CHECK(ne.y == doctest::Approx(-36));
    for (int deg = 0; deg < 360; deg += 7) {
        const wk::Vec2 v = wk::project(lat, deg * kPi / 180, 4);
        CHECK(wk::hex_length(lat, v.x, v.y) == doctest::Approx(4));
    }
}

TEST_CASE("walk: detour rule, run hysteresis, angle difference") {
    CHECK(wk::detour_ok(8, 4, 1.5, 2));
    CHECK(!wk::detour_ok(9, 4, 1.5, 2));
    CHECK(!wk::detour_ok(0, 4, 1.5, 2));
    CHECK(!wk::decide_run(false, 0.7, 0.75, 0.65, false, true));
    CHECK(wk::decide_run(false, 0.75, 0.75, 0.65, false, true));
    CHECK(wk::decide_run(true, 0.7, 0.75, 0.65, false, true));
    CHECK(!wk::decide_run(true, 0.6, 0.75, 0.65, false, true));
    CHECK(wk::decide_run(false, 0.1, 0.75, 0.65, true, true));
    CHECK(!wk::decide_run(true, 1.0, 0.75, 0.65, true, false)); /* sneaking forbids it */
    CHECK(wk::angle_diff_deg(0.1, 2 * kPi - 0.1) == doctest::Approx(0.2 * 180 / kPi));
    CHECK(wk::angle_diff_deg(0, kPi) == doctest::Approx(180));
}

/* ---------------------------------------------------------------- live module on HexWorld */

TEST_CASE("walk: projection sends a destination 4 hexes along the stick") {
    WalkRig r;
    CHECK(wk::phase(*r.ctx) == wk::Phase::Idle);
    r.push(0, 0.5); /* east, walking */
    r.tick();
    auto mv = r.moves();
    REQUIRE(mv.size() == 1);
    CHECK(mv[0].cmd.arg == r.w.tile(24, 20));
    CHECK(mv[0].cmd.arg2 == 0);
    CHECK(mv[0].result == 1);
    CHECK(wk::phase(*r.ctx) == wk::Phase::Walking);
    CHECK(wk::destination(*r.ctx) == r.w.tile(24, 20));

    /* screen up, 4 hexes: (+2, -4) in axial = (0, -48) px */
    WalkRig u;
    u.push(90, 0.5);
    u.tick();
    REQUIRE(u.moves().size() == 1);
    CHECK(u.moves()[0].cmd.arg == u.w.tile(22, 16));

    /* a longer look-ahead (preset) */
    WalkRig l;
    REQUIRE(fgp_preset_apply(l.ctx, "walk-long") == FGP_OK);
    double la = 0;
    REQUIRE(fgp_tunable_get(l.ctx, "walk.lookahead_hexes", &la) == FGP_OK);
    l.push(180, 0.5);
    l.tick();
    REQUIRE(l.moves().size() == 1);
    CHECK(l.w.distance(l.w.tile(20, 20), l.moves()[0].cmd.arg) == int(std::lround(la)));
}

TEST_CASE("walk: the destination is clamped to the scrollable area, not the view") {
    WalkRig r;
    r.w.set_bounds(0, 0, 22, 39); /* two hexes east of the player is the last in bounds */
    r.set("walk.slide_deg", 0);   /* (with slides it walks along the edge: below) */
    r.push(0, 0.5);
    r.tick();
    REQUIRE(r.moves().size() == 1);
    CHECK(r.moves()[0].cmd.arg == r.w.tile(22, 20));
    CHECK(r.issues.back().rejections.bounds == 2);
    /* walk to the edge and keep pushing: nothing valid -> no move, blocked */
    r.run(2000);
    CHECK(r.w.player == r.w.tile(22, 20));
    CHECK(wk::phase(*r.ctx) == wk::Phase::Blocked);
    CHECK(r.m().bounds_violations == 0);
    for (const auto &p : r.moves())
        CHECK(r.w.in_bounds(p.cmd.arg));
    /* with slide rays it follows the edge, never leaving the area */
    r.set("walk.slide_deg", 60);
    r.clear();
    r.push(20, 1.0);
    r.run(3000);
    CHECK(!r.moves().empty());
    for (const auto &p : r.moves())
        CHECK(r.w.in_bounds(p.cmd.arg));
    for (int32_t t : r.w.entered)
        CHECK(r.w.in_bounds(t));
    CHECK(r.m().bounds_violations == 0);

    /* the camera panned far away: the player is off screen, walking still works */
    WalkRig c;
    c.w.cam_x = 5000;
    c.w.cam_y = -3000;
    c.push(180, 0.5);
    c.tick();
    REQUIRE(c.moves().size() == 1);
    CHECK(c.moves()[0].cmd.arg == c.w.tile(16, 20));
}

TEST_CASE("walk: a line of scroll blockers is not crossed (the path is clamped too)") {
    WalkRig r;
    r.set("walk.slide_deg", 0);
    /* walkable blocker tiles in a closed vertical line two hexes east: the tiles beyond are "in
     * bounds" by themselves, as in a Fallout 2 map without EDG data */
    for (int32_t row = 0; row < 40; ++row)
        r.w.set_blocker(r.w.tile(32 - row / 2, row));
    REQUIRE(!r.w.in_bounds(r.w.tile(22, 20)));
    REQUIRE(r.w.in_bounds(r.w.tile(24, 20)));
    r.push(0, 1.0);
    r.run(3000);
    REQUIRE(!r.moves().empty());
    CHECK(r.w.player == r.w.tile(21, 20));
    CHECK(r.m().rejections.path_bounds > 0);
    CHECK(r.m().bounds_violations == 0);
    for (int32_t t : r.w.entered)
        CHECK(r.w.in_bounds(t));
    CHECK(wk::phase(*r.ctx) == wk::Phase::Blocked);
}

TEST_CASE("walk: a line of scroll blockers in view is crossed, as a click may (NCR council)") {
    /* the test above with the camera known: Fallout 2 maps draw scroll-blocker lines through
     * buildings (NCR: between the hallway and Tandi's office), and a click walks across them;
     * the walk now crosses a line when the whole path is in the map view */
    WalkRig r;
    r.set("walk.slide_deg", 0);
    for (int32_t row = 0; row < 40; ++row)
        r.w.set_blocker(r.w.tile(32 - row / 2, row));
    r.w.state.camera_center_tile = r.w.tile(20, 20); /* view 1280 x 2 * 340 */
    r.push(0, 1.0);
    r.run(3000);
    REQUIRE(!r.moves().empty());
    CHECK(r.w.q_of(r.w.player) > 22);
    CHECK(r.w.r_of(r.w.player) == 20);
    CHECK(r.m().cross_moves > 0);
    CHECK(r.m().bounds_violations == 0);
    bool crossed = false;
    for (int32_t t : r.w.entered) {
        crossed = crossed || !r.w.in_bounds(t);
        int32_t x = 0, y = 0;
        r.w.centre(t, &x, &y);
        CHECK(x < 1280); /* never off screen */
    }
    CHECK(crossed);
}

TEST_CASE("walk: a line of scroll blockers out of view is not crossed") {
    /* the camera held west (the fake camera does not follow): the line and everything beyond it
     * is off screen, where no click reaches */
    WalkRig r;
    r.set("walk.slide_deg", 0);
    for (int32_t row = 0; row < 40; ++row)
        r.w.set_blocker(r.w.tile(32 - row / 2, row));
    r.w.cam_x = -150; /* the player (20, 20) at x 1210, (22, 20) on the line at 1274, (23, 20) at
                         1306 */
    r.w.state.camera_center_tile = r.w.tile(20, 20);
    r.push(0, 1.0);
    r.run(3000);
    CHECK(r.m().cross_moves == 0);
    CHECK(r.m().rejections.path_bounds > 0);
    CHECK(r.m().bounds_violations == 0);
    for (int32_t t : r.w.entered)
        CHECK(r.w.in_bounds(t));
    CHECK(r.w.player == r.w.tile(21, 20));
}

TEST_CASE("walk: with the camera panned away (not following), in-bounds paths off screen walk") {
    /* camera.follow off: the view rule only adds crossings on screen; off screen the in-bounds
     * rule holds as before (the clamp uses the scrollable area, not the view) */
    WalkRig r;
    r.set("walk.slide_deg", 0);
    r.set("camera.follow", 0);
    r.w.cam_x = 1200; /* the whole map west of the view */
    r.w.state.camera_center_tile = r.w.tile(20, 20);
    r.push(0, 1.0);
    r.run(1000);
    REQUIRE(!r.moves().empty());
    CHECK(r.w.q_of(r.w.player) > 20);
}

namespace {

/* The scroll-blocker line of the test above (q = 32 - r / 2: two hexes east of the player at
 * row 20) and a line of exit grids `gap` hexes beyond it, as Fallout 2 maps lay them out
 * (Klamath downtown: the line about 5 hexes short of the exit grids). */
void blocker_line_and_exits(WalkRig &r, int32_t gap) {
    for (int32_t row = 0; row < 40; ++row) {
        r.w.set_blocker(r.w.tile(32 - row / 2, row));
        const int32_t q = 32 - row / 2 + gap;
        if (q < 40)
            r.w.set_exit(r.w.tile(q, row));
    }
    r.w.exit_arrival = r.w.tile(5, 5);
}

} // namespace

TEST_CASE("walk: an exit grid beyond the scroll-blocker line is walked onto (the way out)") {
    /* within the look-ahead: the stick's own ray takes the exit grid across the line */
    WalkRig r;
    blocker_line_and_exits(r, 2);
    r.push(0, 1.0);
    r.run(3000);
    REQUIRE(r.w.exits_taken.size() == 1);
    CHECK(r.w.exits_taken[0] == r.w.tile(24, 20));
    CHECK(r.w.player == r.w.tile(5, 5));
    CHECK(r.m().map_changes == 1);
    CHECK(r.m().exit_moves >= 1);
    CHECK(r.m().bounds_violations == 0); /* the blocker hex on the way out is not a violation */
    CHECK(r.m().exit_path_frames > 0);
    bool exit_issue = false;
    for (const auto &i : r.issues)
        exit_issue = exit_issue || (i.result == wk::Result::Accepted && i.exit);
    CHECK(exit_issue);

    /* beyond the look-ahead (the default 4): the ray is followed to the exit grid, the slides
     * along the line are not taken */
    WalkRig f;
    blocker_line_and_exits(f, 7);
    f.push(0, 1.0);
    f.run(5000);
    REQUIRE(f.w.exits_taken.size() == 1);
    CHECK(f.w.exits_taken[0] == f.w.tile(29, 20));
    CHECK(f.m().exit_reach >= 1);
    CHECK(f.m().bounds_violations == 0);
    CHECK(f.m().slides == 0);

    /* diagonally into the line: still out through the exit grids */
    WalkRig d;
    blocker_line_and_exits(d, 3);
    d.push(30, 1.0);
    d.run(5000);
    CHECK(d.w.exits_taken.size() == 1);
    CHECK(d.m().bounds_violations == 0);

    /* an exit grid to the world map: the hex map goes away mid-walk, the stop that cannot be
     * performed there is void and the walk is idle (not "stopping" for the whole world map) */
    WalkRig m;
    blocker_line_and_exits(m, 2);
    m.w.exit_to_worldmap = true;
    m.push(0, 1.0);
    m.run(3000);
    REQUIRE(m.w.exits_taken.size() == 1);
    m.stick(0, 0);
    m.run(500);
    CHECK(wk::phase(*m.ctx) == wk::Phase::Idle);
    CHECK(m.m().left_map == 1);
    CHECK(m.m().bounds_violations == 0);

    /* pushing away from the exits never takes one; without exit grids the line holds (above) */
    WalkRig a;
    blocker_line_and_exits(a, 2);
    a.push(180, 1.0);
    a.run(3000);
    CHECK(a.w.exits_taken.empty());
    CHECK(a.m().exit_moves == 0);
}

TEST_CASE("walk: detours are rejected, a wall is walked up to, slides, then stops") {
    WalkRig r;
    /* a wall three hexes east of the player, rows 0..37 (the way round is at the far end) */
    for (int32_t row = 0; row < 38; ++row) /* a vertical zig-zag on screen, closed */
        r.w.set_wall(r.w.tile(33 - row / 2, row));
    REQUIRE(r.w.is_wall(r.w.tile(23, 20)));
    r.set("walk.slide_deg", 0);
    r.push(0, 0.5);
    r.tick();
    REQUIRE(r.moves().size() == 1);
    /* 4 east is beyond the wall (a long detour), 3 east is the wall: 2 east */
    CHECK(r.moves()[0].cmd.arg == r.w.tile(22, 20));
    const wk::IssueRecord &first = r.issues.back();
    CHECK(first.rejections.detour + first.rejections.unreachable >= 1);
    CHECK(first.rejections.blocked == 1);
    CHECK(first.ray == 0);
    for (const auto &p : r.moves())
        CHECK(r.w.find_path(r.w.tile(20, 20), p.cmd.arg, true).size() <= 2 * 1.5 + 2);

    /* at the wall, slide off: no slide -> blocked, no move, nothing walks round */
    r.run(1500);
    CHECK(r.w.player == r.w.tile(22, 20));
    r.stick(0, 0);
    r.run(500);
    r.clear();
    r.push(0, 0.5);
    r.run(600);
    CHECK(r.moves().empty());
    CHECK(wk::phase(*r.ctx) == wk::Phase::Blocked);
    CHECK(r.w.player == r.w.tile(22, 20));
    CHECK(r.m().rejected >= 1);
    /* with the slide rays: the walk slides along the wall */
    r.set("walk.slide_deg", 60);
    r.stick(0, 0);
    r.run(300);
    r.clear();
    r.push(0, 0.5);
    r.tick();
    REQUIRE(r.moves().size() == 1);
    CHECK(r.issues.back().ray != 0);
    CHECK(!r.w.is_wall(r.moves()[0].cmd.arg));
    r.run(1000);
    CHECK(r.w.player != r.w.tile(22, 20));
    for (int32_t t : r.w.entered)
        CHECK(!r.w.is_wall(t));
}

TEST_CASE("walk: an enclosed destination is unreachable, a blocked one is skipped") {
    WalkRig r;
    /* ring of walls around (24, 20): its inside is walkable but has no path */
    for (int d = 0; d < 6; ++d)
        r.w.set_wall(r.w.neighbour(r.w.tile(24, 20), d));
    r.push(0, 0.5);
    r.tick();
    const wk::IssueRecord &i = r.issues.back();
    CHECK(i.rejections.unreachable == 1); /* (24, 20) */
    CHECK(i.rejections.blocked == 1);     /* (23, 20) */
    REQUIRE(r.moves().size() == 1);
    CHECK(r.moves()[0].cmd.arg == r.w.tile(22, 20));
}

TEST_CASE("walk: re-issue cadence") {
    WalkRig r;
    r.push(0, 0.5);
    r.run(3000);
    /* steady heading: start, then re-issues only when <= 2 hexes remain */
    auto t = r.move_times();
    REQUIRE(t.size() >= 3);
    for (size_t i = 1; i < t.size(); ++i)
        CHECK(t[i] - t[i - 1] >= 120);
    CHECK(r.m().why[int(wk::Why::Start)] == 1);
    CHECK(r.m().why[int(wk::Why::Remaining)] >= 2);
    CHECK(r.m().why[int(wk::Why::Angle)] == 0);
    /* the player never stopped: every re-issue replaced a running move */
    CHECK(r.m().restarts == r.m().accepted - 1);
    CHECK(r.w.moving);
    CHECK(r.m().stuck == 0);

    /* a small turn (10 deg) issues nothing; a turn past 20 deg does, when the player enters the
       next hex (walk.reissue_hex_wait_ms; 4 hexes per second here) */
    r.clear();
    r.run(50);
    const size_t before = r.moves().size();
    r.push(10, 0.5);
    r.run(48);
    (void)before;
    for (const auto &i : r.issues)
        CHECK(i.why != wk::Why::Angle);
    r.push(35, 0.5);
    r.run(300); /* one hex at most */
    bool angle = false;
    for (const auto &i : r.issues)
        angle = angle || (i.why == wk::Why::Angle && i.result == wk::Result::Accepted);
    CHECK(angle);

    /* min_issue_ms holds back a quick second turn */
    r.set("walk.min_issue_ms", 500);
    r.clear();
    r.push(90, 0.5);
    r.tick();
    r.push(180, 0.5);
    r.run(400);
    auto tt = r.move_times();
    for (size_t i = 1; i < tt.size(); ++i)
        CHECK(tt[i] - tt[i - 1] >= 500);
}

TEST_CASE("walk: turning steadily does not stall the player (direction changes wait for a hex)") {
    /* R02 live run, Arroyo village: a stick turning 22.5 degrees every 300 ms re-issued mid-hex
     * every time; each new move restarts the hex (engine and HexWorld alike), so the player
     * stood on one tile for more than 1 s with the stick deflected: a stuck state. */
    WalkRig r;
    r.w.walk_hps = 2.3; /* the game's walk: steady legs measured 2.3 hexes per second */
    r.push(0, 0.6);
    r.run(600);
    const uint64_t hexes0 = r.m().hexes_entered;
    for (int k = 1; k <= 16; ++k) {
        r.push(k * 22.5, 0.6);
        r.run(300);
    }
    CHECK(r.m().stuck == 0);
    /* 4.8 s of walking at 2.3 hexes per second: most of it is progress */
    CHECK(r.m().hexes_entered - hexes0 >= 8);
    /* every angle re-issue while moving went out on the tick the player entered a hex */
    int angle = 0;
    for (const auto &i : r.issues)
        if (i.why == wk::Why::Angle && i.result == wk::Result::Accepted)
            ++angle;
    CHECK(angle >= 6);

    /* walk.reissue_hex_wait_ms = 0: at once again (the W02 behaviour) */
    WalkRig r2;
    r2.set("walk.reissue_hex_wait_ms", 0);
    r2.push(0, 0.6);
    r2.run(600);
    r2.w.walk_hps = 2.3;
    r2.push(90, 0.6);
    r2.run(130); /* min_issue_ms after the last attempt at most */
    bool at_once = false;
    for (const auto &i : r2.issues)
        at_once = at_once || (i.why == wk::Why::Angle && i.result == wk::Result::Accepted);
    CHECK(at_once);
}

TEST_CASE(
    "walk: the path is checked again when the player entered a hex before the move went out") {
    /* R02 live runs (Klamath, Vault City): the fork runs the animation tickers between the
     * library's tick and the safe point that sends the move, so the player can enter the next hex
     * in between. The engine paths from there, not from the hex the walk validated the path
     * from; that path can cross scroll blockers. */
    WalkRig r;
    r.engine_order = true;
    /* re-issues at once (W02): turns then go out at any point of a hex, as starts and
     * "remaining" re-issues do with any setting */
    r.set("walk.reissue_hex_wait_ms", 0);
    /* scattered scroll blockers: walkable hexes outside the scrollable area */
    for (int q = 0; q < 40; ++q)
        for (int rr = 0; rr < 40; ++rr)
            if ((q * 7 + rr * 3) % 11 == 0 && r.w.tile(q, rr) != r.w.tile(20, 20))
                r.w.set_blocker(r.w.tile(q, rr));
    for (int i = 0; i < 160; ++i) { /* turning steadily, walking and running */
        r.push(i * 37.0, i % 3 == 0 ? 1.0 : 0.6);
        r.run(130);
    }
    CHECK(r.m().stuck == 0);
    CHECK(r.m().bounds_violations == 0);
    CHECK(r.m().hexes_entered > 40);
    CHECK(r.m().rechecked > 0);
    /* every move went out with the path the walk checked, from the tile it checked it from */
    std::vector<const wk::IssueRecord *> sent;
    for (const wk::IssueRecord &i : r.issues)
        if (i.result == wk::Result::Accepted)
            sent.push_back(&i);
    REQUIRE(sent.size() == r.w.moves.size());
    for (size_t i = 0; i < sent.size(); ++i) {
        CAPTURE(i);
        CHECK(sent[i]->from_tile == r.w.moves[i].from);
        CHECK(sent[i]->path_len == int32_t(r.w.moves[i].path.size()));
        for (int32_t t : r.w.moves[i].path)
            CHECK(r.w.in_bounds(t));
    }
}

TEST_CASE("walk: a critter stepping into the path does not lead the player out of bounds") {
    /* R02 live run, Vault City courtyard: the player stood on a scroll-blocker tile (outside
     * the scrollable area) and then took the exit grid. The engine re-paths a move whose next
     * hex becomes blocked, from there to the old target, with no regard for the scroll limits;
     * the walk validates only its own paths. The fork now ends such a move on its tile instead
     * (ANIM_SAD_KEEP_PATH) and the walk sends a new, validated destination. */
    for (bool keep : {false, true}) {
        CAPTURE(keep);
        WalkRig r;
        r.w.keep_path = keep;
        /* a corridor along row 20: walls below, a line of scroll blockers above */
        for (int q = 15; q <= 35; ++q) {
            r.w.set_wall(r.w.tile(q, 21));
            r.w.set_blocker(r.w.tile(q, 19));
        }
        r.set("walk.lookahead_hexes", 8); /* no re-issue of ours near the critter */
        r.push(0, 0.5);
        while (!(r.w.player == r.w.tile(23, 20) && r.w.progress > 0.8) && r.t_ms < 5000)
            r.tick();
        REQUIRE(r.w.player == r.w.tile(23, 20));
        r.w.set_wall(r.w.tile(24, 20)); /* a critter steps into the next hex */
        r.run(2000);
        if (keep) {
            CHECK(r.m().bounds_violations == 0);
            CHECK(r.m().stuck == 0);
            CHECK(r.w.entered.back() == r.w.tile(23, 20));
        } else {
            std::string tr;
            for (int32_t t : r.w.entered)
                tr += std::to_string(r.w.q_of(t)) + "," + std::to_string(r.w.r_of(t)) + " ";
            CAPTURE(tr);
            CHECK(r.m().bounds_violations > 0); /* the original engine rule: the defect */
        }
    }
}

TEST_CASE("walk: a short destination is not restarted before the player gets there") {
    WalkRig r;
    /* every destination is at most 2 hexes away: a "remaining" re-issue must not restart it */
    r.set("walk.lookahead_hexes", 2);
    r.set("walk.reissue_remaining_hexes", 2);
    r.push(0, 0.5);
    r.run(2000);
    CHECK(r.w.distance(r.w.tile(20, 20), r.w.player) >= 5);
    CHECK(r.m().stuck == 0);
    CHECK(r.m().same_skipped > 0);
}

TEST_CASE("walk: walk and run by deflection with hysteresis, never when the host forbids it") {
    WalkRig r;
    r.push(0, 0.5);
    r.tick();
    REQUIRE(!r.moves().empty());
    CHECK(r.moves().back().cmd.arg2 == 0);
    r.run(200);
    r.push(0, 0.8); /* >= run_on */
    r.run(150);
    CHECK(r.moves().back().cmd.arg2 == 1);
    CHECK(r.issues.back().why == wk::Why::Run);
    r.push(0, 0.7); /* between run_off and run_on: still running */
    r.run(300);
    CHECK(r.moves().back().cmd.arg2 ==
          int32_t(FGP_MOVE_RUN | FGP_MOVE_RUN_REPEAT)); /* a re-issue */
    r.push(0, 0.6);                                     /* below run_off */
    r.run(200);
    CHECK(r.moves().back().cmd.arg2 == 0);

    /* sneaking without permission (CAN_RUN clear): never run */
    r.w.can_run = false;
    r.w.sneaking = true;
    r.clear();
    r.push(0, 1.0);
    r.run(1000);
    REQUIRE(!r.moves().empty());
    for (const auto &p : r.moves())
        CHECK(p.cmd.arg2 == 0);

    /* always run */
    WalkRig a;
    a.set("walk.always_run", 1);
    a.push(0, 0.3);
    a.tick();
    REQUIRE(!a.moves().empty());
    CHECK(a.moves().back().cmd.arg2 == 1);
}

namespace {
/* the deflection hysteresis of "walk and run by deflection" above, on a fresh walk */
void check_deflection_hysteresis(WalkRig &r) {
    r.push(0, 0.5);
    r.tick();
    REQUIRE(!r.moves().empty());
    CHECK(r.moves().back().cmd.arg2 == 0);
    r.run(200);
    r.push(0, 0.8); /* >= run_on */
    r.run(150);
    CHECK(r.moves().back().cmd.arg2 == 1);
    CHECK(r.issues.back().why == wk::Why::Run);
    r.push(0, 0.7); /* between run_off and run_on: still running */
    r.run(300);
    CHECK(r.moves().back().cmd.arg2 ==
          int32_t(FGP_MOVE_RUN | FGP_MOVE_RUN_REPEAT)); /* a re-issue */
    r.push(0, 0.6);                                     /* below run_off */
    r.run(200);
    CHECK(r.moves().back().cmd.arg2 == 0);
}

std::string state_json(fgp_ctx *ctx) {
    char *json = nullptr;
    REQUIRE(fgp_debug_state_json(ctx, &json) == FGP_OK);
    const std::string s(json);
    fgp_free(json);
    return s;
}
} // namespace

namespace {
/* the raw push that rescales to deflection `d` through the left stick's deadzones */
double raw_for(WalkRig &r, double d) {
    const double dz = fgp::tunables::get(*r.ctx, "stick.l.deadzone", 0.0);
    const double outer = fgp::tunables::get(*r.ctx, "stick.l.outer_deadzone", 1.0);
    return dz + d * (outer - dz);
}
} // namespace

TEST_CASE("walk: run source game_pref uses the game's preference, deflection ignores it") {
    SUBCASE("(a) deflection ignores the preference") {
        WalkRig r;
        r.w.pref_running = 1;
        r.push(0, 0.5);
        r.run(300);
        REQUIRE(!r.moves().empty());
        for (const auto &p : r.moves())
            CHECK(p.cmd.arg2 == 0);
        const std::string s = state_json(r.ctx);
        CHECK(s.find("\"run_source\":\"deflection\"") != std::string::npos);
        CHECK(s.find("\"pref_running\":-1") != std::string::npos);
    }
    SUBCASE("(b) game_pref with the preference on: a light push walks, a fuller one runs") {
        /* F3: the band moves to walk.pref_run_on/off (0.35 / 0.25), Shift inverted */
        WalkRig r;
        r.set("walk.run_source", 1);
        r.w.pref_running = 1;
        const double on = fgp::tunables::get(*r.ctx, "walk.pref_run_on", -1);
        const double off = fgp::tunables::get(*r.ctx, "walk.pref_run_off", -1);
        REQUIRE(on == doctest::Approx(0.35));
        REQUIRE(off == doctest::Approx(0.25));
        r.push(0, raw_for(r, 0.2)); /* light: below pref_run_off */
        r.tick();
        REQUIRE(!r.moves().empty());
        CHECK(r.moves().back().cmd.arg2 == 0);
        REQUIRE(!r.issues.empty());
        CHECK_FALSE(r.issues.back().run);
        std::string s = state_json(r.ctx);
        CHECK(s.find("\"run_source\":\"game_pref\"") != std::string::npos);
        CHECK(s.find("\"pref_running\":1") != std::string::npos);
        CHECK(s.find("\"run_on\":0.35") != std::string::npos);
        CHECK(s.find("\"run_off\":0.25") != std::string::npos);
        r.run(200);
        r.push(0, raw_for(r, 0.3)); /* between off and on, from walking: still walks */
        r.run(300);
        CHECK(r.moves().back().cmd.arg2 == 0);
        /* each change lands within one hex wait (walk.reissue_hex_wait_ms) */
        r.push(0, raw_for(r, 0.5)); /* >= pref_run_on, well below walk.run_on (0.75) */
        size_t before = r.issues.size();
        r.run(800);
        CHECK((r.moves().back().cmd.arg2 & FGP_MOVE_RUN) != 0);
        bool run_why = false;
        for (size_t i = before; i < r.issues.size(); ++i)
            run_why = run_why || (r.issues[i].why == wk::Why::Run && r.issues[i].run);
        CHECK(run_why);
        r.push(0, raw_for(r, 0.3)); /* between off and on, from running: still runs */
        r.run(800);
        CHECK((r.moves().back().cmd.arg2 & FGP_MOVE_RUN) != 0);
        r.push(0, raw_for(r, 0.2)); /* below pref_run_off: walks again */
        r.run(800);
        CHECK(r.moves().back().cmd.arg2 == 0);
        r.push(0, 1.0); /* full push runs */
        r.run(800);
        CHECK((r.moves().back().cmd.arg2 & FGP_MOVE_RUN) != 0);
        CHECK(r.m().stuck == 0);
    }
    SUBCASE("(b2) game_pref, preference on, pref band 0/0: always runs (the T2.2 behaviour)") {
        WalkRig r;
        r.set("walk.run_source", 1);
        r.set("walk.pref_run_off", 0);
        r.set("walk.pref_run_on", 0);
        r.w.pref_running = 1;
        r.push(0, raw_for(r, 0.1));
        r.run(300);
        REQUIRE(!r.moves().empty());
        for (const auto &p : r.moves())
            CHECK((p.cmd.arg2 & FGP_MOVE_RUN) != 0); /* plus FGP_MOVE_RUN_REPEAT on re-issues */
    }
    SUBCASE("(b3) game_pref, preference on: walk.always_run still wins") {
        WalkRig r;
        r.set("walk.run_source", 1);
        r.set("walk.always_run", 1);
        r.w.pref_running = 1;
        r.push(0, raw_for(r, 0.1));
        r.tick();
        REQUIRE(!r.moves().empty());
        CHECK(r.moves().back().cmd.arg2 == 1);
    }
    SUBCASE("(b4) the pref band leaves deflection mode alone") {
        WalkRig r;
        r.w.pref_running = 1;
        r.set("walk.pref_run_on", 0.1);
        r.set("walk.pref_run_off", 0.05);
        check_deflection_hysteresis(r);
        CHECK(state_json(r.ctx).find("\"run_on\":0.75") != std::string::npos);
    }
    SUBCASE("(c) game_pref with the preference off: deflection hysteresis") {
        WalkRig r;
        r.set("walk.run_source", 1);
        r.w.pref_running = 0;
        check_deflection_hysteresis(r);
        CHECK(state_json(r.ctx).find("\"pref_running\":0") != std::string::npos);
    }
    SUBCASE("(d) game_pref with no answer (old adapter): deflection hysteresis") {
        WalkRig r;
        r.set("walk.run_source", 1);
        r.w.pref_running = -1;
        check_deflection_hysteresis(r);
        CHECK(state_json(r.ctx).find("\"pref_running\":-1") != std::string::npos);
    }
    SUBCASE("(e) game_pref with the preference on never runs while the host forbids it") {
        WalkRig r;
        r.set("walk.run_source", 1);
        r.w.pref_running = 1;
        r.w.can_run = false;
        r.w.sneaking = true;
        r.push(0, 1.0);
        r.run(1000);
        REQUIRE(!r.moves().empty());
        for (const auto &p : r.moves())
            CHECK(p.cmd.arg2 == 0);
    }
    SUBCASE("(f) the preference turning on mid-walk re-issues once as a run") {
        WalkRig r;
        r.set("walk.run_source", 1);
        r.w.pref_running = 0;
        r.push(0, 0.5);
        r.tick();
        r.run(200); /* as the hysteresis case: a full path ahead, so the change is not merged
                     * into a "remaining" re-issue (which also carries walk/run) */
        REQUIRE(!r.moves().empty());
        CHECK(r.moves().back().cmd.arg2 == 0);
        const size_t before = r.issues.size();
        r.w.pref_running = 1;
        r.run(1000);
        int runs = 0;
        for (size_t i = before; i < r.issues.size(); ++i)
            runs += r.issues[i].why == wk::Why::Run;
        std::string whys;
        for (size_t i = before; i < r.issues.size(); ++i)
            whys += std::string(wk::why_name(r.issues[i].why)) + (r.issues[i].run ? "R " : "W ");
        CAPTURE(whys);
        CHECK(runs == 1);
        REQUIRE(r.issues.size() > before);
        CHECK(r.issues[before].why == wk::Why::Run); /* the next issue sends it */
        CHECK(r.issues[before].run);
        CHECK((r.moves().back().cmd.arg2 & FGP_MOVE_RUN) != 0);
    }
}

TEST_CASE("walk: release stops at the next hex, once") {
    WalkRig r;
    r.push(0, 1.0);
    r.run(700);
    REQUIRE(r.w.moving);
    const int32_t at = r.w.player;
    r.clear();
    r.stick(0, 0);
    r.tick();
    CHECK(r.stops_performed() == 1);
    CHECK(r.moves().empty());
    r.run(1500);
    CHECK(!r.w.moving);
    CHECK(r.stops_performed() == 1);
    CHECK(r.moves().empty());
    CHECK(r.w.distance(at, r.w.player) <= 1);
    CHECK(wk::phase(*r.ctx) == wk::Phase::Idle);
    REQUIRE(r.m().overshoots.size() == 1);
    CHECK(r.m().overshoots[0] <= 1);
    REQUIRE(r.stops.size() == 2); /* "stop" when sent, then "settled" */
    CHECK(r.stops[1].settled);
    CHECK(r.stops[1].final_tile == r.w.player);
    CHECK(r.stops[1].cause == wk::StopCause::Release);

    /* twenty releases at random-ish moments: overshoot <= 1 each, no stuck state */
    for (int i = 0; i < 20; ++i) {
        r.push(i * 47 % 360, i % 2 ? 1.0 : 0.5);
        r.run(300 + 37 * (i % 5));
        r.stick(0, 0);
        r.run(800);
    }
    CHECK(r.m().overshoots.size() == 21);
    for (int32_t o : r.m().overshoots)
        CHECK(o <= 1);
    CHECK(r.m().stuck == 0);
    CHECK(r.m().stuck_after_release == 0);
    CHECK(r.m().bounds_violations == 0);
}

TEST_CASE("walk: a screen or combat stops the walk; the stick must return to neutral") {
    WalkRig r;
    r.push(0, 1.0);
    r.run(300);
    REQUIRE(r.w.moving);
    r.clear();
    r.w.screen_tag = "inventory";
    r.run(100);
    CHECK(r.stops_performed() == 1);
    REQUIRE(!r.stops.empty());
    CHECK(r.stops.front().cause != wk::StopCause::Release);
    r.run(600);
    CHECK(!r.w.moving);
    r.w.screen_tag.clear();
    r.run(500); /* still deflected: nothing */
    CHECK(r.moves().empty());
    r.stick(0, 0);
    r.tick();
    r.push(0, 1.0);
    r.tick();
    CHECK(r.moves().size() == 1);

    /* combat: the left stick becomes the destination stick */
    r.run(300);
    r.clear();
    uint64_t bit = 0;
    REQUIRE(fgp::condition_bit(*r.ctx, "combat", &bit));
    r.w.state.conditions |= bit;
    r.run(500);
    CHECK(r.stops_performed() == 1);
    CHECK(r.moves().empty());
}

TEST_CASE("walk: hold A takes the left stick for the wheel; walking resumes after neutral") {
    WalkRig r;
    r.push(0, 1.0);
    r.run(300);
    REQUIRE(r.w.moving);
    r.clear();
    r.pad.buttons |= 1u << FGP_BTN_SOUTH;
    r.run(200); /* before the hold threshold: still walking */
    CHECK(r.stops_performed() == 0);
    r.run(200); /* the wheel opened */
    CHECK(r.stops_performed() == 1);
    const size_t n = r.moves().size();
    r.run(400);
    CHECK(r.moves().size() == n);
    r.pad.buttons &= ~(1u << FGP_BTN_SOUTH); /* release while deflected: gated */
    r.run(400);
    CHECK(r.moves().size() == n);
    CHECK(wk::phase(*r.ctx) == wk::Phase::Idle);
    r.stick(0, 0);
    r.tick();
    r.push(180, 1.0);
    r.tick();
    CHECK(r.moves().size() == n + 1);
}

TEST_CASE("walk: blocked retries when the way clears; refused moves count as stuck") {
    WalkRig r;
    r.set("walk.slide_deg", 0);
    r.set("walk.blocked_retry_ms", 250);
    /* a closed wall right in front (a door shut, a crowd) */
    std::vector<int32_t> wall;
    for (int32_t row = 0; row < 40; ++row)
        wall.push_back(r.w.tile(31 - row / 2, row));
    for (int32_t t : wall)
        r.w.set_wall(t);
    REQUIRE(r.w.is_wall(r.w.tile(21, 20)));
    r.push(0, 0.5);
    r.run(100);
    CHECK(wk::phase(*r.ctx) == wk::Phase::Blocked);
    CHECK(r.moves().empty());
    for (int32_t t : wall) /* it opened */
        r.w.set_wall(t, false);
    r.run(300);
    CHECK(r.moves().size() == 1);
    CHECK(r.issues.back().why == wk::Why::Retry);

    WalkRig s;
    s.w.move_result_override = 0;
    s.push(0, 0.5);
    s.run(1500);
    CHECK(s.m().refused >= 2);
    CHECK(s.m().accepted == 0);
    CHECK(s.m().stuck == 1);
    CHECK(s.w.player == s.w.tile(20, 20));
}

TEST_CASE("walk: measurement hooks: frames, bounds violations, latency, map change") {
    WalkRig r;
    r.push(0, 0.5);
    r.run(1000);
    REQUIRE(!r.frames.empty());
    CHECK(r.m().frames == r.frames.size());
    CHECK(r.m().bounds_violations == 0);
    CHECK(r.m().hexes_entered == r.w.entered.size());
    REQUIRE(!r.m().latency_ms.empty());
    CHECK(r.m().latency_ms[0] <= 64);
    /* camera-free position: panning the camera does not move wx/wy */
    const wk::FrameRecord before = r.frames.back();
    r.stick(0, 0);
    r.run(1000);
    r.w.cam_x += 64;
    r.push(90, 0.5);
    r.tick();
    const wk::FrameRecord pan = r.frames.back();
    CHECK(pan.anchor_tile == before.anchor_tile);
    int32_t ax = 0, ay = 0;
    r.w.centre(pan.anchor_tile, &ax, &ay);
    CHECK(pan.wx == pan.x - ax);
    CHECK(pan.wy == pan.y - ay);

    /* the player's tile out of bounds is a violation */
    r.w.set_bounds(0, 0, 5, 5);
    r.run(100);
    CHECK(r.m().bounds_violations > 0);
    CHECK(r.m().last_violation_tile >= 0);

    /* a map change while walking counts (an unintended exit if the route did not mean it) */
    r.w.set_bounds(0, 0, 39, 39);
    r.push(0, 1.0);
    r.run(200);
    r.w.state.map_generation++;
    r.run(50);
    CHECK(r.m().map_changes == 1);

    /* state JSON carries the hooks */
    char *json = nullptr;
    REQUIRE(fgp_debug_state_json(r.ctx, &json) == FGP_OK);
    const std::string s(json);
    fgp_free(json);
    CHECK(s.find("\"walk\"") != std::string::npos);
    CHECK(s.find("\"bounds_violations\"") != std::string::npos);
    CHECK(s.find("\"overshoot\"") != std::string::npos);
}

TEST_CASE("walk: tapping A while walking hands the movement over; no stop, no re-issue") {
    WalkRig r;
    r.push(0, 1.0);
    r.run(300);
    REQUIRE(r.w.moving);
    r.clear();
    r.pad.buttons |= 1u << FGP_BTN_SOUTH;
    r.tick();
    r.pad.buttons &= ~(1u << FGP_BTN_SOUTH);
    r.tick(); /* the tap: world.interact */
    r.run(600);
    CHECK(r.stops_performed() == 0);
    CHECK(r.moves().empty());
    CHECK(r.m().handovers == 1);
    CHECK(wk::phase(*r.ctx) == wk::Phase::Idle);
    r.stick(0, 0);
    r.tick();
    r.push(180, 1.0);
    r.tick();
    CHECK(r.moves().size() == 1);
}

/* ------------------------------------------------- run requests and FGP_MOVE_RUN_REPEAT (F2) */

TEST_CASE("walk: FGP_MOVE_RUN_REPEAT marks the run re-issues of one run engagement only") {
    WalkRig r;
    auto runs_since = [&](size_t from, int *first_repeat, int *repeats, int *walks) {
        const auto mv = r.moves();
        *first_repeat = -1;
        *repeats = 0;
        *walks = 0;
        for (size_t i = from; i < mv.size(); ++i) {
            const int32_t a = mv[i].cmd.arg2;
            if ((a & FGP_MOVE_RUN) == 0) {
                CHECK((a & FGP_MOVE_RUN_REPEAT) == 0); /* never on a walk */
                ++*walks;
                continue;
            }
            if (*first_repeat < 0)
                *first_repeat = (a & FGP_MOVE_RUN_REPEAT) != 0;
            *repeats += (a & FGP_MOVE_RUN_REPEAT) != 0;
        }
        return int(mv.size() - from);
    };
    int first = 0, rep = 0, walks = 0;

    /* a full push: the first run is a new run click, its re-issues repeat it */
    r.push(0, 1.0);
    r.run(1500);
    const int n1 = runs_since(0, &first, &rep, &walks);
    REQUIRE(n1 > 2);
    CHECK(first == 0);
    CHECK(walks == 0);
    CHECK(rep == n1 - 1);
    CHECK(r.m().restarts > 0);

    /* down to a walk, then a full push again: a new run engagement */
    size_t from = r.moves().size();
    r.push(0, 0.5);
    r.run(600);
    REQUIRE(r.moves().size() > from);
    CHECK((r.moves()[from].cmd.arg2 & FGP_MOVE_RUN) == 0);
    from = r.moves().size();
    r.push(0, 1.0);
    r.run(1200);
    const int n2 = runs_since(from, &first, &rep, &walks);
    REQUIRE(n2 > 1);
    CHECK(first == 0);
    CHECK(rep == n2 - 1);

    /* released, then pushed again: a new run engagement */
    r.stick(0, 0);
    r.run(1500);
    from = r.moves().size();
    r.push(180, 1.0);
    r.run(1200);
    const int n3 = runs_since(from, &first, &rep, &walks);
    REQUIRE(n3 > 1);
    CHECK(first == 0);
    CHECK(rep == n3 - 1);

    CHECK(r.m().runs_sent == uint64_t(n1 + n2 + n3));
    CHECK(r.m().run_repeats_sent == uint64_t(n1 + n2 + n3 - 3));
}

/* ---------------------------------------------------------------- walk.seamless (T3.1) */

namespace {
/* a walk east that re-issues on the remaining-path rule, a run change and a turn */
void seamless_route(WalkRig &r) {
    r.push(0, 0.5);
    r.run(1500);
    r.push(0, 1.0);
    r.run(1000);
    r.push(60, 1.0);
    r.run(1500);
    r.stick(0, 0);
    r.run(1500);
}
int count_bits(const std::vector<fgp_test::PerformRecord> &mv, int32_t bit) {
    int n = 0;
    for (const auto &p : mv)
        n += (p.cmd.arg2 & bit) != 0;
    return n;
}
} // namespace

TEST_CASE("walk: walk.seamless defaults to on (F2)") {
    WalkRig r(true);
    double v = 0;
    REQUIRE(fgp_tunable_get(r.ctx, "walk.seamless", &v) == FGP_OK);
    CHECK(v == 1);
    seamless_route(r);
    CHECK(r.m().restarts > 0);
    CHECK(r.m().seamless_sent == r.m().restarts);
}

TEST_CASE("walk: seamless off sends the plain MOVE_TO_TILE (no FGP_MOVE_SEAMLESS)") {
    for (const bool host : {false, true}) {
        CAPTURE(host);
        WalkRig r(host);
        r.set("walk.seamless", 0);
        seamless_route(r);
        const auto mv = r.moves();
        REQUIRE(mv.size() > 3);
        CHECK(r.m().restarts > 0);
        bool ran = false;
        for (const auto &p : mv) {
            CHECK((p.cmd.arg2 & ~int32_t(FGP_MOVE_RUN | FGP_MOVE_RUN_REPEAT)) == 0);
            ran = ran || (p.cmd.arg2 & FGP_MOVE_RUN) != 0;
        }
        CHECK(ran);
        CHECK(r.m().seamless_sent == 0);
        CHECK(r.w.seamless_replaced == 0);
    }
}

TEST_CASE("walk: walk.seamless sets FGP_MOVE_SEAMLESS only on a re-issue over a running move, "
          "and only with host support") {
    SUBCASE("no host support: no bit, one log line") {
        WalkRig r(false);
        r.set("walk.seamless", 1);
        seamless_route(r);
        const auto mv = r.moves();
        REQUIRE(mv.size() > 3);
        CHECK(r.m().restarts > 0);
        CHECK(count_bits(mv, FGP_MOVE_SEAMLESS) == 0);
        CHECK(r.m().seamless_sent == 0);
        int lines = 0;
        for (const auto &l : r.w.logs)
            lines += l.second.find("move.seamless") != std::string::npos;
        CHECK(lines == 1);
    }
    SUBCASE("host support: the first move of a walk has no bit, every re-issue has it") {
        WalkRig r(true);
        r.set("walk.seamless", 1);
        seamless_route(r);
        const auto mv = r.moves();
        REQUIRE(mv.size() > 3);
        CHECK((mv[0].cmd.arg2 & FGP_MOVE_SEAMLESS) == 0);
        CHECK(r.m().restarts > 0);
        CHECK(uint64_t(count_bits(mv, FGP_MOVE_SEAMLESS)) == r.m().restarts);
        CHECK(r.m().seamless_sent == r.m().restarts);
        CHECK(r.w.seamless_replaced == int(r.m().restarts));
        /* the run bit is still the walk's own decision */
        CHECK(count_bits(mv, FGP_MOVE_RUN) > 0);
        CHECK(count_bits(mv, FGP_MOVE_RUN) < int(mv.size()));
        /* a new walk from rest starts without the bit again */
        const size_t before = mv.size();
        r.push(180, 0.5);
        r.tick();
        const auto mv2 = r.moves();
        REQUIRE(mv2.size() > before);
        CHECK((mv2[before].cmd.arg2 & FGP_MOVE_SEAMLESS) == 0);
        int lines = 0;
        for (const auto &l : r.w.logs)
            lines += l.second.find("move.seamless") != std::string::npos;
        CHECK(lines == 0);
    }
}
