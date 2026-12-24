/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Combat destination hex (M02): twelve-direction mapping in both sector modes, alternation, the
 * reach fence (AP, unreachable, skip-over), repeat, commit with A, and the clear rules, on the
 * HexWorld fake in combat. Mechanics only. */

#include "doctest.h"

#include "bind_rig.h"
#include "core/ctx_internal.h"
#include "fake_host/hex_world.h"
#include "fallout_gamepad/fallout_gamepad.h"
#include "world/dest.h"
#include "world/hexgrid.h"
#include "world/lattice.h"

#include <cmath>
#include <string>
#include <vector>

using fgp_test::HexWorld;
namespace hg = fgp::world::hexgrid;
namespace dst = fgp::world::dest;

namespace {

constexpr double kPi = 3.14159265358979323846;

fgp::world::Lattice lattice() {
    fgp::world::Lattice lat;
    std::string err;
    REQUIRE(fgp::world::load_lattice("fo2", &lat, &err));
    return lat;
}

std::string dir_name(const fgp::world::Lattice &lat, int d) {
    return d >= 0 ? lat.directions[size_t(d)].name : std::string("-");
}

std::string map_screen(const fgp::world::Lattice &lat, double deg) {
    return dir_name(lat, hg::direction_for(lat, hg::Sectors::Screen, deg));
}

std::string map_even(const fgp::world::Lattice &lat, double deg) {
    return dir_name(lat, hg::direction_for(lat, hg::Sectors::Even, deg));
}

/* axial helpers for HexWorld: E = (+1, 0), NE = (+1, -1), NW = (0, -1), W = (-1, 0),
 * SW = (-1, +1), SE = (0, +1) */
struct DestRig {
    HexWorld w{40, 40};
    fgp_ctx *ctx = nullptr;
    fgp_device_state pad{};
    uint64_t t_ms = 0;
    std::vector<std::string> events;
    uint64_t combat_bit = 0, turn_bit = 0;

    DestRig() {
        w.place(w.tile(20, 20));
        w.combat_ap = true;
        w.state.ap = 10;
        w.state.ap_max = 10;
        const char *acts[] = {"swap_hands",    "attack_mode",     "sneak",     "reload",
                              "combat_button", "use_active_item", "inventory", "options"};
        int id = 100;
        for (const char *a : acts)
            w.actions[a] = id++;
        fgp_host h = w.host();
        fgp_init init;
        fgp_init_defaults(&init);
        init.profile = "fo2";
        ctx = fgp_create(&h, &init);
        REQUIRE(ctx);
        int bit = 0;
        for (const std::string &n : bindtest::condition_names()) {
            REQUIRE(fgp_register_condition(ctx, n.c_str(), uint64_t(1) << bit) == FGP_OK);
            if (n == "combat")
                combat_bit = uint64_t(1) << bit;
            if (n == "player_turn")
                turn_bit = uint64_t(1) << bit;
            ++bit;
        }
        fgp_set_event_sink(
            ctx, [](void *u, const char *j) { static_cast<DestRig *>(u)->events.push_back(j); },
            this);
        pad.struct_size = sizeof pad;
        pad.connected = 1;
        set_turn(true);
        run(100);
    }
    ~DestRig() { fgp_destroy(ctx); }

    void set_turn(bool mine) { w.state.conditions = combat_bit | (mine ? turn_bit : 0); }
    void tick(uint64_t step = 16) {
        t_ms += step;
        w.now_ms = double(t_ms);
        fgp_feed_device(ctx, 0, &pad);
        fgp_tick(ctx, t_ms * 1000);
        fgp_safe_point(ctx, FGP_PHASE_COMBAT_TURN);
        w.advance(double(step));
    }
    void run(uint64_t ms) {
        const uint64_t end = t_ms + ms;
        while (t_ms < end)
            tick(end - t_ms < 16 ? end - t_ms : 16);
    }
    void push(double deg, double d = 1.0) {
        pad.axes[FGP_AXIS_LX] = float(d * std::cos(deg * kPi / 180));
        pad.axes[FGP_AXIS_LY] = float(-d * std::sin(deg * kPi / 180));
    }
    void centre() { pad.axes[FGP_AXIS_LX] = pad.axes[FGP_AXIS_LY] = 0; }
    /* one short push: a single step */
    void nudge(double deg) {
        push(deg);
        run(48);
        centre();
        run(48);
    }
    void tap(int button) {
        pad.buttons |= 1u << button;
        run(64);
        pad.buttons &= ~(1u << button);
        run(64);
    }
    void tap_lt() {
        pad.axes[FGP_AXIS_LT] = 1;
        run(64);
        pad.axes[FGP_AXIS_LT] = 0;
        run(64);
    }
    void set(const char *key, double v) { REQUIRE(fgp_tunable_set(ctx, key, v) == FGP_OK); }
    dst::Info info() { return dst::info(*ctx); }
    int32_t at(int32_t dq, int32_t dr) const { return w.tile(20 + dq, 20 + dr); }
    int count(const char *needle) const {
        int n = 0;
        for (const std::string &e : events)
            n += e.find(needle) != std::string::npos;
        return n;
    }
    std::vector<fgp_test::PerformRecord> moves() const {
        std::vector<fgp_test::PerformRecord> v;
        for (const auto &p : w.performs)
            if (p.cmd.type == FGP_CMD_MOVE_TO_TILE)
                v.push_back(p);
        return v;
    }
};

} // namespace

TEST_CASE("hexgrid: screen sectors pick the nearest true lattice direction") {
    const auto lat = lattice();
    REQUIRE(lat.directions.size() == 12);
    CHECK(map_screen(lat, 0) == "e");
    CHECK(map_screen(lat, 6) == "e");
    CHECK(map_screen(lat, 9) == "ene"); /* ene is at 14 */
    CHECK(map_screen(lat, 30) == "ne"); /* ne is at 37 */
    CHECK(map_screen(lat, 60) == "ne");
    CHECK(map_screen(lat, 65) == "n"); /* N owns a wide sector: 63.4 .. 116.6 */
    CHECK(map_screen(lat, 115) == "n");
    CHECK(map_screen(lat, 120) == "nw");
    CHECK(map_screen(lat, 160) == "wnw");
    CHECK(map_screen(lat, 180) == "w");
    CHECK(map_screen(lat, -180) == "w");
    CHECK(map_screen(lat, -160) == "wsw");
    CHECK(map_screen(lat, -140) == "sw");
    CHECK(map_screen(lat, -90) == "s");
    CHECK(map_screen(lat, -40) == "se");
    CHECK(map_screen(lat, -14) == "ese");
}

TEST_CASE("hexgrid: even sectors are twelve 30 degree slices in lattice order") {
    const auto lat = lattice();
    const char *order[] = {"e", "ene", "ne", "n", "nw", "wnw", "w", "wsw", "sw", "s", "se", "ese"};
    for (int i = 0; i < 12; ++i) {
        CAPTURE(i);
        CHECK(map_even(lat, 30.0 * i) == order[i]);
        CHECK(map_even(lat, 30.0 * i + 14) == order[i]);
        CHECK(map_even(lat, 30.0 * i - 14) == order[i]);
    }
    /* where the two modes differ: 30 deg is ne on screen (37) but ene in even slices */
    CHECK(map_screen(lat, 30) == "ne");
    CHECK(map_even(lat, 30) == "ene");
}

TEST_CASE("hexgrid: hysteresis keeps the current direction near a border") {
    const auto lat = lattice();
    const int ne = hg::direction_for(lat, hg::Sectors::Screen, 37);
    const int n = hg::direction_for(lat, hg::Sectors::Screen, 90);
    /* 64 deg: n is nearer (26 vs 27) by 1 */
    CHECK(hg::direction_for(lat, hg::Sectors::Screen, 64, ne, 4) == ne);
    CHECK(hg::direction_for(lat, hg::Sectors::Screen, 64, ne, 0) == n);
    CHECK(hg::direction_for(lat, hg::Sectors::Screen, 75, ne, 4) == n);
}

TEST_CASE("hexgrid: a between direction alternates, starting on the side of the stick") {
    const auto lat = lattice();
    const int nd = hg::direction_for(lat, hg::Sectors::Screen, 90);
    hg::Stepper st;
    st.start(lat, nd, 91); /* left of straight up: NW first */
    auto a = st.next(lat), b = st.next(lat), c = st.next(lat);
    CHECK(a.dx == -16);
    CHECK(a.dy == -12);
    CHECK(b.dx == 16);
    CHECK(b.dy == -12);
    CHECK(c.dx == -16);
    st.start(lat, nd, 89); /* right of straight up: NE first */
    CHECK(st.next(lat).dx == 16);
    CHECK(st.next(lat).dx == -16);
    /* a neighbour direction never alternates */
    const int e = hg::direction_for(lat, hg::Sectors::Screen, 0);
    st.start(lat, e, 3);
    for (int i = 0; i < 4; ++i) {
        const auto s = st.next(lat);
        CHECK(s.dx == 32);
        CHECK(s.dy == 0);
    }
}

TEST_CASE("dest: three pushes east step three hexes; A walks there and spends the shown AP") {
    DestRig r;
    CHECK_FALSE(r.info().shown);
    r.nudge(0);
    CHECK(r.info().shown);
    CHECK(r.info().tile == r.at(1, 0));
    r.nudge(0);
    r.nudge(0);
    const dst::Info d = r.info();
    CHECK(d.tile == r.at(3, 0));
    CHECK(d.ap_cost == 3);
    CHECK(d.cursor);
    /* the engine cursor shown in move mode; the pointer placed on the hex centre */
    REQUIRE_FALSE(r.w.cursor_calls.empty());
    CHECK(r.w.cursor_calls.back().visible);
    CHECK(r.w.cursor_calls.back().mode == FGP_CURSOR_MOVE);
    int32_t cx, cy;
    r.w.centre(d.tile, &cx, &cy);
    fgp_pointer ptr{};
    ptr.struct_size = sizeof ptr;
    fgp_get_pointer(r.ctx, &ptr);
    CHECK(ptr.owned);
    CHECK(ptr.x == cx);
    CHECK(ptr.y == cy);
    /* hud tag */
    char *json = nullptr;
    REQUIRE(fgp_debug_state_json(r.ctx, &json) == FGP_OK);
    CHECK(std::string(json).find("Walk 3 AP") != std::string::npos);
    fgp_free(json);

    const int32_t ap0 = r.w.state.ap;
    r.tap(FGP_BTN_SOUTH);
    const auto mv = r.moves();
    REQUIRE(mv.size() == 1);
    CHECK(mv[0].cmd.arg == r.at(3, 0));
    CHECK(mv[0].cmd.phases == FGP_PHASE_COMBAT_TURN);
    CHECK(ap0 - r.w.state.ap == d.ap_cost);
    CHECK_FALSE(r.info().shown); /* the walk clears it */
    CHECK(r.count("\"what\":\"walk\"") == 1);
    /* A acted on no focus (no INTERACT) */
    for (const auto &p : r.w.performs)
        CHECK(p.cmd.type != FGP_CMD_INTERACT);
    r.run(2000);
    CHECK(r.w.player == r.at(3, 0));
}

TEST_CASE("dest: run source game_pref sends run with the preference on") {
    struct Case {
        int source;
        int32_t pref;
        bool can_run;
        int32_t arg2;
    };
    const Case cases[] = {
        {0, 1, true, 0},  /* deflection: the preference is not asked */
        {1, 1, true, 1},  /* game_pref, on: runs, as a mouse click */
        {1, 0, true, 0},  /* game_pref, off */
        {1, -1, true, 0}, /* game_pref, no answer (old adapter) */
        {1, 1, false, 0}, /* the host forbids running (sneaking, crippled, overloaded) */
    };
    for (const Case &c : cases) {
        CAPTURE(c.source);
        CAPTURE(c.pref);
        CAPTURE(c.can_run);
        DestRig r;
        REQUIRE(fgp_tunable_set(r.ctx, "walk.run_source", c.source) == FGP_OK);
        r.w.pref_running = c.pref;
        r.w.can_run = c.can_run;
        r.nudge(0);
        r.nudge(0);
        r.nudge(0);
        const dst::Info d = r.info();
        REQUIRE(d.tile == r.at(3, 0));
        CHECK(d.ap_cost == 3);
        const int32_t ap0 = r.w.state.ap;
        r.tap(FGP_BTN_SOUTH);
        const auto mv = r.moves();
        REQUIRE(mv.size() == 1);
        CHECK(mv[0].cmd.arg == r.at(3, 0));
        CHECK(mv[0].cmd.arg2 == c.arg2);
        CHECK(ap0 - r.w.state.ap == d.ap_cost); /* the same AP walking or running */
    }
}

TEST_CASE("dest: the fence refuses a hex beyond the AP left, with a bump") {
    DestRig r;
    r.w.state.ap = 2;
    r.nudge(0);
    r.nudge(0);
    CHECK(r.info().tile == r.at(2, 0));
    r.nudge(0);
    CHECK(r.info().tile == r.at(2, 0)); /* refused: stays */
    CHECK(dst::measure(*r.ctx).refused == 1);
    CHECK(r.count("\"event\":\"bump\",\"module\":\"dest\"") == 1);
    CHECK(r.info().nudge_dx > 0); /* the tag nudges towards the refused step */
    r.run(400);
    CHECK(r.info().nudge_dx == 0);
}

TEST_CASE("dest: the fence refuses an unreachable hex and skips a one-hex obstacle") {
    DestRig r;
    SUBCASE("one wall: skipped over") {
        r.w.set_wall(r.at(1, 0));
        r.nudge(0);
        CHECK(r.info().tile == r.at(2, 0));
        CHECK(dst::measure(*r.ctx).skipped == 1);
        CHECK(r.info().ap_cost == 3); /* around the wall */
    }
    SUBCASE("two walls: refused with skip_hexes 1") {
        r.w.set_wall(r.at(1, 0));
        r.w.set_wall(r.at(2, 0));
        r.nudge(0);
        CHECK(r.info().shown);
        CHECK(r.info().tile == r.at(0, 0)); /* on the player, nothing passed */
        CHECK(dst::measure(*r.ctx).refused == 1);
    }
    SUBCASE("skip_hexes 0: one wall refuses") {
        r.set("dest.skip_hexes", 0);
        r.w.set_wall(r.at(1, 0));
        r.nudge(0);
        CHECK(r.info().tile == r.at(0, 0));
        CHECK(dst::measure(*r.ctx).refused == 1);
    }
    SUBCASE("an enclosed walkable hex (no path) is never chosen") {
        /* ring of walls around (3, 0): reachable from nowhere */
        const int32_t ring[6][2] = {{4, 0}, {4, -1}, {3, -1}, {2, 0}, {2, 1}, {3, 1}};
        for (const auto &c : ring)
            r.w.set_wall(r.at(c[0], c[1]));
        r.set("dest.skip_hexes", 3);
        r.nudge(0); /* (1, 0) */
        CHECK(r.info().tile == r.at(1, 0));
        r.nudge(0); /* (2,0) wall, (3,0) unreachable, (4,0) wall, (5,0) passes */
        CHECK(r.info().tile == r.at(5, 0));
        CHECK(dst::measure(*r.ctx).skipped == 3);
    }
}

TEST_CASE("dest: held, steps repeat after the delay, faster with more deflection") {
    DestRig r;
    r.w.state.ap = 40;
    r.set("dest.repeat_delay_ms", 350);
    r.set("dest.step_rate", 10);
    r.push(-90); /* south: alternates SE, SW */
    r.run(300);
    CHECK(dst::measure(*r.ctx).steps == 1);
    r.run(1000); /* 1300 ms: first repeat at 350, then every 100 ms */
    const uint64_t full = dst::measure(*r.ctx).steps;
    CHECK(full >= 9);
    CHECK(full <= 12);
    const int32_t t = r.info().tile;
    int32_t x0, y0, x1, y1; /* straight down on screen: x within half a hex of the start */
    r.w.centre(r.at(0, 0), &x0, &y0);
    r.w.centre(t, &x1, &y1);
    CHECK(std::abs(x1 - x0) <= 16);
    CHECK(y1 - y0 == 12 * int32_t(full));
    r.centre();
    r.run(100);

    DestRig h;
    h.w.state.ap = 40;
    h.set("dest.repeat_delay_ms", 350);
    h.set("dest.step_rate", 10);
    h.push(-90, 0.5);
    h.run(1300);
    const uint64_t half = dst::measure(*h.ctx).steps;
    CHECK(half < full);
    CHECK(half >= 4);
}

TEST_CASE("dest: the path-query budget caps the step rate") {
    DestRig r;
    r.w.state.ap = 40;
    r.set("dest.step_rate", 20);
    r.set("dest.repeat_delay_ms", 100);
    r.set("path.query_hz", 5);
    r.push(0);
    r.run(1050);
    /* one query per step at 5 Hz: the step at 0, then no sooner than every 200 ms */
    CHECK(dst::measure(*r.ctx).steps <= 6);
    CHECK(dst::measure(*r.ctx).path_queries <= 6);
}

TEST_CASE("dest: B, tap LT and the end of the turn clear it") {
    DestRig r;
    r.nudge(0);
    REQUIRE(r.info().shown);
    SUBCASE("B") {
        r.tap(FGP_BTN_EAST);
        CHECK_FALSE(r.info().shown);
        CHECK(r.count("\"why\":\"cancel\"") == 1);
        CHECK(r.moves().empty());
    }
    SUBCASE("tap LT") {
        r.tap_lt();
        CHECK_FALSE(r.info().shown);
        CHECK(r.count("\"why\":\"center\"") == 1);
    }
    SUBCASE("turn end") {
        r.set_turn(false);
        r.run(64);
        CHECK_FALSE(r.info().shown);
        CHECK(r.count("\"why\":\"turn_end\"") == 1);
        /* the engine cursor this module showed is hidden again */
        REQUIRE_FALSE(r.w.cursor_calls.empty());
        CHECK_FALSE(r.w.cursor_calls.back().visible);
        /* a new turn shows nothing until the stick is pushed */
        r.set_turn(true);
        r.run(100);
        CHECK_FALSE(r.info().shown);
        r.nudge(0);
        CHECK(r.info().shown);
    }
    SUBCASE("turn end reported by the host, with no tick out of the turn (B3)") {
        fgp_notify(r.ctx, FGP_N_PLAYER_TURN_END, 0, nullptr);
        fgp_notify(r.ctx, FGP_N_PLAYER_TURN_BEGIN, 0, nullptr);
        r.run(16);
        CHECK_FALSE(r.info().shown);
        CHECK(r.count("\"why\":\"turn_end\"") == 1);
        REQUIRE_FALSE(r.w.cursor_calls.empty());
        CHECK_FALSE(r.w.cursor_calls.back().visible);
        /* the new turn works as usual */
        r.run(100);
        r.nudge(0);
        CHECK(r.info().shown);
    }
    SUBCASE("a held stick does not bring it back until it passes neutral") {
        r.push(0);
        r.run(32);
        r.tap(FGP_BTN_EAST);
        r.run(500);
        CHECK_FALSE(r.info().shown);
        r.centre();
        r.run(32);
        r.nudge(0);
        CHECK(r.info().shown);
    }
}

TEST_CASE("dest: AP spent elsewhere lapses a destination it no longer covers") {
    DestRig r;
    r.nudge(0);
    r.nudge(0);
    r.nudge(0);
    REQUIRE(r.info().tile == r.at(3, 0));
    r.w.state.ap = 2; /* an attack spent AP */
    r.run(32);
    CHECK_FALSE(r.info().shown);
    CHECK(r.count("\"why\":\"lapsed\"") == 1);
}

TEST_CASE("dest: nothing outside the player's turn") {
    DestRig r;
    r.set_turn(false);
    r.run(64);
    r.nudge(0);
    CHECK_FALSE(r.info().shown);
    r.w.state.conditions = 0; /* exploration: the stick walks, no destination */
    r.run(64);
    r.push(0);
    r.run(200);
    CHECK_FALSE(r.info().shown);
}

TEST_CASE("dest: combat moves never carry FGP_MOVE_SEAMLESS") {
    DestRig r;
    r.w.seamless_supported = true;
    r.set("walk.seamless", 1);
    r.set("walk.always_run", 1);
    /* two destination walks, the second while the first is still under way */
    r.nudge(0);
    r.nudge(0);
    r.nudge(0);
    r.tap(FGP_BTN_SOUTH);
    r.run(100);
    r.nudge(180);
    r.tap(FGP_BTN_SOUTH);
    r.run(2000);
    const auto mv = r.moves();
    REQUIRE(mv.size() >= 1);
    for (const auto &p : mv) {
        CHECK((p.cmd.arg2 & FGP_MOVE_SEAMLESS) == 0);
        CHECK((p.cmd.arg2 & FGP_MOVE_RUN_REPEAT) == 0); /* each A is a new click (F2) */
        CHECK(p.cmd.phases == FGP_PHASE_COMBAT_TURN);
    }
    CHECK(r.w.seamless_replaced == 0);
}
