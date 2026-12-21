/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Focus runtime (L11): FakeHost scenarios through the full pipeline. */

#include "doctest.h"

#include "bind_rig.h"
#include "fake_host/snapshot.h"
#include "focus/runtime.h"
#include "overlay/drawlist.h"
#include "pointer/arbiter.h"

#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using bindtest::Rig;
namespace focus = fgp::focus;

namespace {

std::string read_file(const std::string &path) {
    std::ifstream f(path, std::ios::binary);
    REQUIRE_MESSAGE(f.good(), "cannot open " << path);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

std::string screens_doc(const std::string &id, const std::string &screen_json) {
    return "{\"screens\": {\"" + id + "\": " + screen_json + "}}";
}

std::string mainmenu_doc() {
    return screens_doc("mainmenu",
                       read_file(std::string(FGP_FIXTURE_DIR) + "/screens/fo2/mainmenu.json"));
}

void load_e03(Rig &r) {
    std::string err;
    REQUIRE_MESSAGE(
        fgp_test::load_snapshot_file(
            r.fh, std::string(FGP_FIXTURE_DIR) + "/snapshots/e03-mainmenu-fo2.json", &err),
        err);
}

std::string focused(Rig &r) {
    focus::FocusInfo fi;
    if (!focus::current(*r.ctx, &fi) || !fi.screen || fi.node < 0)
        return "";
    return fi.screen->nodes[static_cast<size_t>(fi.node)].id;
}

int focused_item(Rig &r) {
    focus::FocusInfo fi;
    return focus::current(*r.ctx, &fi) ? fi.item : -2;
}

fgp_pointer pointer(Rig &r) {
    fgp_pointer p;
    std::memset(&p, 0, sizeof p);
    p.struct_size = sizeof p;
    fgp_get_pointer(r.ctx, &p);
    return p;
}

int count_events(const std::vector<std::string> &evs, const std::string &needle) {
    int n = 0;
    for (const std::string &e : evs)
        n += e.find(needle) != std::string::npos;
    return n;
}

void center(const fgp_rect &rc, int32_t *x, int32_t *y) {
    *x = rc.x + rc.w / 2;
    *y = rc.y + rc.h / 2;
}

/* Press and release with a long enough gap that nothing repeats. */
void press(Rig &r, int b) {
    r.click(b);
}

} // namespace

TEST_CASE("focus: main menu entry rule picks Load when saves exist, else New") {
    SUBCASE("saves") {
        Rig r({mainmenu_doc()});
        load_e03(r);
        r.fh.int_queries["saves.exist"] = 1;
        r.tick();
        r.tick();
        CHECK(std::string(focus::mode(*r.ctx)) == "graph");
        CHECK(focused(r) == "load");
    }
    SUBCASE("no saves") {
        Rig r({mainmenu_doc()});
        load_e03(r);
        r.fh.int_queries["saves.exist"] = 0;
        r.tick();
        CHECK(focused(r) == "new");
    }
    SUBCASE("query unanswered counts as 0") {
        Rig r({mainmenu_doc()});
        load_e03(r);
        r.tick();
        CHECK(focused(r) == "new");
    }
}

TEST_CASE("focus: main menu navigation, wrap, bumps, A and B") {
    Rig r({mainmenu_doc()});
    load_e03(r);
    r.fh.int_queries["saves.exist"] = 1;
    r.tick();
    REQUIRE(focused(r) == "load");

    SUBCASE("up from Intro wraps to Exit, down from Exit wraps to Intro") {
        press(r, FGP_BTN_DPAD_UP);
        CHECK(focused(r) == "new");
        press(r, FGP_BTN_DPAD_UP);
        CHECK(focused(r) == "intro");
        press(r, FGP_BTN_DPAD_UP);
        CHECK(focused(r) == "exit");
        press(r, FGP_BTN_DPAD_DOWN);
        CHECK(focused(r) == "intro");
        const char *order[] = {"new", "load", "options", "credits", "exit", "intro"};
        for (const char *n : order) {
            press(r, FGP_BTN_DPAD_DOWN);
            CHECK(focused(r) == n);
        }
        /* the state JSON carries the harness `focus` alias */
        char *json = nullptr;
        REQUIRE(fgp_debug_state_json(r.ctx, &json) == FGP_OK);
        std::string s = json;
        fgp_free(json);
        CHECK(s.find("\"node\":\"intro\"") != std::string::npos);
    }

    SUBCASE("left and right bump: nav.bump, a nudge, focus stays") {
        r.events.clear();
        r.down(FGP_BTN_DPAD_LEFT);
        r.tick();
        fgp::overlay::OverlayState *ov = fgp::overlay::state(*r.ctx);
        REQUIRE(ov);
        CHECK(ov->frame.nudging(r.t_ms * 1000));
        r.up(FGP_BTN_DPAD_LEFT);
        r.tick();
        press(r, FGP_BTN_DPAD_RIGHT);
        CHECK(focused(r) == "load");
        CHECK(count_events(r.events, "\"event\":\"nav.bump\"") == 2);
        CHECK(count_events(r.events, "\"dir\":\"left\"") == 1);
        CHECK(count_events(r.events, "\"dir\":\"right\"") == 1);
    }

    SUBCASE("A clicks the focused button with the exact pointer sequence") {
        focus::FocusInfo fi;
        REQUIRE(focus::current(*r.ctx, &fi));
        int32_t x, y;
        center(fi.rect, &x, &y);
        r.down(FGP_BTN_SOUTH);
        r.tick();
        fgp_pointer p0 = pointer(r);
        r.up(FGP_BTN_SOUTH);
        r.tick();
        fgp_pointer p1 = pointer(r);
        r.tick();
        fgp_pointer p2 = pointer(r);
        r.tick();
        fgp_pointer p3 = pointer(r);
        r.tick();
        fgp_pointer p4 = pointer(r);
        CHECK(p0.owned == 1);
        CHECK(p0.x == x);
        CHECK(p0.y == y);
        CHECK(p0.buttons == 0);
        CHECK(p1.buttons == 0); /* the first placement: the engine leaves the mouse's button */
        CHECK(p2.buttons == FGP_PTR_LEFT);
        CHECK(p2.x == x);
        CHECK(p3.buttons == 0);
        CHECK(p3.x == x);
        CHECK(p4.buttons == 0);
        CHECK(r.fh.key_events.empty());
        CHECK(focused(r) == "load");
    }

    SUBCASE("B does nothing (declared edge)") {
        r.events.clear();
        for (int i = 0; i < 4; ++i)
            press(r, FGP_BTN_EAST);
        r.run(200);
        CHECK(focused(r) == "load");
        CHECK(r.fh.key_events.empty());
        CHECK(r.fh.performs.empty());
        CHECK(pointer(r).buttons == 0);
        CHECK(count_events(r.events, "\"dir\":\"back\"") == 4);
    }

    SUBCASE("the focus frame is drawn around the plaque in pad mode") {
        press(r, FGP_BTN_DPAD_DOWN);
        focus::FocusInfo fi;
        REQUIRE(focus::current(*r.ctx, &fi));
        CHECK(fi.focus.w > fi.rect.w);
        const fgp_draw_list *dl = fgp_get_draw_list(r.ctx);
        REQUIRE(dl);
        CHECK(dl->cmd_count >= 2);
    }
}

namespace {

/* The engine's Options path: the main-menu window is hidden (not destroyed) while Preferences,
 * an unmapped screen here, runs in its own window; then the menu window is shown again. */
void open_prefs_over_menu(Rig &r) {
    r.fh.find_window(5)->flags |= FGP_WIN_HIDDEN;
    r.fh.screen_tag = "prefs";
    fgp_test::FakeWindow &w = r.fh.add_window(60, {320, 120, 640, 480}, "");
    w.z = -1;
    r.fh.add_element(60, 600, {400, 200, 60, 20}, 501);
    r.fh.add_element(60, 601, {400, 260, 60, 20}, 502);
}

void close_prefs(Rig &r) {
    for (size_t i = 0; i < r.fh.windows.size(); ++i)
        if (r.fh.windows[i].id == 60) {
            r.fh.windows.erase(r.fh.windows.begin() + static_cast<std::ptrdiff_t>(i));
            break;
        }
    r.fh.find_window(5)->flags &= ~static_cast<uint32_t>(FGP_WIN_HIDDEN);
    r.fh.screen_tag = "mainmenu";
}

} // namespace

TEST_CASE("focus: a screen whose window was only hidden gets its focus back (UX §3.6)") {
    Rig r({mainmenu_doc()});
    load_e03(r);
    r.tick();
    REQUIRE(focused(r) == "new");
    press(r, FGP_BTN_DPAD_DOWN);
    press(r, FGP_BTN_DPAD_DOWN);
    REQUIRE(focused(r) == "options");
    focus::FocusInfo fi;
    REQUIRE(focus::current(*r.ctx, &fi));
    const fgp_rect options_rect = fi.rect;

    open_prefs_over_menu(r);
    r.tick();
    CHECK(std::string(focus::mode(*r.ctx)) == "fallback");
    press(r, FGP_BTN_DPAD_DOWN); /* move around Preferences: the pointer leaves the menu */
    CHECK(pointer(r).y > options_rect.y + options_rect.h);

    close_prefs(r);
    r.run(200);
    CHECK(std::string(focus::mode(*r.ctx)) == "graph");
    CHECK(focused(r) == "options");
    REQUIRE(focus::current(*r.ctx, &fi));
    CHECK(fi.depth == 1);
    int32_t x, y;
    center(options_rect, &x, &y);
    fgp_pointer p = pointer(r);
    CHECK(p.x == x); /* the cursor is back on Options */
    CHECK(p.y == y);
    press(r, FGP_BTN_DPAD_DOWN); /* and navigation continues from there */
    CHECK(focused(r) == "credits");

    SUBCASE("a destroyed and re-created menu window is a fresh entry") {
        r.fh.find_window(5)->id = 7; /* the old window is gone, a new one opened */
        r.fh.screen_tag = "prefs";
        r.fh.find_window(7)->flags |= FGP_WIN_HIDDEN;
        r.tick(); /* fallback (nothing mapped) for a tick: the old frame is dropped */
        r.fh.find_window(7)->flags &= ~static_cast<uint32_t>(FGP_WIN_HIDDEN);
        r.fh.screen_tag = "mainmenu";
        r.run(200);
        CHECK(focused(r) == "new"); /* the entry rule, not the memory */
    }
}

namespace {

/* A parent screen with three buttons and a modal popup with OK / Cancel. */
const char *kParent = R"({
  "context": "ui",
  "match": { "screen_tag": "dbox", "window_tag": "main" },
  "entry": "a",
  "fallback_chain": ["a"],
  "nodes": {
    "a": { "bind": { "element": { "code_up": 1 } },
           "edges": { "up": "edge", "down": "b", "left": "edge", "right": "edge" },
           "glyph": { "anchor": "none", "reason": "test" } },
    "b": { "bind": { "element": { "code_up": 2 } },
           "edges": { "up": "a", "down": "c", "left": "edge", "right": "edge" },
           "glyph": { "anchor": "none", "reason": "test" } },
    "c": { "bind": { "element": { "code_up": 3 } },
           "edges": { "up": "b", "down": "edge", "left": "edge", "right": "edge" },
           "glyph": { "anchor": "none", "reason": "test" } }
  },
  "back": "edge"
})";

const char *kPopup = R"({
  "context": "ui",
  "match": { "window_tag": "popup", "modal": true },
  "entry": "cancel",
  "nodes": {
    "ok": { "bind": { "element": { "code_up": 13 } },
            "edges": { "up": "edge", "down": "cancel", "left": "edge", "right": "cancel" },
            "glyph": { "anchor": "none", "reason": "test" } },
    "cancel": { "bind": { "element": { "code_up": 27 } },
            "edges": { "up": "ok", "down": "edge", "left": "ok", "right": "edge" },
            "glyph": { "anchor": "none", "reason": "test" } }
  },
  "back": "cancel"
})";

void parent_window(Rig &r) {
    r.fh.screen_tag = "dbox"; /* a ui context with plain B (the fallback context taps it) */
    r.fh.state.screen_w = 640;
    r.fh.state.screen_h = 480;
    fgp_test::FakeWindow &w = r.fh.add_window(10, {0, 0, 640, 480}, "main");
    w.z = 1;
    for (int i = 0; i < 3; ++i)
        r.fh.add_element(10, 100 + i, {100, 100 + 50 * i, 80, 30}, 1 + i);
}

void open_popup(Rig &r) {
    fgp_test::FakeWindow &w = r.fh.add_window(20, {200, 150, 240, 120}, "popup");
    w.z = 0;
    w.flags = FGP_WIN_MODAL;
    r.fh.add_element(20, 200, {220, 220, 80, 30}, 13);
    r.fh.add_element(20, 201, {340, 220, 80, 30}, 27);
}

void close_popup(Rig &r) {
    for (size_t i = 0; i < r.fh.windows.size(); ++i)
        if (r.fh.windows[i].id == 20) {
            r.fh.windows.erase(r.fh.windows.begin() + static_cast<std::ptrdiff_t>(i));
            return;
        }
}

} // namespace

TEST_CASE("focus: modal push and pop restore focus; the closing press never reaches the parent") {
    Rig r({screens_doc("parent", kParent), screens_doc("popup", kPopup)});
    parent_window(r);
    r.tick();
    REQUIRE(focused(r) == "a");
    press(r, FGP_BTN_DPAD_DOWN);
    REQUIRE(focused(r) == "b");

    open_popup(r);
    r.tick();
    focus::FocusInfo fi;
    REQUIRE(focus::current(*r.ctx, &fi));
    CHECK(fi.depth == 2);
    CHECK(focused(r) == "cancel");
    press(r, FGP_BTN_DPAD_UP);
    CHECK(focused(r) == "ok");

    SUBCASE("held direction: the popup closes mid-hold, the parent does not move") {
        r.down(FGP_BTN_DPAD_DOWN); /* moves to cancel on the popup */
        r.tick();
        CHECK(focused(r) == "cancel");
        close_popup(r);
        r.run(1500); /* long enough for many repeats */
        REQUIRE(focus::current(*r.ctx, &fi));
        CHECK(fi.depth == 1);
        CHECK(focused(r) == "b");
        r.up(FGP_BTN_DPAD_DOWN);
        r.tick();
        press(r, FGP_BTN_DPAD_DOWN); /* a fresh press acts on the parent again */
        CHECK(focused(r) == "c");
    }

    SUBCASE("B on the popup activates its cancel; the parent keeps its focus") {
        r.down(FGP_BTN_EAST);
        r.tick();
        CHECK(focused(r) == "ok"); /* back = activate cancel, focus does not move */
        bool clicked = false;
        for (int i = 0; i < 4; ++i) {
            fgp_pointer p = pointer(r);
            clicked = clicked || (p.buttons == FGP_PTR_LEFT && p.x == 380 && p.y == 235);
            r.tick();
        }
        CHECK(clicked);
        close_popup(r); /* the engine closes it on the release */
        r.run(600);
        r.up(FGP_BTN_EAST);
        r.tick();
        CHECK(focused(r) == "b");
        CHECK(count_events(r.events, "\"dir\":\"back\"") == 0);
    }
}

namespace {

const char *kListScreen = R"({
  "context": "ui",
  "match": { "screen_tag": "lists" },
  "entry": "items[0]",
  "fallback_chain": ["done"],
  "nodes": {
    "items": { "type": "list",
               "bind": { "element": { "code_enter": { "from": 1000, "to": 1009 } } },
               "item_key": "item.pid",
               "empty_fallback": "done",
               "edges": { "up": "edge", "down": "done", "left": "edge", "right": "edge" },
               "glyph": { "anchor": "none", "reason": "test" } },
    "items_down": { "bind": { "scroll_control_of": { "list": "items", "scrolls": "down",
                                                     "element": { "code_up": 336 } } },
                    "glyph": { "anchor": "none", "reason": "test" } },
    "done": { "bind": { "element": { "code_up": 13 } },
              "edges": { "up": "items@memory", "down": "edge", "left": "edge", "right": "edge" },
              "glyph": { "anchor": "none", "reason": "test" } }
  },
  "back": "done",
  "guards": [ { "kind": "reply_set", "list": "items", "tunable": "guard.dialogue_ms" } ]
})";

/* Rows with the given pids; element ids change on every fill (a real refill). */
void fill(Rig &r, const std::vector<int32_t> &pids, int32_t id_base) {
    fgp_test::FakeWindow *w = r.fh.find_window(30);
    w->elements.clear();
    r.fh.int_queries_arg.clear();
    for (size_t i = 0; i < pids.size(); ++i) {
        fgp_test::FakeElement &e =
            r.fh.add_element(30, id_base + static_cast<int32_t>(i),
                             {50, 50 + 20 * static_cast<int32_t>(i), 200, 18}, -1);
        e.code_enter = 1000 + static_cast<int32_t>(i);
        r.fh.int_queries_arg[{"item.pid", e.code_enter}] = pids[i];
    }
    r.fh.add_element(30, 900, {50, 400, 60, 20}, 13);
    r.fh.add_element(30, 901, {260, 120, 16, 16}, 336);
}

} // namespace

TEST_CASE("focus: list identity survives a refill; the visible end scrolls; the true end edges") {
    Rig r({screens_doc("lists", kListScreen)});
    r.fh.screen_tag = "lists";
    r.fh.add_window(30, {0, 0, 640, 480}, "inv");
    fill(r, {50, 51, 52, 53}, 100);
    r.tick();
    REQUIRE(focused(r) == "items");
    r.run(500); /* past the reply guard */
    press(r, FGP_BTN_DPAD_DOWN);
    press(r, FGP_BTN_DPAD_DOWN);
    REQUIRE(focused_item(r) == 2);

    SUBCASE("refill: the focused pid moves up a row, focus follows it") {
        fill(r, {51, 52, 53}, 200);
        r.tick();
        CHECK(focused(r) == "items");
        CHECK(focused_item(r) == 1);
        focus::FocusInfo fi;
        REQUIRE(focus::current(*r.ctx, &fi));
        CHECK(fi.identity == 52);
    }
    SUBCASE("the focused pid disappears: focus clamps to its row") {
        fill(r, {50, 51}, 300);
        r.tick();
        CHECK(focused_item(r) == 1);
    }
    SUBCASE("emptied list goes to its empty_fallback") {
        fill(r, {}, 400);
        r.tick();
        CHECK(focused(r) == "done");
    }
    SUBCASE("the reply-set guard ignores A after the identity set changes") {
        fill(r, {60, 61, 62, 63}, 500);
        r.tick();
        press(r, FGP_BTN_SOUTH);
        r.run(100);
        bool clicked = false;
        for (int i = 0; i < 5; ++i) {
            r.tick();
            clicked = clicked || pointer(r).buttons != 0;
        }
        CHECK_FALSE(clicked);
        r.run(400);
        press(r, FGP_BTN_SOUTH);
        for (int i = 0; i < 5 && !clicked; ++i) {
            clicked = pointer(r).buttons != 0;
            r.tick();
        }
        CHECK(clicked);
    }
    SUBCASE("down at the last visible row clicks the scroll arrow and stays") {
        press(r, FGP_BTN_DPAD_DOWN); /* row 3 */
        REQUIRE(focused_item(r) == 3);
        r.down(FGP_BTN_DPAD_DOWN);
        r.tick();
        bool arrow = false;
        for (int i = 0; i < 4; ++i) {
            fgp_pointer p = pointer(r);
            arrow = arrow || (p.buttons == FGP_PTR_LEFT && p.x == 268 && p.y == 128);
            r.up(FGP_BTN_DPAD_DOWN);
            r.tick();
        }
        CHECK(arrow);
        CHECK(focused(r) == "items");
        CHECK(focused_item(r) == 3);
        /* the scroll changed nothing (same pids): the next press takes the declared edge */
        press(r, FGP_BTN_DPAD_DOWN);
        r.run(100);
        CHECK(focused(r) == "done");
        press(r, FGP_BTN_DPAD_UP); /* items@memory */
        CHECK(focused(r) == "items");
        CHECK(focused_item(r) == 3);
    }
}

TEST_CASE("focus: resume from mouse focuses the element under the cursor") {
    Rig r({mainmenu_doc()});
    load_e03(r);
    r.fh.int_queries["saves.exist"] = 1;
    r.tick();
    press(r, FGP_BTN_DPAD_DOWN); /* first pad input: no resume, just moves */
    REQUIRE(focused(r) == "options");
    fgp_notify(r.ctx, FGP_N_MOUSE_BUTTON, 1, nullptr);
    r.tick();
    REQUIRE(fgp::pointer::input_mode(*r.ctx) == fgp::pointer::InputMode::Mouse);
    /* the user puts the real mouse on Intro (code_up 105) */
    int32_t x = -1, y = -1;
    for (const fgp_test::FakeWindow &w : r.fh.windows)
        for (const fgp_test::FakeElement &e : w.elements)
            if (w.tag == "mainmenu" && e.code_up == 105)
                center(e.rect, &x, &y);
    REQUIRE(x >= 0);
    r.fh.state.cursor_x = x;
    r.fh.state.cursor_y = y;
    r.tick();
    press(r, FGP_BTN_DPAD_DOWN); /* the takeover press resumes and is swallowed */
    CHECK(focused(r) == "intro");
    press(r, FGP_BTN_DPAD_DOWN);
    CHECK(focused(r) == "new");

    SUBCASE("cursor over nothing: focus stays where it was") {
        fgp_notify(r.ctx, FGP_N_MOUSE_BUTTON, 1, nullptr);
        r.fh.state.cursor_x = 5;
        r.fh.state.cursor_y = 5;
        r.tick();
        press(r, FGP_BTN_DPAD_DOWN);
        CHECK(focused(r) == "load");
    }
}

namespace {

const char *kRegions = R"({
  "context": "ui",
  "match": { "screen_tag": "regions" },
  "entry": "l1",
  "regions": [ { "id": "left", "nodes": ["l1", "l2"] },
               { "id": "right", "nodes": ["r1", "qty"], "entry": "qty" } ],
  "nodes": {
    "l1": { "bind": { "element": { "code_up": 1 } },
            "edges": { "up": "wrap", "down": "l2", "left": "edge", "right": "right@memory" },
            "glyph": { "anchor": "none", "reason": "test" } },
    "l2": { "bind": { "element": { "code_up": 2 } },
            "edges": { "up": "l1", "down": "wrap", "left": "edge", "right": "computed" },
            "glyph": { "anchor": "none", "reason": "test" } },
    "r1": { "bind": { "element": { "code_up": 3 } },
            "edges": { "up": "edge", "down": "qty", "left": "left@memory", "right": "edge" },
            "glyph": { "anchor": "none", "reason": "test" } },
    "qty": { "type": "adjuster", "bind": { "element": { "code_up": 4 } },
             "inc": "key:plus", "dec": "key:minus",
             "edges": { "up": "r1", "down": "edge", "left": "adjust:-1", "right": "adjust:+1",
                        "page_up": "adjust:+10", "page_down": "adjust:-10" },
             "glyph": { "anchor": "none", "reason": "test" } }
  },
  "back": "edge"
})";

} // namespace

TEST_CASE("focus: regions (LB/RB) with memory, wrap, computed, adjusters") {
    Rig r({screens_doc("regions", kRegions)});
    r.fh.keys["plus"] = 43;
    r.fh.keys["minus"] = 45;
    r.fh.screen_tag = "regions";
    r.fh.add_window(40, {0, 0, 640, 480}, "w");
    r.fh.add_element(40, 1, {50, 50, 80, 30}, 1);
    r.fh.add_element(40, 2, {50, 150, 80, 30}, 2);
    r.fh.add_element(40, 3, {300, 50, 80, 30}, 3);
    r.fh.add_element(40, 4, {300, 150, 80, 30}, 4);
    r.tick();
    REQUIRE(focused(r) == "l1");
    press(r, FGP_BTN_RSHOULDER); /* RB: the right region, no memory -> its entry */
    CHECK(focused(r) == "qty");
    press(r, FGP_BTN_DPAD_RIGHT); /* adjust +1 */
    press(r, FGP_BTN_DPAD_LEFT);  /* adjust -1 */
    CHECK(focused(r) == "qty");
    REQUIRE(r.fh.key_events.size() == 4);
    CHECK(r.fh.key_events[0].key == 43);
    CHECK(r.fh.key_events[2].key == 45);
    r.fh.key_events.clear();
    press(r, FGP_BTN_DPAD_UP);
    CHECK(focused(r) == "r1");
    press(r, FGP_BTN_LSHOULDER); /* LB: back to the left region, remembered l1 */
    CHECK(focused(r) == "l1");
    press(r, FGP_BTN_DPAD_DOWN);
    press(r, FGP_BTN_DPAD_DOWN); /* wrap within the region */
    CHECK(focused(r) == "l1");
    press(r, FGP_BTN_DPAD_RIGHT); /* right@memory -> r1 */
    CHECK(focused(r) == "r1");
    press(r, FGP_BTN_DPAD_LEFT); /* left@memory -> l1 */
    CHECK(focused(r) == "l1");
    press(r, FGP_BTN_DPAD_DOWN);
    /* computed from l2: its ring is its region ("left"); nothing of it lies to the right, so
       the next member in ring order */
    press(r, FGP_BTN_DPAD_RIGHT);
    CHECK(focused(r) == "l1");
}

namespace {

/* The ladder's part of the state JSON (modules.focus.fallback), or "" when absent. */
std::string fallback_json(Rig &r) {
    char *json = nullptr;
    REQUIRE(fgp_debug_state_json(r.ctx, &json) == FGP_OK);
    std::string s = json;
    fgp_free(json);
    size_t at = s.find("\"fallback\":{");
    return at == std::string::npos ? std::string() : s.substr(at, s.find('}', at) - at + 1);
}

std::vector<int32_t> key_downs(Rig &r) {
    std::vector<int32_t> out;
    for (const fgp_test::KeyEvent &k : r.fh.key_events)
        if (k.down)
            out.push_back(k.key);
    return out;
}

/* Every pointer state over a few ticks: true when a left (or right) press happened at x, y. */
bool pressed_at(Rig &r, uint32_t button, int32_t x, int32_t y, int ticks = 6) {
    bool hit = false;
    for (int i = 0; i < ticks; ++i) {
        fgp_pointer p = pointer(r);
        hit = hit || (p.buttons == button && p.x == x && p.y == y);
        r.tick();
    }
    return hit;
}

/* The hud's glyph atlas (image 2) drawn as a glyph at the top-left corner of `r`. */
bool draws_badge_at(Rig &r, const fgp_rect &at) {
    const fgp_draw_list &dl = *fgp_get_draw_list(r.ctx);
    for (int i = 0; i < dl.cmd_count; ++i) {
        const fgp_draw_cmd &c = dl.cmds[i];
        if (c.op == FGP_DRAW_GLYPH && c.image_id == 2 && c.rect.x < at.x && c.rect.y < at.y &&
            c.rect.x + c.rect.w > at.x && c.rect.y + c.rect.h > at.y)
            return true;
    }
    return false;
}

} // namespace

TEST_CASE("focus: fallback rung 1, geometric over the window's buttons") {
    Rig r;
    r.fh.keys["arrow_up"] = 200;
    r.fh.keys["arrow_down"] = 208;
    r.fh.screen_tag = "mystery";
    r.fh.add_window(50, {0, 0, 640, 480}, "");
    r.fh.add_element(50, 1, {100, 100, 60, 20}, 11);
    r.fh.add_element(50, 2, {200, 100, 60, 20}, 12);
    r.fh.add_element(50, 3, {100, 200, 60, 20}, 13);
    r.fh.add_element(50, 4, {0, 0, 640, 480}, 14); /* catch-all background button */
    r.tick();
    CHECK(std::string(focus::mode(*r.ctx)) == "fallback");
    focus::FocusInfo fi;
    REQUIRE(focus::current(*r.ctx, &fi));
    CHECK(fi.fallback);
    CHECK(fi.rung == 1);
    CHECK(fi.rect.x == 100);
    CHECK(fi.rect.y == 100);
    /* landing on the ladder: one toast, before any use */
    CHECK(count_events(r.events, "\"event\":\"toast\"") == 1);
    CHECK(count_events(r.events, "not mapped for gamepad yet") == 1);
    r.events.clear();
    press(r, FGP_BTN_DPAD_RIGHT);
    REQUIRE(focus::current(*r.ctx, &fi));
    CHECK(fi.rect.x == 200);
    press(r, FGP_BTN_DPAD_DOWN); /* nearest in the half-plane below */
    REQUIRE(focus::current(*r.ctx, &fi));
    CHECK(fi.rect.y == 200);
    press(r, FGP_BTN_DPAD_DOWN); /* nothing below: the arrow key */
    REQUIRE(r.fh.key_events.size() == 2);
    CHECK(r.fh.key_events[0].key == 208);
    press(r, FGP_BTN_RSHOULDER); /* RB cycles every element in reading order */
    REQUIRE(focus::current(*r.ctx, &fi));
    CHECK(fi.rect.x == 100);
    CHECK(fi.rect.y == 100);
    for (int i = 0; i < 3; ++i) /* three stops: the background is never one */
        press(r, FGP_BTN_RSHOULDER);
    REQUIRE(focus::current(*r.ctx, &fi));
    CHECK(fi.rect.x == 100);
    CHECK(fi.rect.y == 100);
    r.fh.key_events.clear();
    press(r, FGP_BTN_EAST); /* B -> Escape */
    REQUIRE(r.fh.key_events.size() == 2);
    CHECK(r.fh.key_events[0].key == bindtest::kEscape);
    CHECK(count_events(r.events, "\"event\":\"nav.fallback_used\"") >= 4);
    CHECK(count_events(r.events, "\"event\":\"toast\"") == 0); /* once per signature */

    SUBCASE("A clicks the focused element's centre") {
        CHECK(pressed_at(r, 0, 130, 110, 1)); /* resting on it */
        r.down(FGP_BTN_SOUTH);
        r.tick();
        r.up(FGP_BTN_SOUTH);
        CHECK(pressed_at(r, FGP_PTR_LEFT, 130, 110));
    }
    SUBCASE("the focused control wears the A badge at its top-left corner, no hint line") {
        const std::string fb = fallback_json(r);
        CHECK(fb.find("\"rung\":1") != std::string::npos);
        CHECK(fb.find("\"area\":false") != std::string::npos);
        CHECK(fb.find("\"hint\"") == std::string::npos);
        REQUIRE(focus::current(*r.ctx, &fi));
        CHECK(draws_badge_at(r, fi.rect));
        r.run(3000);
        CHECK(draws_badge_at(r, fi.rect));
    }
    SUBCASE("no elements: the cell grid, starting at the centre") {
        r.fh.find_window(50)->elements.clear();
        r.tick();
        REQUIRE(focus::current(*r.ctx, &fi));
        CHECK(fi.rung == 3);
        CHECK(fi.rect.w > 0);
        int32_t x, y;
        center(fi.rect, &x, &y);
        CHECK(std::abs(x - 320) <= fi.rect.w); /* the centre cell */
        CHECK(std::abs(y - 240) <= fi.rect.h);
        r.fh.key_events.clear();
        press(r, FGP_BTN_DPAD_UP); /* a cell up: no key */
        CHECK(r.fh.key_events.empty());
    }
}

/* The Load screen's shape (fo2, E03 visitor): a slot list that reads the mouse position and
 * covers 26 % of the window, two scroll arrows, Done and Cancel. */
TEST_CASE("focus: fallback areas: a list that reads the mouse gets the D-pad as keys") {
    Rig r;
    r.fh.keys["arrow_up"] = 200;
    r.fh.keys["arrow_down"] = 208;
    r.fh.keys["arrow_right"] = 205;
    r.fh.screen_tag = "saveload";
    r.fh.add_window(7, {320, 120, 640, 480}, "").flags = FGP_WIN_MODAL;
    r.fh.add_element(7, 21, {375, 207, 230, 348}, 502); /* the slot list */
    r.fh.add_element(7, 20, {355, 192, 11, 14}, 503);   /* scroll down */
    r.fh.add_element(7, 19, {355, 178, 11, 14}, 505);   /* scroll up */
    r.fh.add_element(7, 18, {815, 469, 15, 16}, 501);   /* Cancel */
    r.fh.add_element(7, 17, {711, 469, 15, 16}, 500);   /* Done */
    r.fh.add_element(7, 16, {320, 120, 640, 470}, 0);   /* a background over 90 %: never focused */
    r.tick();
    focus::FocusInfo fi;
    REQUIRE(focus::current(*r.ctx, &fi));
    CHECK(fi.rung == 1);
    CHECK(fi.rect.x == 375); /* entry: the area */
    CHECK(fallback_json(r).find("\"area\":true") != std::string::npos);
    CHECK(fallback_json(r).find("\"elements\":5") != std::string::npos);
    r.events.clear();
    r.fh.key_events.clear();
    press(r, FGP_BTN_DPAD_DOWN); /* the list's own key: the selection moves */
    press(r, FGP_BTN_DPAD_RIGHT);
    CHECK(key_downs(r) == std::vector<int32_t>{208, 205});
    REQUIRE(focus::current(*r.ctx, &fi));
    CHECK(fi.rect.x == 375); /* the D-pad never leaves an area */
    CHECK(count_events(r.events, "\"rung\":2") == 2);
    r.fh.key_events.clear();
    r.down(FGP_BTN_SOUTH);
    r.tick();
    r.up(FGP_BTN_SOUTH);
    CHECK_FALSE(pressed_at(r, FGP_PTR_LEFT, 490, 381)); /* A is Enter, not a click */
    CHECK(key_downs(r) == std::vector<int32_t>{bindtest::kReturn});
    CHECK(fallback_json(r).find("\"area\":true") != std::string::npos);

    SUBCASE("RB leaves the area; the D-pad is geometric again") {
        press(r, FGP_BTN_RSHOULDER); /* reading order: up, down, list, Done, Cancel */
        REQUIRE(focus::current(*r.ctx, &fi));
        CHECK(fi.rect.x == 711);
        CHECK(fallback_json(r).find("\"area\":false") != std::string::npos);
        r.fh.key_events.clear();
        press(r, FGP_BTN_DPAD_RIGHT);
        REQUIRE(focus::current(*r.ctx, &fi));
        CHECK(fi.rect.x == 815);
        CHECK(r.fh.key_events.empty());
        press(r, FGP_BTN_LSHOULDER);
        press(r, FGP_BTN_LSHOULDER);
        REQUIRE(focus::current(*r.ctx, &fi));
        CHECK(fi.rect.x == 375);
    }
    SUBCASE("focus memory per signature beats the area entry") {
        press(r, FGP_BTN_LSHOULDER); /* the scroll-down arrow */
        REQUIRE(focus::current(*r.ctx, &fi));
        CHECK(fi.rect.y == 192);
        r.fh.screen_tag = "mainmenu"; /* leave the UI scope for a tick: another signature */
        fgp_test::FakeWindow saved = *r.fh.find_window(7);
        r.fh.windows.clear();
        r.tick();
        r.fh.windows.push_back(saved);
        r.fh.screen_tag = "saveload";
        r.tick();
        REQUIRE(focus::current(*r.ctx, &fi));
        CHECK(fi.rect.y == 192);
    }
    SUBCASE("fallback.area_max_pct below the list's share: it is a background again") {
        REQUIRE(fgp_tunable_set(r.ctx, "fallback.area_max_pct", 20) == FGP_OK);
        r.tick();
        CHECK(fallback_json(r).find("\"elements\":4") != std::string::npos);
    }
}

TEST_CASE("focus: fallback rung 2, keys only (no elements, cell grid off)") {
    Rig r;
    const char *names[] = {"arrow_up",  "arrow_down", "arrow_left", "arrow_right", "page_up",
                           "page_down", "1",          "2",          "3",           "4",
                           "5",         "6",          "7",          "8",           "9"};
    int32_t code = 300;
    for (const char *n : names)
        r.fh.keys[n] = code++;
    REQUIRE(fgp_tunable_set(r.ctx, "fallback.cell_grid", 0) == FGP_OK);
    r.fh.screen_tag = "mystery";
    r.fh.add_window(50, {0, 0, 300, 200}, "");
    r.tick();
    CHECK(std::string(focus::mode(*r.ctx)) == "fallback");
    CHECK(fallback_json(r).find("\"rung\":2") != std::string::npos);
    r.events.clear();
    press(r, FGP_BTN_DPAD_UP);
    press(r, FGP_BTN_DPAD_DOWN);
    press(r, FGP_BTN_DPAD_LEFT);
    press(r, FGP_BTN_DPAD_RIGHT);
    CHECK(key_downs(r) == std::vector<int32_t>{300, 301, 302, 303});
    r.fh.key_events.clear();
    press(r, FGP_BTN_SOUTH); /* A -> Enter */
    press(r, FGP_BTN_START); /* Menu -> Enter */
    r.pad.axes[FGP_AXIS_LT] = 1.0f;
    r.tick();
    r.pad.axes[FGP_AXIS_LT] = 0;
    r.tick();
    r.pad.axes[FGP_AXIS_RT] = 1.0f;
    r.tick();
    r.pad.axes[FGP_AXIS_RT] = 0;
    r.tick();
    CHECK(key_downs(r) ==
          std::vector<int32_t>{bindtest::kReturn, bindtest::kReturn, 304, 305}); /* PgUp/PgDn */
    r.fh.key_events.clear();
    for (int i = 0; i < 10; ++i) /* X steps through the digits 1..9 and wraps */
        press(r, FGP_BTN_WEST);
    CHECK(key_downs(r) == std::vector<int32_t>{306, 307, 308, 309, 310, 311, 312, 313, 314, 306});
    r.fh.key_events.clear();
    press(r, FGP_BTN_EAST); /* B -> Escape */
    CHECK(key_downs(r) == std::vector<int32_t>{bindtest::kEscape});
    CHECK(fallback_json(r).find("\"rung\":2") != std::string::npos);
    /* every use is reported with the rung and the screen signature: size and code hash (the
     * fallback context binds Menu to key:return itself, so that press is not a ladder use) */
    CHECK(count_events(r.events, "\"event\":\"nav.fallback_used\",\"rung\":2,"
                                 "\"signature\":\"300x200:") == 18);
}

TEST_CASE("focus: fallback rung 3, the cell grid: clicks, right-clicks, border keys, memory") {
    Rig r;
    r.fh.keys["arrow_left"] = 203;
    r.fh.screen_tag = "mystery";
    r.fh.add_window(50, {100, 100, 480, 240}, ""); /* 10 x 5 cells of 48 px */
    r.tick();
    focus::FocusInfo fi;
    REQUIRE(focus::current(*r.ctx, &fi));
    CHECK(fi.rung == 3);
    CHECK(fi.rect.w == 48);
    CHECK(fi.rect.h == 48);
    CHECK(fi.rect.x == 100 + 5 * 48); /* col 5 of 10, row 2 of 5 */
    CHECK(fi.rect.y == 100 + 2 * 48);
    r.fh.key_events.clear();
    press(r, FGP_BTN_DPAD_LEFT);
    press(r, FGP_BTN_DPAD_UP);
    REQUIRE(focus::current(*r.ctx, &fi));
    CHECK(fi.rect.x == 100 + 4 * 48);
    CHECK(fi.rect.y == 100 + 1 * 48);
    CHECK(r.fh.key_events.empty());
    r.down(FGP_BTN_SOUTH); /* A clicks the cell centre */
    r.tick();
    r.up(FGP_BTN_SOUTH);
    CHECK(pressed_at(r, FGP_PTR_LEFT, 100 + 4 * 48 + 24, 100 + 48 + 24));
    r.down(FGP_BTN_NORTH); /* Y right-clicks it */
    r.tick();
    r.up(FGP_BTN_NORTH);
    CHECK(pressed_at(r, FGP_PTR_RIGHT, 100 + 4 * 48 + 24, 100 + 48 + 24));
    for (int i = 0; i < 4; ++i)
        press(r, FGP_BTN_DPAD_LEFT);
    REQUIRE(focus::current(*r.ctx, &fi));
    CHECK(fi.rect.x == 100);
    CHECK(r.fh.key_events.empty());
    press(r, FGP_BTN_DPAD_LEFT); /* past the border: the arrow key */
    CHECK(key_downs(r) == std::vector<int32_t>{203});
    CHECK(fallback_json(r).find("\"rung\":3") != std::string::npos);

    /* the last cell is remembered per signature */
    fgp_test::FakeWindow saved = *r.fh.find_window(50);
    r.fh.windows.clear();
    r.fh.add_window(60, {0, 0, 200, 200}, ""); /* another screen */
    r.tick();
    REQUIRE(focus::current(*r.ctx, &fi));
    CHECK(fi.rect.x == 100); /* its own centre: col 2, row 2 of 4 x 4 */
    CHECK(fi.rect.y == 100);
    r.fh.windows.clear();
    r.fh.windows.push_back(saved);
    r.tick();
    REQUIRE(focus::current(*r.ctx, &fi));
    CHECK(fi.rect.x == 100);
    CHECK(fi.rect.y == 100 + 48);

    SUBCASE("fallback.cell_grid off: keys instead") {
        REQUIRE(fgp_tunable_set(r.ctx, "fallback.cell_grid", 0) == FGP_OK);
        r.tick();
        CHECK(fallback_json(r).find("\"rung\":2") != std::string::npos);
    }
}

TEST_CASE("focus: fallback Escape guarantee") {
    SUBCASE("the fallback context: hold B 1 s sends Escape") {
        Rig r;
        r.fh.screen_tag = "mystery";
        r.fh.add_window(50, {0, 0, 640, 480}, "");
        r.fh.add_element(50, 1, {100, 100, 60, 20}, 11);
        r.tick();
        CHECK(r.top() == "fallback");
        r.fh.key_events.clear();
        r.down(FGP_BTN_EAST);
        r.run(1100);
        CHECK(r.key_downs(bindtest::kEscape) == 1);
        r.up(FGP_BTN_EAST);
        r.run(100);
        CHECK(r.key_downs(bindtest::kEscape) == 1); /* the hold, not also the tap */
    }
    SUBCASE("an ungraphed screen of a known context (Preferences): B sends Escape") {
        Rig r;
        r.fh.screen_tag = "prefs";
        r.fh.add_window(50, {320, 120, 640, 480}, "").flags = FGP_WIN_MODAL;
        r.fh.add_element(50, 1, {704, 158, 240, 23}, 526);
        r.tick();
        CHECK(r.top() == "prefs");
        CHECK(std::string(focus::mode(*r.ctx)) == "fallback");
        r.fh.key_events.clear();
        press(r, FGP_BTN_EAST);
        CHECK(r.key_downs(bindtest::kEscape) == 1);
    }
}

/* Confirm boxes enter on the safe button (a stray A must never confirm), whatever focus memory
 * says. The quit confirm's shape (fo2 dbox): a 302x127 modal, Yes = 500 left, No = 501 right. */
TEST_CASE("focus: fallback confirm boxes enter on the safe button") {
    Rig r;
    r.fh.state.screen_w = 1280; /* the 720p layout the box was dumped in */
    r.fh.state.screen_h = 720;
    r.fh.screen_tag = "dialogbox";
    auto open_box = [&r](bool modal) {
        r.fh.windows.clear();
        r.fh.add_window(9, {489, 237, 302, 127}, "").flags = modal ? FGP_WIN_MODAL : 0;
        r.fh.add_element(9, 11, {539, 339, 15, 16}, 500); /* Yes */
        r.fh.add_element(9, 12, {671, 339, 15, 16}, 501); /* No */
    };
    auto close_box = [&r]() {
        r.fh.windows.clear();
        r.fh.add_window(1, {0, 0, 640, 480}, ""); /* something else for a tick */
        r.fh.add_element(1, 1, {10, 10, 20, 20}, 1);
        r.tick();
    };
    focus::FocusInfo fi;

    SUBCASE("two buttons in a modal box: the rightmost, even after Yes was focused") {
        open_box(true);
        r.tick();
        REQUIRE(focus::current(*r.ctx, &fi));
        CHECK(fi.rect.x == 671);
        press(r, FGP_BTN_DPAD_LEFT); /* Yes; remembered for this signature */
        REQUIRE(focus::current(*r.ctx, &fi));
        CHECK(fi.rect.x == 539);
        close_box();
        open_box(true);
        r.tick();
        REQUIRE(focus::current(*r.ctx, &fi));
        CHECK(fi.rect.x == 671);
        /* A right away presses No */
        r.down(FGP_BTN_SOUTH);
        r.tick();
        r.up(FGP_BTN_SOUTH);
        CHECK(pressed_at(r, FGP_PTR_LEFT, 678, 347));
    }
    SUBCASE("the button carrying the Escape key wins, wherever it is") {
        r.fh.windows.clear();
        r.fh.add_window(9, {100, 100, 400, 200}, "").flags = FGP_WIN_MODAL;
        r.fh.add_element(9, 11, {120, 250, 40, 20},
                         510); /* not 500: the shipped dbox graph owns real boxes */
        r.fh.add_element(9, 12, {220, 250, 40, 20}, bindtest::kEscape); /* Cancel */
        r.fh.add_element(9, 13, {320, 250, 40, 20}, 502);
        r.tick();
        REQUIRE(focus::current(*r.ctx, &fi));
        CHECK(fi.rect.x == 220);
        press(r, FGP_BTN_DPAD_RIGHT);
        close_box();
        r.fh.windows.clear();
        r.fh.add_window(9, {100, 100, 400, 200}, "").flags = FGP_WIN_MODAL;
        r.fh.add_element(9, 11, {120, 250, 40, 20},
                         510); /* not 500: the shipped dbox graph owns real boxes */
        r.fh.add_element(9, 12, {220, 250, 40, 20}, bindtest::kEscape);
        r.fh.add_element(9, 13, {320, 250, 40, 20}, 502);
        r.tick();
        REQUIRE(focus::current(*r.ctx, &fi));
        CHECK(fi.rect.x == 220);
    }
    SUBCASE("not a confirm box: a non-modal pair keeps reading order and memory") {
        open_box(false);
        r.tick();
        REQUIRE(focus::current(*r.ctx, &fi));
        CHECK(fi.rect.x == 539);
        press(r, FGP_BTN_DPAD_RIGHT);
        close_box();
        open_box(false);
        r.tick();
        REQUIRE(focus::current(*r.ctx, &fi));
        CHECK(fi.rect.x == 671); /* remembered */
    }
}

TEST_CASE("focus: fallback: no toast while nothing is on screen") {
    Rig r; /* no windows, no screen tag: the fallback context with an empty scope */
    r.run(100);
    CHECK(count_events(r.events, "\"event\":\"toast\"") == 0);
    r.fh.screen_tag = "mystery";
    r.fh.add_window(50, {0, 0, 200, 100}, "");
    r.fh.add_element(50, 1, {10, 10, 20, 20}, 11);
    r.tick();
    CHECK(count_events(r.events, "\"event\":\"toast\"") == 1);
}

TEST_CASE("focus: fallback signature: window size plus the sorted element codes") {
    auto sig = [](std::vector<std::pair<int32_t, int32_t>> els, int32_t w) {
        Rig r;
        r.fh.screen_tag = "mystery";
        r.fh.add_window(50, {0, 0, w, 100}, "");
        for (const auto &e : els)
            r.fh.add_element(50, e.first, {10 * e.first, 10, 8, 8}, e.second);
        r.tick();
        const std::string fb = fallback_json(r);
        const size_t at = fb.find("\"signature\":\"") + 13;
        return fb.substr(at, fb.find('"', at) - at);
    };
    const std::string a = sig({{1, 11}, {2, 12}}, 200);
    CHECK(a.rfind("200x100:", 0) == 0);
    CHECK(a.size() == 16);
    CHECK(sig({{1, 12}, {2, 11}}, 200) == a); /* order does not matter */
    CHECK(sig({{1, 11}, {2, 13}}, 200) != a); /* codes do */
    CHECK(sig({{1, 11}, {2, 12}}, 201) != a); /* and so does the size */
}

TEST_CASE("focus: shipped main-menu graphs (D01) on the E03 snapshot: entry, six Downs wrap") {
    Rig r; /* embedded data only */
    load_e03(r);
    r.tick();
    REQUIRE(focused(r) == "new");
    for (int i = 0; i < 6; ++i)
        press(r, FGP_BTN_DPAD_DOWN);
    CHECK(focused(r) == "new");
    press(r, FGP_BTN_DPAD_LEFT);
    CHECK(focused(r) == "new");
}
