/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Focus runtime completion (R01): FakeHost scenarios per feature.
 *   adjusters: value query, limit = declared edge, per-row +/- pairs, acceleration, page steps
 *   regions: per-region memory across a re-entry, tab regions, single-region bumpers
 *   computed neighbours: ring scope, the run that visits every member, spatial lists
 *   text_field -> OSK seam: provider request, session, close, auto_open, no provider
 *   list scroll edge cases: scrolling to the true end, stale end signatures, presses while a
 *   scroll is in flight, pages made of line steps, RS scrolling that follows the item */

#include "doctest.h"

#include "bind_rig.h"
#include "context/context.h"
#include "focus/runtime.h"
#include "pointer/arbiter.h"

#include <algorithm>
#include <cstring>
#include <functional>
#include <set>
#include <string>
#include <utility>
#include <vector>

using bindtest::Rig;
namespace focus = fgp::focus;

namespace {

std::string screens_doc(const std::string &id, const std::string &screen_json) {
    return "{\"screens\": {\"" + id + "\": " + screen_json + "}}";
}

constexpr int kLT = 100, kRT = 101; /* trigger pseudo-buttons for Sim::press */

/* A Rig that watches the library's pointer and reports every completed left click, so a test
   can play the engine (a scroll arrow refills a list, a + button raises a value). */
struct Sim {
    Rig r;
    uint32_t prev = 0;
    int32_t px = 0, py = 0;
    std::vector<std::pair<int32_t, int32_t>> clicks;
    std::function<void(int32_t, int32_t)> on_click;
    std::function<void()> on_tick;

    explicit Sim(const std::vector<std::string> &docs) : r(docs) {}

    void tick(uint64_t step = 16) {
        r.tick(step);
        fgp_pointer p;
        std::memset(&p, 0, sizeof p);
        p.struct_size = sizeof p;
        fgp_get_pointer(r.ctx, &p);
        if ((prev & FGP_PTR_LEFT) && !(p.buttons & FGP_PTR_LEFT)) {
            clicks.emplace_back(px, py);
            if (on_click)
                on_click(px, py);
        }
        prev = p.buttons;
        px = p.x;
        py = p.y;
        if (on_tick)
            on_tick();
    }
    void settle(int n = 10) {
        for (int i = 0; i < n; ++i)
            tick();
    }
    /* buttons, or kLT / kRT for the triggers (axes) */
    void press(int b) {
        hold(b, true);
        tick();
        hold(b, false);
        tick();
    }
    void hold(int b, bool on) {
        if (b == kLT || b == kRT)
            r.pad.axes[b == kLT ? FGP_AXIS_LT : FGP_AXIS_RT] = on ? 1.0f : 0.0f;
        else if (on)
            r.down(b);
        else
            r.up(b);
    }
    /* press, then let queued clicks finish */
    void tap(int b) {
        press(b);
        settle();
    }
    std::string node() {
        focus::FocusInfo fi;
        if (!focus::current(*r.ctx, &fi) || !fi.screen || fi.node < 0)
            return "";
        return fi.screen->nodes[static_cast<size_t>(fi.node)].id;
    }
    focus::FocusInfo info() {
        focus::FocusInfo fi;
        focus::current(*r.ctx, &fi);
        return fi;
    }
    int bumps(const std::string &dir = "") const {
        int n = 0;
        for (const std::string &e : r.events)
            n += e.find("\"event\":\"nav.bump\"") != std::string::npos &&
                 (dir.empty() || e.find("\"dir\":\"" + dir + "\"") != std::string::npos);
        return n;
    }
    int events(const std::string &needle) const {
        int n = 0;
        for (const std::string &e : r.events)
            n += e.find(needle) != std::string::npos;
        return n;
    }
};

bool hit(const fgp_rect &rc, int32_t x, int32_t y) {
    return x >= rc.x && y >= rc.y && x < rc.x + rc.w && y < rc.y + rc.h;
}

} // namespace

/* ============================================================================================
 * Adjusters
 * ========================================================================================== */

namespace {

/* Quantity prompt (UX §4.13): the value is stepped by its +/- buttons (clicks), LT/RT step by
   10, the value is read by value_query. Done/Cancel are reachable with up/down. */
const char *kCounter = R"({
  "context": "ui",
  "match": { "screen_tag": "counter" },
  "entry": "value",
  "fallback_chain": ["value", "cancel"],
  "nodes": {
    "value": { "type": "adjuster", "bind": { "element": { "code_up": 20 } },
               "value_query": "counter.value",
               "edges": { "up": "edge", "down": "done", "left": "adjust:-1", "right": "adjust:+1",
                          "page_up": "adjust:-10", "page_down": "adjust:+10" },
               "glyph": { "anchor": "ends", "focus": "nav.left" } },
    "minus": { "bind": { "adjust_control_of": { "node": "value", "role": "dec",
                                                "element": { "code_up": 21 } } } },
    "plus": { "bind": { "adjust_control_of": { "node": "value", "role": "inc",
                                               "element": { "code_up": 22 } } } },
    "done": { "bind": { "element": { "code_up": 13 } }, "commit": true,
              "edges": { "up": "value", "down": "cancel", "left": "edge", "right": "cancel" },
              "glyph": { "anchor": "on_button", "focus": "nav.activate" } },
    "cancel": { "bind": { "element": { "code_up": 27 } },
                "edges": { "up": "done", "down": "edge", "left": "done", "right": "edge" },
                "glyph": { "anchor": "on_button", "focus": "nav.activate" } }
  },
  "back": "cancel"
})";

const fgp_rect kMinus{100, 100, 20, 20}, kPlus{300, 100, 20, 20};

/* The engine side: +/- change the value within [lo, hi]. */
void counter_window(Sim &s, int32_t value, int32_t lo, int32_t hi) {
    s.r.fh.screen_tag = "counter";
    s.r.fh.add_window(60, {0, 0, 640, 480}, "counter");
    s.r.fh.add_element(60, 1, {140, 100, 140, 20}, 20);
    s.r.fh.add_element(60, 2, kMinus, 21);
    s.r.fh.add_element(60, 3, kPlus, 22);
    s.r.fh.add_element(60, 4, {100, 200, 60, 20}, 13);
    s.r.fh.add_element(60, 5, {200, 200, 60, 20}, 27);
    s.r.fh.int_queries["counter.value"] = value;
    s.on_click = [&s, lo, hi](int32_t x, int32_t y) {
        int32_t &v = s.r.fh.int_queries["counter.value"];
        if (hit(kPlus, x, y))
            v = std::min(v + 1, hi);
        else if (hit(kMinus, x, y))
            v = std::max(v - 1, lo);
    };
}

} // namespace

TEST_CASE("R01 adjuster: the value query, +/- clicks, the limit is a declared edge") {
    Sim s({screens_doc("counter", kCounter)});
    counter_window(s, 3, 1, 5);
    s.tick();
    REQUIRE(s.node() == "value");
    focus::FocusInfo fi = s.info();
    CHECK(fi.has_value);
    CHECK(fi.value == 3);

    s.tap(FGP_BTN_DPAD_RIGHT);
    CHECK(s.r.fh.int_queries["counter.value"] == 4);
    CHECK(s.info().value == 4);
    CHECK(s.node() == "value");
    s.tap(FGP_BTN_DPAD_RIGHT);
    CHECK(s.info().value == 5);
    CHECK(s.bumps() == 0);

    SUBCASE("at the top a step changes nothing: nav.bump to the right, focus stays") {
        s.tap(FGP_BTN_DPAD_RIGHT);
        CHECK(s.info().value == 5);
        CHECK(s.bumps("right") == 1);
        CHECK(s.node() == "value");
    }
    SUBCASE("LT/RT step by 10 (ten clicks); the low end bumps") {
        s.press(kLT);
        s.settle(60);
        CHECK(s.clicks.size() == 2 + 10);
        CHECK(s.info().value == 1);
        CHECK(s.bumps() == 0); /* it moved */
        s.tap(FGP_BTN_DPAD_LEFT);
        CHECK(s.bumps("left") == 1);
    }
    SUBCASE("the value is in the state JSON") {
        char *j = nullptr;
        REQUIRE(fgp_debug_state_json(s.r.ctx, &j) == FGP_OK);
        REQUIRE(j);
        std::string js = j;
        fgp_free(j);
        CHECK(js.find("\"value\":5") != std::string::npos);
    }
    SUBCASE("down leaves the adjuster") {
        s.tap(FGP_BTN_DPAD_DOWN);
        CHECK(s.node() == "done");
        CHECK_FALSE(s.info().has_value);
    }
}

namespace {

/* SPECIAL-style rows: a list of adjusters, each row with its own +/- pair; inc/dec by key on a
   second screen variant. value_query per row (arg = the row's identity). */
const char *kStats = R"({
  "context": "ui",
  "match": { "screen_tag": "editor" },
  "entry": "rows[0]",
  "fallback_chain": ["done"],
  "nodes": {
    "rows": { "type": "list", "item_type": "adjuster",
              "bind": { "element": { "code_enter": { "from": 500, "to": 506 } } },
              "value_query": "stat.value", "empty_fallback": "done",
              "edges": { "up": "edge", "down": "done", "left": "adjust:-1", "right": "adjust:+1" },
              "glyph": { "anchor": "ends", "focus": "nav.left" } },
    "dec": { "bind": { "adjust_control_of": { "node": "rows", "role": "dec",
                                              "element": { "code_up": { "from": 600, "to": 606 } } } } },
    "inc": { "bind": { "adjust_control_of": { "node": "rows", "role": "inc",
                                              "element": { "code_up": { "from": 700, "to": 706 } } } } },
    "done": { "bind": { "element": { "code_up": 13 } },
              "edges": { "up": "rows@memory", "down": "edge", "left": "edge", "right": "edge" },
              "glyph": { "anchor": "on_button", "focus": "nav.activate" } }
  },
  "back": "done"
})";

} // namespace

TEST_CASE("R01 adjuster: a list of adjusters with one +/- pair per row") {
    Sim s({screens_doc("stats", kStats)});
    s.r.fh.screen_tag = "editor";
    s.r.fh.add_window(61, {0, 0, 640, 480}, "stats");
    for (int i = 0; i < 3; ++i) {
        fgp_test::FakeElement &row =
            s.r.fh.add_element(61, 10 + i, {100, 100 + 30 * i, 100, 20}, -1);
        row.code_enter = 500 + i;
        s.r.fh.add_element(61, 20 + i, {220, 100 + 30 * i, 10, 10}, 600 + i);
        s.r.fh.add_element(61, 30 + i, {240, 100 + 30 * i, 10, 10}, 700 + i);
        s.r.fh.int_queries_arg[{"stat.value", 500 + i}] = 5;
    }
    s.r.fh.add_element(61, 40, {100, 300, 60, 20}, 13);
    s.on_click = [&s](int32_t x, int32_t y) {
        for (int i = 0; i < 3; ++i) {
            if (hit({240, 100 + 30 * i, 10, 10}, x, y))
                ++s.r.fh.int_queries_arg[{"stat.value", 500 + i}];
            if (hit({220, 100 + 30 * i, 10, 10}, x, y))
                --s.r.fh.int_queries_arg[{"stat.value", 500 + i}];
        }
    };
    s.tick();
    REQUIRE(s.node() == "rows");
    s.tap(FGP_BTN_DPAD_DOWN); /* row 1 */
    REQUIRE(s.info().item == 1);
    s.tap(FGP_BTN_DPAD_RIGHT);
    s.tap(FGP_BTN_DPAD_RIGHT);
    s.tap(FGP_BTN_DPAD_DOWN); /* row 2 */
    s.tap(FGP_BTN_DPAD_LEFT);
    CHECK(s.r.fh.int_queries_arg[{"stat.value", 500}] == 5);
    CHECK(s.r.fh.int_queries_arg[{"stat.value", 501}] == 7);
    CHECK(s.r.fh.int_queries_arg[{"stat.value", 502}] == 4);
    CHECK(s.info().value == 4); /* the focused row's own value */
}

namespace {

const char *kKeyAdjuster = R"J({
  "context": "ui",
  "match": { "screen_tag": "prefs" },
  "entry": "vol",
  "fallback_chain": ["vol"],
  "nodes": {
    "vol": { "type": "adjuster", "bind": { "element": { "code_up": 20 } },
             "inc": "key:plus", "dec": "key:minus", "value_query": "slider.value(3)",
             "edges": { "up": "edge", "down": "edge", "left": "adjust:-1", "right": "adjust:+1",
                        "page_up": "adjust:-10", "page_down": "adjust:+10" },
             "glyph": { "anchor": "ends", "focus": "nav.left" } }
  },
  "back": "key:escape"
})J";

} // namespace

TEST_CASE("R01 adjuster: key steps, value_query with an argument, acceleration while held") {
    Sim s({screens_doc("volume", kKeyAdjuster)});
    s.r.fh.keys["plus"] = 43;
    s.r.fh.keys["minus"] = 45;
    s.r.fh.screen_tag = "prefs";
    s.r.fh.add_window(62, {0, 0, 640, 480}, "volume");
    s.r.fh.add_element(62, 1, {100, 100, 200, 20}, 20);
    s.r.fh.int_queries_arg[{"slider.value", 3}] = 50;
    s.tick();
    REQUIRE(s.node() == "vol");
    CHECK(s.info().value == 50); /* asked with arg 3, the "(3)" part */

    SUBCASE("a key step whose value does not change is the limit: a bump") {
        s.tap(FGP_BTN_DPAD_RIGHT); /* the fake engine ignores the key: value stays 50 */
        CHECK(s.r.key_downs(43) == 1);
        CHECK(s.bumps("right") == 1);
    }
    SUBCASE("a key step that changes the value does not bump") {
        s.on_tick = [&s]() {
            s.r.fh.int_queries_arg[{"slider.value", 3}] = 50 + s.r.key_downs(43);
        };
        s.tap(FGP_BTN_DPAD_RIGHT);
        CHECK(s.bumps() == 0);
        CHECK(s.info().value == 51);
    }
    SUBCASE("held: single steps, then x repeat.adjust_accel_x after repeat.adjust_accel_ms") {
        s.on_tick = [&s]() {
            s.r.fh.int_queries_arg[{"slider.value", 3}] = 50 + s.r.key_downs(43);
        };
        s.r.down(FGP_BTN_DPAD_RIGHT);
        std::vector<int> steps; /* key downs per tick with any */
        std::vector<uint64_t> at;
        int last = 0;
        const uint64_t t0 = s.r.t_ms;
        while (s.r.t_ms - t0 < 2500) {
            s.tick();
            const int now = s.r.key_downs(43);
            if (now != last) {
                steps.push_back(now - last);
                at.push_back(s.r.t_ms - t0);
            }
            last = now;
        }
        s.r.up(FGP_BTN_DPAD_RIGHT);
        s.tick();
        REQUIRE(steps.size() > 4);
        for (size_t i = 0; i < steps.size(); ++i) {
            CAPTURE(at[i]);
            if (at[i] < 1450)
                CHECK(steps[i] == 1);
            else if (at[i] > 1550)
                CHECK(steps[i] == 5);
        }
        CHECK(steps.back() == 5);
    }
    SUBCASE("page_down: adjust:+10 is ten key steps") {
        s.press(kRT);
        s.settle();
        CHECK(s.r.key_downs(43) == 10);
    }
}

/* ============================================================================================
 * Regions
 * ========================================================================================== */

namespace {

/* Inventory-like: three regions, entry by memory. */
const char *kInv = R"({
  "context": "ui",
  "match": { "screen_tag": "loot" },
  "entry": { "memory": "a1" },
  "fallback_chain": ["c2"],
  "regions": [ { "id": "ra", "nodes": ["a1", "a2"] },
               { "id": "rb", "nodes": ["b1", "b2", "b3"] },
               { "id": "rc", "nodes": ["c1", "c2"] } ],
  "nodes": {
    "a1": { "bind": { "element": { "code_up": 1 } },
            "edges": { "up": "edge", "down": "a2", "left": "edge", "right": "rb@memory" },
            "glyph": { "anchor": "none", "reason": "test" } },
    "a2": { "bind": { "element": { "code_up": 2 } },
            "edges": { "up": "a1", "down": "edge", "left": "edge", "right": "rb@memory" },
            "glyph": { "anchor": "none", "reason": "test" } },
    "b1": { "bind": { "element": { "code_up": 3 } },
            "edges": { "up": "edge", "down": "b2", "left": "ra@memory", "right": "rc@memory" },
            "glyph": { "anchor": "none", "reason": "test" } },
    "b2": { "bind": { "element": { "code_up": 4 } },
            "edges": { "up": "b1", "down": "b3", "left": "ra@memory", "right": "rc@memory" },
            "glyph": { "anchor": "none", "reason": "test" } },
    "b3": { "bind": { "element": { "code_up": 5 } },
            "edges": { "up": "b2", "down": "edge", "left": "ra@memory", "right": "rc@memory" },
            "glyph": { "anchor": "none", "reason": "test" } },
    "c1": { "bind": { "element": { "code_up": 6 } },
            "edges": { "up": "edge", "down": "c2", "left": "rb@memory", "right": "edge" },
            "glyph": { "anchor": "none", "reason": "test" } },
    "c2": { "bind": { "element": { "code_up": 7 } },
            "edges": { "up": "c1", "down": "edge", "left": "rb@memory", "right": "edge" },
            "glyph": { "anchor": "none", "reason": "test" } }
  },
  "back": "c2"
})";

void inv_window(Rig &r, int32_t id) {
    r.fh.screen_tag = "loot";
    r.fh.add_window(id, {0, 0, 640, 480}, "inv");
    for (int i = 0; i < 7; ++i)
        r.fh.add_element(id, 100 + i,
                         {50 + 200 * (i < 2 ? 0 : (i < 5 ? 1 : 2)), 50 + 40 * i, 80, 30}, 1 + i);
}

void close_window(Rig &r, int32_t id) {
    for (size_t i = 0; i < r.fh.windows.size(); ++i)
        if (r.fh.windows[i].id == id) {
            r.fh.windows.erase(r.fh.windows.begin() + static_cast<std::ptrdiff_t>(i));
            return;
        }
}

} // namespace

TEST_CASE("R01 regions: per-region memory survives leaving and re-entering the screen") {
    Sim s({screens_doc("inv", kInv)});
    inv_window(s.r, 70);
    s.tick();
    REQUIRE(s.node() == "a1");
    s.tap(FGP_BTN_DPAD_DOWN); /* a2 */
    s.tap(FGP_BTN_RSHOULDER); /* rb: no memory -> b1 */
    REQUIRE(s.node() == "b1");
    s.tap(FGP_BTN_DPAD_DOWN);
    s.tap(FGP_BTN_DPAD_DOWN); /* b3 */
    s.tap(FGP_BTN_RSHOULDER); /* rc -> c1 */
    s.tap(FGP_BTN_DPAD_DOWN); /* c2 */
    REQUIRE(s.node() == "c2");
    s.tap(FGP_BTN_LSHOULDER);
    CHECK(s.node() == "b3"); /* rb remembered b3 */
    s.tap(FGP_BTN_LSHOULDER);
    CHECK(s.node() == "a2");  /* ra remembered a2 */
    s.tap(FGP_BTN_LSHOULDER); /* cyclic: back to rc, remembered c2 */
    CHECK(s.node() == "c2");

    /* the screen closes (window destroyed) and is opened again */
    close_window(s.r, 70);
    s.r.fh.screen_tag = "world";
    s.settle(3);
    inv_window(s.r, 71);
    s.settle(3);
    CHECK(s.node() == "c2"); /* entry by memory */
    s.tap(FGP_BTN_LSHOULDER);
    CHECK(s.node() == "b3"); /* and every region kept its node */
    s.tap(FGP_BTN_DPAD_LEFT);
    CHECK(s.node() == "a2"); /* ra@memory too */
}

namespace {

/* Two tab regions whose content swaps (Pip-Boy style): the tab's A shows its content. */
const char *kTabs = R"({
  "context": "ui",
  "match": { "screen_tag": "pipboy" },
  "entry": "t1",
  "fallback_chain": ["t1"],
  "regions": [ { "id": "one", "nodes": ["t1", "p1"], "entry": "p1", "tab": "t1" },
               { "id": "two", "nodes": ["t2", "p2"], "entry": "p2", "tab": "t2" } ],
  "nodes": {
    "t1": { "bind": { "element": { "code_up": 1 } },
            "edges": { "up": "edge", "down": "p1", "left": "edge", "right": "t2" },
            "glyph": { "anchor": "none", "reason": "test" } },
    "t2": { "bind": { "element": { "code_up": 2 } },
            "edges": { "up": "edge", "down": "p2", "left": "t1", "right": "edge" },
            "glyph": { "anchor": "none", "reason": "test" } },
    "p1": { "bind": { "element": { "code_up": 11 } }, "fallback": "t1",
            "edges": { "up": "t1", "down": "edge", "left": "edge", "right": "edge" },
            "glyph": { "anchor": "none", "reason": "test" } },
    "p2": { "bind": { "element": { "code_up": 12 } }, "fallback": "t2",
            "edges": { "up": "t2", "down": "edge", "left": "edge", "right": "edge" },
            "glyph": { "anchor": "none", "reason": "test" } }
  },
  "back": "key:escape"
})";

const fgp_rect kTab1{50, 20, 60, 20}, kTab2{150, 20, 60, 20};

void show_page(Rig &r, int page) {
    fgp_test::FakeWindow *w = r.fh.find_window(80);
    w->elements.clear();
    r.fh.add_element(80, 1, kTab1, 1);
    r.fh.add_element(80, 2, kTab2, 2);
    r.fh.add_element(80, 10 + page, {50, 100, 160, 20}, 10 + page);
}

} // namespace

TEST_CASE("R01 regions: RB onto a tab region clicks the tab and lands once the content swapped") {
    Sim s({screens_doc("tabs", kTabs)});
    s.r.fh.screen_tag = "pipboy";
    s.r.fh.add_window(80, {0, 0, 640, 480}, "tabs");
    show_page(s.r, 1);
    s.on_click = [&s](int32_t x, int32_t y) {
        if (hit(kTab1, x, y))
            show_page(s.r, 1);
        if (hit(kTab2, x, y))
            show_page(s.r, 2);
    };
    s.tick();
    REQUIRE(s.node() == "t1");
    s.tap(FGP_BTN_RSHOULDER);
    CHECK(s.node() == "p2"); /* tab clicked, page 2 appeared, the region's entry */
    REQUIRE(!s.clicks.empty());
    CHECK(hit(kTab2, s.clicks.back().first, s.clicks.back().second));
    s.tap(FGP_BTN_RSHOULDER); /* cyclic: region one; p1 is not on screen until its tab shows */
    CHECK(s.node() == "p1");
}

TEST_CASE("R01 regions: a screen with one region or none has LB/RB as declared edges") {
    Sim s({screens_doc("counter", kCounter)});
    counter_window(s, 3, 1, 5);
    s.tick();
    s.tap(FGP_BTN_RSHOULDER);
    s.tap(FGP_BTN_LSHOULDER);
    CHECK(s.node() == "value");
    CHECK(s.bumps("region_next") == 1);
    CHECK(s.bumps("region_prev") == 1);
}

/* ============================================================================================
 * Computed neighbours
 * ========================================================================================== */

namespace {

/* Town map (UX §4.17): entrances placed by the game plus the Town/World button, one ring. */
const char *kTown = R"({
  "context": "ui",
  "match": { "screen_tag": "townmap" },
  "entry": "entrances[1]",
  "fallback_chain": ["world"],
  "regions": [ { "id": "map", "nodes": ["entrances", "world"] } ],
  "nodes": {
    "entrances": { "type": "list", "bind": { "element": { "code_up": { "from": 500, "to": 519 } } },
                   "empty_fallback": "world",
                   "edges": { "up": "computed", "down": "computed", "left": "computed",
                              "right": "computed" },
                   "glyph": { "anchor": "above", "focus": "nav.activate" } },
    "world": { "bind": { "element": { "code_up": 600 } },
               "edges": { "up": "entrances@memory", "down": "computed", "left": "computed",
                          "right": "computed" },
               "glyph": { "anchor": "on_button", "focus": "nav.activate" } }
  },
  "back": "world"
})";

/* Entrance 0 sits right of 1; 2 and 3 lie low and left, where plain "nearest, else next in
   numbering" never goes when holding right from entrance 1 (it cycles 1 -> 0 -> world -> 1). */
void town_window(Rig &r) {
    r.fh.screen_tag = "townmap";
    r.fh.add_window(90, {0, 0, 640, 480}, "town");
    r.fh.add_element(90, 10, {300, 100, 20, 20}, 500); /* e0 */
    r.fh.add_element(90, 11, {100, 100, 20, 20}, 501); /* e1 */
    r.fh.add_element(90, 12, {200, 300, 20, 20}, 502); /* e2 */
    r.fh.add_element(90, 13, {50, 300, 20, 20}, 503);  /* e3 */
    r.fh.add_element(90, 20, {400, 400, 60, 20}, 600); /* world */
}

std::string where(Sim &s) {
    focus::FocusInfo fi = s.info();
    if (!fi.screen || fi.node < 0)
        return "";
    const std::string &id = fi.screen->nodes[static_cast<size_t>(fi.node)].id;
    return id == "entrances" ? "e" + std::to_string(fi.identity - 500) : id;
}

} // namespace

TEST_CASE("R01 computed: holding one direction visits every member of the ring") {
    Sim s({screens_doc("town", kTown)});
    town_window(s.r);
    s.tick();
    REQUIRE(where(s) == "e1");

    SUBCASE("right") {
        std::vector<std::string> seen;
        for (int i = 0; i < 4; ++i) {
            s.tap(FGP_BTN_DPAD_RIGHT);
            seen.push_back(where(s));
        }
        CAPTURE(seen[0] + " " + seen[1] + " " + seen[2] + " " + seen[3]);
        CHECK(seen[0] == "e0"); /* the nearest that way first */
        CHECK(seen[1] == "world");
        CHECK(std::set<std::string>(seen.begin(), seen.end()) ==
              std::set<std::string>{"e0", "e2", "e3", "world"});
        CHECK(s.bumps() == 0);
        s.tap(FGP_BTN_DPAD_RIGHT); /* a new round starts from where the last one ended */
        CHECK(where(s) != "");
    }
    SUBCASE("up/down on the list are spatial, not row order") {
        s.tap(FGP_BTN_DPAD_DOWN); /* from e1 (100,100): e3 (50,300) and e2 (200,300) below */
        CHECK((where(s) == "e3" || where(s) == "e2"));
        const std::string first = where(s);
        s.tap(FGP_BTN_DPAD_UP);
        CHECK(where(s) != first);
    }
    SUBCASE("a direction change starts a new run: nearest again") {
        s.tap(FGP_BTN_DPAD_RIGHT); /* e0 */
        s.tap(FGP_BTN_DPAD_LEFT);
        CHECK(where(s) == "e1");
    }
    SUBCASE("world's up returns to the remembered entrance") {
        s.tap(FGP_BTN_DPAD_RIGHT); /* e0 */
        s.tap(FGP_BTN_DPAD_RIGHT); /* world */
        REQUIRE(where(s) == "world");
        s.tap(FGP_BTN_DPAD_UP);
        CHECK(where(s) == "e0");
    }
}

/* ============================================================================================
 * text_field -> on-screen keyboard seam
 * ========================================================================================== */

namespace {

const char *kNamePrompt = R"({
  "context": "ui",
  "match": { "screen_tag": "editor" },
  "entry": "field",
  "fallback_chain": ["field", "cancel"],
  "nodes": {
    "field": { "type": "text_field", "bind": { "element": { "code_up": 30 } },
               "osk": { "charset": "name", "max_len": 11 },
               "edges": { "up": "edge", "down": "done", "left": "edge", "right": "edge" },
               "glyph": { "anchor": "on_button", "focus": "nav.activate" } },
    "done": { "bind": { "element": { "code_up": 13 } },
              "edges": { "up": "field", "down": "cancel", "left": "edge", "right": "edge" },
              "glyph": { "anchor": "on_button", "focus": "nav.activate" } },
    "cancel": { "bind": { "element": { "code_up": 27 } },
                "edges": { "up": "done", "down": "edge", "left": "edge", "right": "edge" },
                "glyph": { "anchor": "on_button", "focus": "nav.activate" } }
  },
  "back": "cancel"
})";

const fgp_rect kField{200, 100, 160, 20}, kCancel{300, 300, 60, 20};

void name_window(Rig &r, const char *tag = "editor") {
    r.fh.screen_tag = tag;
    r.fh.add_window(95, {100, 50, 400, 300}, "name");
    r.fh.add_element(95, 1, kField, 30);
    r.fh.add_element(95, 2, {200, 300, 60, 20}, 13);
    r.fh.add_element(95, 3, kCancel, 27);
}

struct FakeOsk {
    bool open = false;
    int opens = 0, closes = 0;
    focus::OskRequest last;
    focus::OskProvider provider() {
        focus::OskProvider p;
        p.user = this;
        p.open = [](fgp::Ctx &, void *u, const focus::OskRequest &rq) {
            FakeOsk &k = *static_cast<FakeOsk *>(u);
            k.open = true;
            ++k.opens;
            k.last = rq;
            return true;
        };
        p.is_open = [](fgp::Ctx &, void *u) { return static_cast<FakeOsk *>(u)->open; };
        p.close = [](fgp::Ctx &, void *u) {
            FakeOsk &k = *static_cast<FakeOsk *>(u);
            k.open = false;
            ++k.closes;
        };
        return p;
    }
};

} // namespace

TEST_CASE("R01 OSK seam: A on a text field opens the provider's keyboard for that field") {
    Sim s({screens_doc("name", kNamePrompt)});
    FakeOsk osk;
    const focus::OskProvider prov = osk.provider();
    focus::set_osk_provider(*s.r.ctx, &prov);
    name_window(s.r);
    const fgp_rect engine_field{210, 104, 140, 12};
    fgp_notify(s.r.ctx, FGP_N_TEXT_INPUT_BEGIN, 11, &engine_field);
    s.tick();
    REQUIRE(s.node() == "field");

    s.tap(FGP_BTN_SOUTH);
    REQUIRE(osk.opens == 1);
    CHECK(focus::osk_open(*s.r.ctx));
    CHECK(osk.last.screen == "name");
    CHECK(osk.last.node == "field");
    CHECK(osk.last.field.x == kField.x);
    CHECK(osk.last.window.w == 400);
    CHECK(osk.last.spec.charset == focus::OskSpec::Name);
    CHECK(osk.last.spec.max_len == 11);
    CHECK(osk.last.engine.active);
    CHECK(osk.last.engine.max_len == 11);
    CHECK(osk.last.engine.rect.x == 210);
    CHECK_FALSE(osk.last.auto_opened);
    CHECK(fgp::context::var(*s.r.ctx, "osk") == 1);
    CHECK(s.r.top() == "editor"); /* no `osk` context any more (owner, F4): the base stays */
    CHECK(s.events("\"event\":\"osk\",\"state\":\"open\"") == 1);
    CHECK(s.clicks.empty()); /* the field is not clicked when a keyboard opened */

    SUBCASE("while open the graph gets nothing: the D-pad belongs to the keyboard") {
        s.tap(FGP_BTN_DPAD_DOWN);
        CHECK(s.node() == "field");
        CHECK(s.bumps() == 0);
    }
    SUBCASE("B closes the keyboard; the prompt's own B (Cancel) is not pressed") {
        s.r.down(FGP_BTN_EAST);
        s.tick();
        osk.open = false; /* the keyboard handles osk.close */
        s.settle(30);
        s.r.up(FGP_BTN_EAST);
        s.settle();
        CHECK_FALSE(focus::osk_open(*s.r.ctx));
        CHECK(fgp::context::var(*s.r.ctx, "osk") == 0);
        CHECK(s.events("\"state\":\"closed\"") == 1);
        CHECK(osk.closes == 0); /* it closed itself */
        CHECK(s.node() == "field");
        for (const auto &c : s.clicks)
            CHECK_FALSE(hit(kCancel, c.first, c.second));
        s.tap(FGP_BTN_DPAD_DOWN); /* the graph has the pad again */
        CHECK(s.node() == "done");
    }
    SUBCASE("the prompt closes under the keyboard: the runtime closes it") {
        close_window(s.r, 95);
        s.r.fh.screen_tag = "world";
        s.settle(3);
        CHECK(osk.closes == 1);
        CHECK_FALSE(focus::osk_open(*s.r.ctx));
        CHECK(fgp::context::var(*s.r.ctx, "osk") == 0);
    }
    SUBCASE("X opens it too") {
        osk.open = false;
        s.settle(3);
        s.tap(FGP_BTN_WEST);
        CHECK(osk.opens == 2);
    }
}

TEST_CASE("R01 OSK seam: without a provider A clicks the field; auto_open on entry") {
    SUBCASE("no provider") {
        Sim s({screens_doc("name", kNamePrompt)});
        name_window(s.r);
        s.tick();
        s.tap(FGP_BTN_SOUTH);
        REQUIRE(s.clicks.size() == 1);
        CHECK(hit(kField, s.clicks[0].first, s.clicks[0].second));
        CHECK_FALSE(focus::osk_open(*s.r.ctx));
    }
    SUBCASE("auto_open opens on entry when the pad is in use") {
        std::string doc = kNamePrompt;
        const std::string from = "\"osk\": { \"charset\": \"name\", \"max_len\": 11 }";
        doc.replace(doc.find(from), from.size(),
                    "\"osk\": { \"charset\": \"name\", \"auto_open\": true }");
        Sim s({screens_doc("name", doc), screens_doc("counter", kCounter)});
        FakeOsk osk;
        const focus::OskProvider prov = osk.provider();
        focus::set_osk_provider(*s.r.ctx, &prov);
        counter_window(s, 3, 1, 5); /* some screen first, where the pad is used */
        s.tick();
        s.tap(FGP_BTN_DPAD_DOWN);
        CHECK(osk.opens == 0);
        close_window(s.r, 60);
        name_window(s.r);
        s.settle(3);
        CHECK(osk.opens == 1);
        CHECK(osk.last.auto_opened);
        CHECK(focus::osk_open(*s.r.ctx));
    }
}

/* ============================================================================================
 * List scroll edge cases
 * ========================================================================================== */

namespace {

const char *kScroll = R"({
  "context": "ui",
  "match": { "screen_tag": "inventory" },
  "entry": "rows[0]",
  "fallback_chain": ["done"],
  "nodes": {
    "rows": { "type": "list", "bind": { "element": { "code_enter": { "from": 1000, "to": 1003 } } },
              "item_key": "row.pid", "empty_fallback": "done",
              "edges": { "up": "edge", "down": "done", "left": "edge", "right": "edge" },
              "glyph": { "anchor": "none", "reason": "test" } },
    "rows_up": { "bind": { "scroll_control_of": { "list": "rows", "scrolls": "up",
                                                  "element": { "code_up": 328 } } } },
    "rows_down": { "bind": { "scroll_control_of": { "list": "rows", "scrolls": "down",
                                                    "element": { "code_up": 336 } } } },
    "done": { "bind": { "element": { "code_up": 13 } },
              "edges": { "up": "rows@memory", "down": "edge", "left": "edge", "right": "edge" },
              "glyph": { "anchor": "none", "reason": "test" } }
  },
  "back": "done"
})";

const fgp_rect kUp{300, 50, 16, 16}, kDown{300, 150, 16, 16};

/* Ten items (pids 50..59), four visible rows from `top`; the arrows move `top` by one. */
struct ScrollList {
    Sim &s;
    int top = 0;
    int fills = 0;
    explicit ScrollList(Sim &sim) : s(sim) {
        s.r.fh.screen_tag = "inventory";
        s.r.fh.add_window(99, {0, 0, 640, 480}, "scroll");
        fill();
        s.on_click = [this](int32_t x, int32_t y) {
            if (hit(kDown, x, y))
                top = std::min(top + 1, 6);
            else if (hit(kUp, x, y))
                top = std::max(top - 1, 0);
            else
                return;
            fill();
        };
    }
    void fill() {
        ++fills;
        fgp_test::FakeWindow *w = s.r.fh.find_window(99);
        w->elements.clear();
        s.r.fh.int_queries_arg.clear();
        for (int i = 0; i < 4; ++i) {
            fgp_test::FakeElement &e =
                s.r.fh.add_element(99, 1000 * fills + i, {50, 50 + 20 * i, 200, 18}, -1);
            e.code_enter = 1000 + i;
            s.r.fh.int_queries_arg[{"row.pid", 1000 + i}] = 50 + top + i;
        }
        s.r.fh.add_element(99, 1, kUp, 328);
        s.r.fh.add_element(99, 2, kDown, 336);
        s.r.fh.add_element(99, 3, {50, 300, 60, 20}, 13);
    }
};

int32_t pid(Sim &s) {
    return s.info().identity;
}

} // namespace

TEST_CASE("R01 lists: the visible end scrolls, the true end takes the declared edge") {
    Sim s({screens_doc("scroll", kScroll)});
    ScrollList l(s);
    s.tick();
    REQUIRE(pid(s) == 50);
    for (int i = 0; i < 3; ++i)
        s.tap(FGP_BTN_DPAD_DOWN);
    REQUIRE(pid(s) == 53);
    REQUIRE(s.info().item == 3);

    SUBCASE("holding on: every item, then the edge after one scroll that changed nothing") {
        int presses = 0;
        while (s.node() == "rows" && presses < 20) {
            s.tap(FGP_BTN_DPAD_DOWN);
            ++presses;
            if (s.node() == "rows")
                CHECK(s.info().item == 3); /* focus stays on the boundary row */
        }
        CHECK(l.top == 6);
        CHECK(presses == 8); /* 6 scrolls, one that changed nothing, then the edge */
        CHECK(s.node() == "done");
        s.tap(FGP_BTN_DPAD_UP); /* rows@memory: the item, not the row */
        CHECK(pid(s) == 59);
    }
    SUBCASE("an old end signature does not end a list that can scroll again") {
        s.tap(FGP_BTN_DPAD_DOWN); /* scroll down: 51..54 */
        REQUIRE(l.top == 1);
        for (int i = 0; i < 4; ++i) /* up to row 0, then one scroll up: 50..53 again */
            s.tap(FGP_BTN_DPAD_UP);
        REQUIRE(l.top == 0);
        REQUIRE(pid(s) == 50);
        for (int i = 0; i < 3; ++i)
            s.tap(FGP_BTN_DPAD_DOWN);
        s.tap(FGP_BTN_DPAD_DOWN); /* same content as the first down scroll: it still scrolls */
        CHECK(s.node() == "rows");
        CHECK(l.top == 1);
        CHECK(pid(s) == 54);
    }
    SUBCASE("a second press while the scroll click is still in flight queues, not edges") {
        s.press(FGP_BTN_DPAD_DOWN);
        s.press(FGP_BTN_DPAD_DOWN); /* the first click has not landed yet */
        s.settle(20);
        CHECK(s.node() == "rows");
        CHECK(l.top == 2);
        CHECK(pid(s) == 55);
    }
    SUBCASE("a page made of line steps: visible rows - 1 clicks, focus keeps its row") {
        s.clicks.clear();
        s.press(kRT);
        s.settle(30);
        CHECK(s.clicks.size() == 3);
        CHECK(l.top == 3);
        CHECK(s.info().item == 3);
        CHECK(pid(s) == 56);
    }
    SUBCASE("the cursor follows the focused item when a refill moves it") {
        s.tap(FGP_BTN_DPAD_UP); /* row 2, pid 52 */
        l.top = 1;
        l.fill(); /* pid 52 is now on row 1 */
        s.settle(3);
        CHECK(s.info().item == 1);
        CHECK(pid(s) == 52);
        fgp_pointer p;
        std::memset(&p, 0, sizeof p);
        p.struct_size = sizeof p;
        fgp_get_pointer(s.r.ctx, &p);
        CHECK(p.y == 50 + 20 * 1 + 9);
    }
}

TEST_CASE("R01 lists: RS scrolling keeps focus on its item and clamps it to the visible rows") {
    /* RS's scroll role has no consumer yet; X / Y stand in for nav.scroll_up / _down here. */
    Sim s(
        {screens_doc("scroll", kScroll),
         R"({"bindings":{"contexts":{"ui":{"inputs":{"x":"nav.scroll_up","y":"nav.scroll_down"}}}}})"});
    ScrollList l(s);
    s.tick();
    s.tap(FGP_BTN_DPAD_DOWN);
    s.tap(FGP_BTN_DPAD_DOWN); /* row 2, pid 52 */
    REQUIRE(pid(s) == 52);
    s.tap(FGP_BTN_NORTH); /* scroll down: pid 52 moves to row 1 */
    CHECK(l.top == 1);
    CHECK(pid(s) == 52);
    CHECK(s.info().item == 1);
    s.tap(FGP_BTN_NORTH);
    s.tap(FGP_BTN_NORTH); /* pid 52 scrolled off the top: the nearest visible row (row 0) */
    CHECK(l.top == 3);
    CHECK(s.info().item == 0);
    CHECK(pid(s) == 53);
    s.tap(FGP_BTN_WEST); /* back up: focus follows 53 down a row */
    CHECK(s.info().item == 1);
    CHECK(pid(s) == 53);
}
