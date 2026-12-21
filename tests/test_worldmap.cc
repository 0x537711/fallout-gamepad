/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* World map (WM1, architecture §3.12, UX §4.16): steering, stop on release, settling, place
 * stepping with list sync, A travel / enter / stop, B. A small fake world map moves the party
 * one pixel per tick toward the destination the library sent, like the engine's walk. */

#include "doctest.h"

#include "bind_rig.h"
#include "fake_host/gnw_pointer.h"
#include "focus/runtime.h"
#include "world/worldmap.h"

#include <cmath>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

namespace wm = fgp::world::worldmap;
using bindtest::Rig;

namespace {

constexpr int32_t kWorldW = 1400, kWorldH = 1500;

struct Sim {
    Rig r;
    int32_t dest_x = 0, dest_y = 0;
    int travels = 0, stops = 0, enters = 0;
    std::vector<fgp_command> cmds;
    fgp_test::GnwPointer gnw{r.fh};
    std::function<void()> on_poll; /* the engine's list after a poll (scroll clicks) */

    explicit Sim(const std::vector<std::string> &docs = {}) : r(docs) {
        r.fh.keys["t"] = 't';
        r.set_conditions({"worldmap"});
        r.fh.has_worldmap = true;
        fgp_worldmap_info &w = r.fh.worldmap;
        w.active = 1;
        w.view_screen = {22, 21, 450, 443};
        w.view_origin_x = 300;
        w.view_origin_y = 300;
        w.world_w = kWorldW;
        w.world_h = kWorldH;
        w.party_x = 500;
        w.party_y = 500;
        add_place(1, "Arroyo", 500, 500, true);
        add_place(2, "Klamath", 700, 380, false);
        add_place(3, "Den", 760, 600, false);
        add_place(4, "Modoc", 900, 650, false);
        update_current();
    }
    void add_place(int32_t id, const char *name, int32_t x, int32_t y, bool visited) {
        fgp_map_point p;
        std::memset(&p, 0, sizeof p);
        p.id = id;
        p.x = x;
        p.y = y;
        std::snprintf(p.name, sizeof p.name, "%s", name);
        p.flags = visited ? uint32_t(FGP_MP_VISITED) : 0u;
        r.fh.map_points.push_back(p);
    }
    /* the engine's currentAreaId: on a place's circle while not travelling */
    void update_current() {
        fgp_worldmap_info &w = r.fh.worldmap;
        for (fgp_map_point &p : r.fh.map_points) {
            const bool on =
                !w.traveling && std::abs(p.x - w.party_x) <= 6 && std::abs(p.y - w.party_y) <= 6;
            p.flags = (p.flags & ~uint32_t(FGP_MP_CURRENT)) | (on ? uint32_t(FGP_MP_CURRENT) : 0u);
        }
    }
    /* one engine frame: the library tick, the WORLDMAP safe point, one walking step */
    void frame(uint64_t ms = 16) {
        r.tick(ms);
        gnw.poll(r.ctx);
        if (on_poll)
            on_poll();
        size_t before = r.fh.performs.size();
        fgp_safe_point(r.ctx, FGP_PHASE_WORLDMAP);
        fgp_worldmap_info &w = r.fh.worldmap;
        for (size_t i = before; i < r.fh.performs.size(); ++i) {
            const fgp_command &c = r.fh.performs[i].cmd;
            cmds.push_back(c);
            if (c.type == FGP_CMD_WORLDMAP_TRAVEL) {
                if (std::abs(c.arg - w.party_x) < wm::kEnterRadius &&
                    std::abs(c.arg2 - w.party_y) < wm::kEnterRadius) {
                    ++enters;
                } else {
                    ++travels;
                    dest_x = c.arg;
                    dest_y = c.arg2;
                    w.traveling = 1;
                }
            } else if (c.type == FGP_CMD_STOP_MOVE) {
                ++stops;
                w.traveling = 0;
            }
        }
        if (w.traveling) {
            const int dx = dest_x - w.party_x, dy = dest_y - w.party_y;
            const int ax = std::abs(dx), ay = std::abs(dy);
            if (ax >= ay && dx)
                w.party_x += dx > 0 ? 1 : -1;
            if (ay >= ax && dy)
                w.party_y += dy > 0 ? 1 : -1;
            if (w.party_x == dest_x && w.party_y == dest_y)
                w.traveling = 0;
        }
        update_current();
    }
    void run(uint64_t ms) {
        for (uint64_t t = 0; t < ms; t += 16)
            frame();
    }
    void stick(float x, float y) {
        r.pad.axes[FGP_AXIS_LX] = x;
        r.pad.axes[FGP_AXIS_LY] = y;
    }
    void press(int b) {
        r.down(b);
        frame();
        r.up(b);
        frame();
    }
    fgp_worldmap_info &w() { return r.fh.worldmap; }
    wm::Info info() { return wm::info(*r.ctx); }
    int count(int32_t type) const {
        int n = 0;
        for (const fgp_command &c : cmds)
            n += c.type == type;
        return n;
    }
};

} // namespace

TEST_CASE("worldmap: pure helpers (steer target clamp, place order, angle difference)") {
    bool clamped = true;
    wm::Point t = wm::steer_target({500, 500}, 0, -1, 120, kWorldW, kWorldH, &clamped);
    CHECK(t.x == doctest::Approx(500));
    CHECK(t.y == doctest::Approx(380));
    CHECK_FALSE(clamped);
    t = wm::steer_target({20, 500}, -0.5f, 0, 120, kWorldW, kWorldH, &clamped);
    CHECK(t.x == doctest::Approx(0));
    CHECK(clamped);
    t = wm::steer_target({1390, 1490}, 1, 1, 120, kWorldW, kWorldH, &clamped);
    CHECK(t.x == doctest::Approx(kWorldW - 1));
    CHECK(t.y == doctest::Approx(kWorldH - 1));

    std::vector<fgp_map_point> pts(3);
    std::memset(pts.data(), 0, sizeof(fgp_map_point) * pts.size());
    pts[0].id = 7, pts[0].x = 100, pts[0].y = 0;
    pts[1].id = 3, pts[1].x = 10, pts[1].y = 0;
    pts[2].id = 5, pts[2].x = 0, pts[2].y = 10;
    CHECK(wm::place_order(pts, {0, 0}) == std::vector<int32_t>{3, 5, 7}); /* tie by id */

    CHECK(wm::angle_diff_deg(0, std::acos(-1.0)) == doctest::Approx(180));
    CHECK(wm::angle_diff_deg(-3.1, 3.1) == doctest::Approx(4.766).epsilon(0.001));
}

TEST_CASE("worldmap: steer north 2 s, release stops the party and it stays put") {
    Sim s;
    s.frame();
    REQUIRE(s.info().active);
    s.stick(0, -1);
    s.run(2000);
    CHECK(s.info().engaged);
    CHECK(s.count(FGP_CMD_WORLDMAP_TRAVEL) >= 1);
    /* the first destination: straight north, steer_lookahead_px ahead */
    REQUIRE(!s.cmds.empty());
    CHECK(s.cmds.front().type == FGP_CMD_WORLDMAP_TRAVEL);
    CHECK(s.cmds.front().arg == 500);
    CHECK(s.cmds.front().arg2 == 500 - 120);
    CHECK(s.cmds.front().phases == FGP_PHASE_WORLDMAP);
    CHECK(s.w().party_x == 500);
    CHECK(s.w().party_y < 500 - 100); /* about a pixel a frame */
    const int32_t y_moving = s.w().party_y;
    CHECK(s.w().traveling);

    s.stick(0, 0);
    s.frame();
    CHECK_FALSE(s.info().engaged);
    CHECK(s.count(FGP_CMD_STOP_MOVE) == 1);
    CHECK_FALSE(s.w().traveling);
    const int32_t y_stop = s.w().party_y;
    CHECK(std::abs(y_stop - y_moving) <= 2);
    s.run(1000);
    CHECK(s.w().party_y == y_stop); /* stable for 1 s */
    CHECK(s.count(FGP_CMD_STOP_MOVE) == 1);
    CHECK(s.info().stuck == 0);
    CHECK(s.info().runaway == 0);
    CHECK(s.info().off_map == 0);
}

TEST_CASE("worldmap: a party at rest for long before steering is not stuck; a refusing host is") {
    Sim s;
    s.run(3000); /* at rest */
    s.stick(0, -1);
    s.run(500);
    CHECK(s.info().stuck == 0);
    s.stick(0, 0);
    s.run(200);
    /* a host that accepts but never moves the party: one stuck episode per steer */
    s.r.fh.perform_result = 1;
    s.stick(1, 0);
    for (int i = 0; i < 80; ++i) {
        s.frame();
        s.w().traveling = 0;
        s.w().party_x = 500;
    }
    CHECK(s.info().stuck == 1);
    s.stick(0, 0);
    s.frame();
}

TEST_CASE("worldmap: re-issue cadence (angle, remaining distance, minimum interval)") {
    Sim s;
    s.frame();
    s.stick(1, 0);
    s.run(100);
    const int after_start = s.count(FGP_CMD_WORLDMAP_TRAVEL);
    CHECK(after_start == 1);
    /* a small turn below steer_reissue_deg keeps the destination */
    s.stick(1, 0.1f);
    s.run(100);
    CHECK(s.count(FGP_CMD_WORLDMAP_TRAVEL) == 1);
    /* a turn to south-east re-issues, but not sooner than steer_min_issue_ms after the last */
    s.stick(1, 1);
    s.frame();
    CHECK(s.count(FGP_CMD_WORLDMAP_TRAVEL) == 2);
    const fgp_command last = s.cmds.back();
    CHECK(last.arg > s.w().party_x);
    CHECK(last.arg2 > s.w().party_y);
    s.stick(0, 1);
    s.frame();
    CHECK(s.count(FGP_CMD_WORLDMAP_TRAVEL) == 2); /* within steer_min_issue_ms */
    s.run(200);
    CHECK(s.count(FGP_CMD_WORLDMAP_TRAVEL) == 3);
    /* straight on: re-issued once less than half the look-ahead remains, so it never stops */
    s.run(3000);
    CHECK(s.w().traveling);
    CHECK(s.count(FGP_CMD_WORLDMAP_TRAVEL) >= 4);
    CHECK(s.info().stuck == 0);
}

TEST_CASE("worldmap: at the world edge the destination is clamped and never enters") {
    Sim s;
    s.w().party_x = 3;
    s.w().party_y = 700;
    s.frame();
    s.stick(-1, 0);
    s.run(1000);
    /* clamped to x = 0, within the click-on-party radius: nothing sent, no enter */
    CHECK(s.enters == 0);
    for (const fgp_command &c : s.cmds)
        CHECK(c.type != FGP_CMD_WORLDMAP_TRAVEL);
    CHECK(s.info().off_map == 0);
    CHECK(s.info().stuck == 0); /* clamped against the edge is not a stuck steer */
    s.stick(0, 0);
    s.frame();
}

TEST_CASE("worldmap: D-pad steps known places nearest first, frozen, and wraps") {
    Sim s;
    s.frame();
    s.press(FGP_BTN_DPAD_RIGHT);
    CHECK(s.info().chosen == 1); /* Arroyo: the party is on it */
    s.press(FGP_BTN_DPAD_RIGHT);
    CHECK(s.info().chosen == 2); /* Klamath, ~233 px */
    s.press(FGP_BTN_DPAD_RIGHT);
    CHECK(s.info().chosen == 3); /* Den, ~272 px */
    s.press(FGP_BTN_DPAD_RIGHT);
    CHECK(s.info().chosen == 4);
    s.press(FGP_BTN_DPAD_RIGHT);
    CHECK(s.info().chosen == 1); /* wraps */
    s.press(FGP_BTN_DPAD_LEFT);
    CHECK(s.info().chosen == 4);
    /* B clears; prev from nothing is the last */
    s.press(FGP_BTN_EAST);
    CHECK(s.info().chosen == -1);
    s.press(FGP_BTN_DPAD_LEFT);
    CHECK(s.info().chosen == 4);
    /* nothing was sent to the game while stepping */
    CHECK(s.cmds.empty());
}

TEST_CASE("worldmap: more places than the first enum buffer are all stepped (fo1in2 has 65)") {
    Sim s;
    /* 4 places from Sim plus 66 more, each farther than the last; the farthest is id 1065 */
    for (int i = 0; i < 66; ++i)
        s.add_place(1000 + i, "Far", 500 + 10 * (i + 1), 1000, false);
    s.update_current();
    s.frame();
    /* B-cleared choice: <- takes the last place in order, the farthest (index 69 > 64) */
    s.press(FGP_BTN_DPAD_LEFT);
    CHECK(s.info().chosen == 1065);
    s.press(FGP_BTN_DPAD_RIGHT);
    CHECK(s.info().chosen == 1); /* wraps to the nearest */
    s.press(FGP_BTN_DPAD_LEFT);
    CHECK(s.info().chosen == 1065);
    s.press(FGP_BTN_DPAD_LEFT);
    CHECK(s.info().chosen == 1064);
}

TEST_CASE("worldmap: A travels to the chosen place, A again stops, arrive then A enters") {
    Sim s;
    s.frame();
    s.press(FGP_BTN_DPAD_RIGHT);
    s.press(FGP_BTN_DPAD_RIGHT);
    REQUIRE(s.info().chosen == 2);
    s.press(FGP_BTN_SOUTH);
    REQUIRE(s.travels == 1);
    CHECK(s.dest_x == 700);
    CHECK(s.dest_y == 380);
    CHECK(s.info().travel_to == 2);

    SUBCASE("A while travelling to it stops") {
        s.run(300);
        s.press(FGP_BTN_SOUTH);
        CHECK(s.stops == 1);
        CHECK_FALSE(s.w().traveling);
        CHECK(s.info().chosen == 2); /* still chosen */
        s.press(FGP_BTN_SOUTH);      /* A again resumes */
        CHECK(s.travels == 2);
    }
    SUBCASE("B while travelling stops") {
        s.run(300);
        s.press(FGP_BTN_EAST);
        CHECK(s.stops == 1);
        CHECK(s.info().chosen == 2);
        s.press(FGP_BTN_EAST); /* B again clears */
        CHECK(s.info().chosen == -1);
    }
    SUBCASE("arrive: the place stays chosen and A enters") {
        s.run(5000);
        REQUIRE_FALSE(s.w().traveling);
        CHECK(s.w().party_x == 700);
        CHECK(s.w().party_y == 380);
        CHECK(s.info().chosen == 2);
        CHECK(s.info().travel_to == -1);
        s.press(FGP_BTN_SOUTH);
        CHECK(s.enters == 1);
        CHECK(s.travels == 1);
    }
}

TEST_CASE("worldmap: nothing chosen, on a place: A enters; elsewhere A does nothing") {
    Sim s;
    s.frame();
    s.press(FGP_BTN_SOUTH);
    CHECK(s.enters == 1);
    s.w().party_x = 600;
    s.w().party_y = 600;
    s.frame();
    s.press(FGP_BTN_SOUTH);
    CHECK(s.enters == 1);
    CHECK(s.travels == 0);
}

TEST_CASE("worldmap: steering clears the choice; stopping on a place settles onto it") {
    Sim s;
    s.frame();
    s.press(FGP_BTN_DPAD_RIGHT);
    s.press(FGP_BTN_DPAD_RIGHT);
    REQUIRE(s.info().chosen == 2);
    s.w().party_x = 690; /* just south-west of Klamath */
    s.w().party_y = 390;
    s.frame();
    s.stick(1, -1);
    s.frame();
    CHECK(s.info().chosen == -1);
    s.run(180); /* about 10 px north-east: onto Klamath's circle */
    s.stick(0, 0);
    s.run(100);
    CHECK_FALSE(s.w().traveling);
    CHECK(s.info().chosen == 2);
    s.press(FGP_BTN_SOUTH);
    CHECK(s.enters == 1);
}

TEST_CASE("worldmap: X presses the Town/World key; not active outside the world map") {
    Sim s;
    s.frame();
    s.press(FGP_BTN_WEST);
    CHECK(s.r.key_downs('t') == 1);

    s.w().active = 0; /* the town map is up in the same window */
    s.r.set_conditions({"townmap", "worldmap"});
    s.frame();
    CHECK_FALSE(s.info().active);
    s.stick(0, -1);
    s.run(300);
    CHECK(s.count(FGP_CMD_WORLDMAP_TRAVEL) == 0);
}

namespace {

/* A location list like the world-map panel: rows 2000+ whose item_key gives the place id. */
const char *kListScreen = R"({
  "context": "worldmap",
  "match": { "conditions": ["worldmap"], "has_element": [ { "code_up": 84 } ] },
  "entry": { "fixed": "towns" },
  "fallback_chain": ["towns", "townworld"],
  "nodes": {
    "towns": { "type": "list",
               "bind": { "element": { "code_up": { "from": 2000, "to": 2006 } } },
               "item_key": "worldmap.row_area",
               "empty_fallback": "townworld",
               "edges": { "up": "edge", "down": "townworld", "left": "edge", "right": "edge" },
               "glyph": { "anchor": "none", "reason": "test" } },
    "townworld": { "bind": { "element": { "code_up": 84 } },
                   "edges": { "up": "towns@memory", "down": "edge", "left": "edge", "right": "edge" },
                   "glyph": { "anchor": "left_outer", "always": "worldmap.town" } }
  },
  "back": "focus:towns"
})";

} // namespace

TEST_CASE("worldmap: stepping moves the list focus to the place's row; the list chooses too") {
    Sim s({"{\"screens\": {\"wmlist\": " + std::string(kListScreen) + "}}"});
    s.r.fh.add_window(5, {320, 120, 640, 480});
    /* list rows in name order: Arroyo, Den, Klamath, Modoc */
    const int32_t areas[] = {1, 3, 2, 4};
    for (int i = 0; i < 4; ++i) {
        s.r.fh.add_element(5, 12 + i, {828, 258 + 27 * i, 15, 16}, 2000 + i);
        s.r.fh.int_queries_arg[{"worldmap.row_area", 2000 + i}] = areas[i];
        s.r.fh.int_queries_arg[{"worldmap.list_index", areas[i]}] = i;
    }
    s.r.fh.add_element(5, 30, {839, 559, 15, 16}, 84);
    s.run(100);
    fgp::focus::FocusInfo fi;
    REQUIRE(fgp::focus::current(*s.r.ctx, &fi));
    REQUIRE(fi.screen);
    CHECK(fi.item == 0);
    CHECK(s.info().chosen == -1); /* entry: no place chosen, although the list has focus */

    s.press(FGP_BTN_DPAD_RIGHT); /* Arroyo */
    s.press(FGP_BTN_DPAD_RIGHT); /* Klamath: row 2 */
    REQUIRE(s.info().chosen == 2);
    s.frame();
    REQUIRE(fgp::focus::current(*s.r.ctx, &fi));
    CHECK(fi.item == 2);
    CHECK(fi.identity == 2);

    s.press(FGP_BTN_DPAD_DOWN); /* row 3: Modoc */
    CHECK(s.info().chosen == 4);
    s.press(FGP_BTN_DPAD_UP);
    s.press(FGP_BTN_DPAD_UP); /* row 1: Den */
    CHECK(s.info().chosen == 3);
    /* A travels to the list's place (one selection throughout) */
    s.press(FGP_BTN_SOUTH);
    CHECK(s.travels == 1);
    CHECK(s.dest_x == 760);
    s.press(FGP_BTN_SOUTH); /* stop */
    CHECK(s.stops >= 1);

    /* ↓ past the last row: Town/World, where A is the Town/World key (as X) */
    const int t0 = s.r.key_downs('t');
    for (int i = 0; i < 8; ++i) {
        s.press(FGP_BTN_DPAD_DOWN);
        s.run(200); /* the list's scroll attempt at the end */
    }
    REQUIRE(fgp::focus::current(*s.r.ctx, &fi));
    REQUIRE(fi.node >= 0);
    CHECK(fi.screen->nodes[size_t(fi.node)].id == "townworld");
    const int trav = s.travels;
    s.press(FGP_BTN_SOUTH);
    CHECK(s.r.key_downs('t') == t0 + 1);
    CHECK(s.travels == trav);
    /* stepping a place moves the focus back onto its row; A travels again */
    s.press(FGP_BTN_DPAD_RIGHT);
    s.frame();
    REQUIRE(fgp::focus::current(*s.r.ctx, &fi));
    CHECK(fi.screen->nodes[size_t(fi.node)].id == "towns");
    s.press(FGP_BTN_SOUTH);
    CHECK(s.r.key_downs('t') == t0 + 1);
}

namespace {

/* The panel's scrolling list: kRows visible rows (2000+) over places in name order, the
 * engine's scroll arrows Ctrl-Up / Ctrl-Down (397 / 401) move it by one row per click, never
 * past either end (wmInterfaceScrollTabsStart). */
const char *kScrollScreen = R"({
  "context": "worldmap",
  "match": { "conditions": ["worldmap"], "has_element": [ { "code_up": 84 } ] },
  "entry": { "fixed": "towns" },
  "fallback_chain": ["towns", "townworld"],
  "nodes": {
    "towns": { "type": "list",
               "bind": { "element": { "code_up": { "from": 2000, "to": 2002 } } },
               "item_key": "worldmap.row_area",
               "empty_fallback": "townworld",
               "edges": { "up": "edge", "down": "townworld", "left": "edge", "right": "edge" },
               "glyph": { "anchor": "none", "reason": "test" } },
    "towns_up": { "bind": { "scroll_control_of": { "list": "towns", "scrolls": "up",
                                                   "element": { "code_up": 397 } } } },
    "towns_down": { "bind": { "scroll_control_of": { "list": "towns", "scrolls": "down",
                                                     "element": { "code_up": 401 } } } },
    "townworld": { "bind": { "element": { "code_up": 84 } },
                   "edges": { "up": "towns@memory", "down": "edge", "left": "edge", "right": "edge" },
                   "glyph": { "anchor": "left_outer", "always": "worldmap.town" } }
  },
  "back": "focus:towns"
})";

constexpr int kRows = 3;

struct ScrollSim : Sim {
    std::vector<int32_t> names; /* area ids in list (name) order */
    int offset = 0;
    size_t seen_events = 0;
    int scroll_clicks = 0;

    ScrollSim() : Sim({"{\"screens\": {\"wmlist\": " + std::string(kScrollScreen) + "}}"}) {
        add_place(5, "Vault City", 1100, 200, false);
        add_place(6, "Gecko", 1200, 260, false);
        add_place(7, "Broken Hills", 1000, 900, false);
        /* name order: Arroyo 1, Broken Hills 7, Den 3, Gecko 6, Klamath 2, Modoc 4, Vault City 5 */
        names = {1, 7, 3, 6, 2, 4, 5};
        r.fh.add_window(5, {0, 0, 640, 480});
        for (int i = 0; i < kRows; ++i)
            r.fh.add_element(5, 12 + i, {530, 130 + 27 * i, 15, 16}, 2000 + i);
        r.fh.add_element(5, 20, {512, 130, 10, 10}, 397);
        r.fh.add_element(5, 21, {512, 150, 10, 10}, 401);
        r.fh.add_element(5, 30, {540, 430, 15, 16}, 84);
        for (size_t i = 0; i < names.size(); ++i)
            r.fh.int_queries_arg[{"worldmap.list_index", names[i]}] = int32_t(i);
        refill();
        on_poll = [this] {
            for (; seen_events < gnw.events.size(); ++seen_events) {
                const fgp_test::GnwEvent &e = gnw.events[seen_events];
                if (e.kind != fgp_test::GnwEvent::Up)
                    continue;
                if (e.code == 401 && offset + kRows < int(names.size()))
                    ++offset;
                else if (e.code == 397 && offset > 0)
                    --offset;
                else
                    continue;
                ++scroll_clicks;
                refill();
            }
        };
    }
    void refill() {
        for (int i = 0; i < kRows; ++i)
            r.fh.int_queries_arg[{"worldmap.row_area", 2000 + i}] = names[size_t(offset + i)];
    }
    int32_t focus_identity() {
        fgp::focus::FocusInfo fi;
        return fgp::focus::current(*r.ctx, &fi) ? fi.identity : -2;
    }
    std::string focus_node() {
        fgp::focus::FocusInfo fi;
        if (!fgp::focus::current(*r.ctx, &fi) || !fi.screen || fi.node < 0)
            return "";
        return fi.screen->nodes[size_t(fi.node)].id;
    }
};

} // namespace

TEST_CASE("worldmap: A with nothing chosen acts on the list's focused row") {
    ScrollSim s;
    s.run(100);
    REQUIRE(s.focus_identity() == 1); /* entry: row 0, Arroyo, where the party is */
    REQUIRE(s.info().chosen == -1);

    SUBCASE("the focused row is the party's place: A enters it") {
        s.press(FGP_BTN_SOUTH);
        CHECK(s.enters == 1);
        CHECK(s.travels == 0);
    }
    SUBCASE("the party is on another place: A travels to the focused row's place") {
        s.w().party_x = 760; /* on Den */
        s.w().party_y = 600;
        s.frame();
        s.press(FGP_BTN_SOUTH);
        CHECK(s.enters == 0);
        CHECK(s.travels == 1);
        CHECK(s.info().chosen == 1);
        CHECK(s.dest_x == 500);
        CHECK(s.dest_y == 500);
    }
    SUBCASE("B cleared the choice: A still acts on the focused row") {
        s.press(FGP_BTN_DPAD_DOWN); /* Broken Hills */
        REQUIRE(s.info().chosen == 7);
        s.press(FGP_BTN_EAST);
        REQUIRE(s.info().chosen == -1);
        s.press(FGP_BTN_SOUTH);
        CHECK(s.info().chosen == 7);
        CHECK(s.travels == 1);
        CHECK(s.dest_x == 1000);
    }
}

TEST_CASE("worldmap: stepping to a place scrolled out of view scrolls its row into view") {
    ScrollSim s;
    s.run(100);
    REQUIRE(s.offset == 0);
    /* nearest to Arroyo (500,500) first: Arroyo, Klamath, Den, Modoc, Broken Hills, Vault City,
       Gecko */
    s.press(FGP_BTN_DPAD_RIGHT); /* Arroyo: row 0 */
    s.run(100);
    CHECK(s.offset == 0);
    CHECK(s.focus_identity() == 1);
    s.press(FGP_BTN_DPAD_RIGHT); /* Klamath: list index 4, below the view */
    REQUIRE(s.info().chosen == 2);
    s.run(1000);
    CHECK(s.offset == 2); /* rows 2..4: Klamath is the last visible row */
    CHECK(s.scroll_clicks == 2);
    CHECK(s.focus_node() == "towns");
    CHECK(s.focus_identity() == 2);
    CHECK(s.info().chosen == 2);
    s.press(FGP_BTN_DPAD_LEFT); /* Arroyo: list index 0, above the view */
    s.run(1000);
    CHECK(s.offset == 0);
    CHECK(s.focus_identity() == 1);
    CHECK(s.info().chosen == 1);

    s.press(FGP_BTN_DPAD_LEFT); /* wraps to the last: Gecko, list index 3 */
    s.run(1000);
    CHECK(s.info().chosen == 6);
    CHECK(s.offset == 1);
    CHECK(s.focus_identity() == 6);
    /* A travels to it: one selection throughout */
    s.press(FGP_BTN_SOUTH);
    CHECK(s.travels == 1);
    CHECK(s.dest_x == 1200);
}

TEST_CASE("worldmap: from Town/World, stepping brings the list back with the place's row") {
    ScrollSim s;
    s.run(100);
    for (int i = 0; i < 12; ++i) {
        s.press(FGP_BTN_DPAD_DOWN);
        s.run(200);
    }
    REQUIRE(s.focus_node() == "townworld");
    REQUIRE(s.offset == 4);
    REQUIRE(s.info().chosen == 5); /* the last row's place, Vault City */
    s.press(FGP_BTN_EAST);         /* clear it: the next step takes the nearest, Arroyo */
    s.press(FGP_BTN_DPAD_RIGHT);   /* Arroyo: list index 0, four rows above the view */
    s.run(1500);
    CHECK(s.scroll_clicks == 8); /* 4 down while walking the list, 4 back up */
    CHECK(s.offset == 0);
    CHECK(s.focus_node() == "towns");
    CHECK(s.focus_identity() == 1);
}

TEST_CASE("worldmap: a list move at the visible end scrolls; the choice follows the row") {
    ScrollSim s;
    s.run(100);
    s.press(FGP_BTN_DPAD_DOWN);
    s.press(FGP_BTN_DPAD_DOWN); /* row 2: Den */
    REQUIRE(s.info().chosen == 3);
    s.press(FGP_BTN_DPAD_DOWN); /* at the visible end: scroll, the row now shows Gecko */
    s.run(500);
    CHECK(s.offset == 1);
    CHECK(s.focus_identity() == 6);
    CHECK(s.info().chosen == 6);
    s.press(FGP_BTN_SOUTH);
    CHECK(s.travels == 1);
    CHECK(s.dest_x == 1200);
}
