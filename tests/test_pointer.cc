/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Pointer driver and input-mode arbiter (L08), driven through FakeHost. */

#include "doctest.h"

#include "core/ctx_internal.h"
#include "fake_host/fake_host.h"
#include "fallout_gamepad/fallout_gamepad.h"
#include "pointer/arbiter.h"
#include "pointer/driver.h"

#include <cstring>
#include <string>
#include <vector>

using namespace fgp_test;
namespace ptr = fgp::pointer;

namespace {

struct Poll {
    uint32_t owned;
    int32_t x, y;
    uint32_t buttons;
    bool operator==(const Poll &o) const {
        return owned == o.owned && (owned == 0 || (x == o.x && y == o.y && buttons == o.buttons));
    }
};

doctest::String toString(const Poll &p) {
    std::string s = "{owned " + std::to_string(p.owned) + ", " + std::to_string(p.x) + "," +
                    std::to_string(p.y) + ", buttons " + std::to_string(p.buttons) + "}";
    return doctest::String(s.c_str());
}

/* One FakeHost-backed context. poll() is one engine frame: fgp_tick, then the engine's mouse
   poll reads fgp_get_pointer and (when owned) its cursor lands where the library put it. */
struct Rig {
    FakeHost fh;
    fgp_ctx *ctx = nullptr;
    uint64_t now = 0;
    fgp_device_state pad{};

    Rig() {
        fh.state.screen_w = 640;
        fh.state.screen_h = 480;
        fh.state.cursor_x = 320;
        fh.state.cursor_y = 240;
        fgp_host h = fh.host();
        fgp_init init;
        fgp_init_defaults(&init);
        init.profile = "fo2";
        ctx = fgp_create(&h, &init);
        REQUIRE(ctx);
        pad.struct_size = sizeof pad;
        pad.connected = 1;
        feed();
    }
    ~Rig() { fgp_destroy(ctx); }

    void feed() { fgp_feed_device(ctx, 0, &pad); }

    Poll poll() {
        now += 16000;
        fgp_tick(ctx, now);
        fgp_pointer p;
        std::memset(&p, 0, sizeof p);
        p.struct_size = sizeof p;
        fgp_get_pointer(ctx, &p);
        if (p.owned) {
            fh.state.cursor_x = p.x;
            fh.state.cursor_y = p.y;
        }
        return Poll{p.owned, p.x, p.y, p.buttons};
    }

    void polls(int n) {
        for (int i = 0; i < n; ++i)
            poll();
    }

    /* A tap of A: one poll down, one poll up. Leaves the context in pad mode. */
    void tap_a() {
        pad.buttons |= 1u << FGP_BTN_SOUTH;
        feed();
        poll();
        pad.buttons &= ~(1u << FGP_BTN_SOUTH);
        feed();
        poll();
    }

    void stick(float lx, float ly) {
        pad.axes[FGP_AXIS_LX] = lx;
        pad.axes[FGP_AXIS_LY] = ly;
        feed();
    }

    void notify(fgp_notify_kind k, int32_t a = 0) { fgp_notify(ctx, k, a, nullptr); }

    ptr::InputMode mode() { return ptr::input_mode(*ctx); }
};

constexpr uint32_t L = FGP_PTR_LEFT;
constexpr uint32_t R = FGP_PTR_RIGHT;

} // namespace

TEST_CASE("pointer: starts in mouse mode, unowned, and refuses requests") {
    Rig r;
    CHECK(r.mode() == ptr::InputMode::Mouse);
    CHECK(r.poll() == Poll{0, 0, 0, 0});
    CHECK_FALSE(ptr::click(*r.ctx, 10, 10));
    CHECK_FALSE(ptr::place(*r.ctx, 10, 10));
    CHECK(r.poll().owned == 0);
    CHECK(r.fh.warps.empty());
}

TEST_CASE("pointer: exact per-poll sequence of a click") {
    Rig r;
    r.tap_a();
    REQUIRE(r.mode() == ptr::InputMode::Pad);
    CHECK(r.poll().owned == 0); /* nothing placed yet: the engine keeps its own mouse */

    REQUIRE(ptr::click(*r.ctx, 100, 50));
    std::vector<Poll> seq;
    for (int i = 0; i < 6; ++i)
        seq.push_back(r.poll());
    CHECK(seq[0] == Poll{1, 100, 50, 0}); /* move: the engine leaves what it hovered */
    CHECK(seq[1] == Poll{1, 100, 50, 0}); /* click_leave_polls: hover/enter */
    CHECK(seq[2] == Poll{1, 100, 50, L}); /* down */
    CHECK(seq[3] == Poll{1, 100, 50, 0}); /* up */
    CHECK(seq[4] == Poll{1, 100, 50, 0}); /* stays at the focus point */
    CHECK(seq[5] == Poll{1, 100, 50, 0});
    CHECK_FALSE(ptr::busy(*r.ctx));
    REQUIRE(r.fh.warps.size() == 1); /* OS cursor mirrored once, on the move */
    CHECK(r.fh.warps[0].x == 100);
    CHECK(r.fh.warps[0].y == 50);

    /* A second click on the spot the engine already has: no leave poll. */
    REQUIRE(ptr::click(*r.ctx, 100, 50));
    seq.clear();
    for (int i = 0; i < 3; ++i)
        seq.push_back(r.poll());
    CHECK(seq[0] == Poll{1, 100, 50, 0});
    CHECK(seq[1] == Poll{1, 100, 50, L});
    CHECK(seq[2] == Poll{1, 100, 50, 0});
}

TEST_CASE("pointer: a click on the spot placed in the same tick still waits the leave poll") {
    Rig r;
    r.tap_a();
    REQUIRE(ptr::place(*r.ctx, 30, 40));
    r.poll();
    /* The engine saw (30, 40); place elsewhere and click there before the next poll. */
    REQUIRE(ptr::place(*r.ctx, 300, 200));
    REQUIRE(ptr::click(*r.ctx, 300, 200));
    std::vector<uint32_t> buttons;
    for (int i = 0; i < 4; ++i)
        buttons.push_back(r.poll().buttons);
    CHECK(buttons == std::vector<uint32_t>{0, 0, L, 0});
}

TEST_CASE("pointer: click_leave_polls 0 restores the press one poll after the move") {
    Rig r;
    r.tap_a();
    REQUIRE(fgp_tunable_set(r.ctx, "pointer.click_leave_polls", 0) == FGP_OK);
    REQUIRE(ptr::click(*r.ctx, 100, 50));
    std::vector<uint32_t> buttons;
    for (int i = 0; i < 3; ++i)
        buttons.push_back(r.poll().buttons);
    CHECK(buttons == std::vector<uint32_t>{0, L, 0});
}

TEST_CASE("pointer: back-to-back clicks release before moving on") {
    Rig r;
    r.tap_a();
    REQUIRE(ptr::click(*r.ctx, 10, 10));
    REQUIRE(ptr::right_click(*r.ctx, 200, 100));
    std::vector<Poll> seq;
    for (int i = 0; i < 9; ++i)
        seq.push_back(r.poll());
    CHECK(seq[0] == Poll{1, 10, 10, 0});
    CHECK(seq[1] == Poll{1, 10, 10, 0}); /* leave */
    CHECK(seq[2] == Poll{1, 10, 10, L});
    CHECK(seq[3] == Poll{1, 10, 10, 0});
    CHECK(seq[4] == Poll{1, 200, 100, 0});
    CHECK(seq[5] == Poll{1, 200, 100, 0}); /* leave */
    CHECK(seq[6] == Poll{1, 200, 100, R});
    CHECK(seq[7] == Poll{1, 200, 100, 0});
    CHECK(seq[8] == Poll{1, 200, 100, 0});
}

TEST_CASE("pointer: tunables stretch the hover and hold waits") {
    Rig r;
    r.tap_a();
    REQUIRE(fgp_tunable_set(r.ctx, "pointer.click_hover_polls", 2) == FGP_OK);
    REQUIRE(fgp_tunable_set(r.ctx, "pointer.click_hold_polls", 3) == FGP_OK);
    REQUIRE(ptr::click(*r.ctx, 5, 6));
    std::vector<uint32_t> buttons;
    for (int i = 0; i < 8; ++i)
        buttons.push_back(r.poll().buttons);
    CHECK(buttons == std::vector<uint32_t>{0, 0, 0, L, L, L, 0, 0}); /* move, hover, leave */
}

TEST_CASE("pointer: hold_click, drag and release") {
    Rig r;
    r.tap_a();
    REQUIRE(ptr::hold_click(*r.ctx, 50, 60));
    CHECK_FALSE(ptr::click(*r.ctx, 1, 1)); /* a button is held */
    CHECK_FALSE(ptr::hold_click(*r.ctx, 1, 1));
    REQUIRE(ptr::drag_to(*r.ctx, 80, 60));
    REQUIRE(ptr::drag_to(*r.ctx, 120, 60));
    REQUIRE(ptr::release(*r.ctx));
    CHECK_FALSE(ptr::release(*r.ctx));
    CHECK_FALSE(ptr::drag_to(*r.ctx, 1, 1));
    std::vector<Poll> seq;
    for (int i = 0; i < 7; ++i)
        seq.push_back(r.poll());
    CHECK(seq[0] == Poll{1, 50, 60, 0});
    CHECK(seq[1] == Poll{1, 50, 60, 0}); /* leave */
    CHECK(seq[2] == Poll{1, 50, 60, L});
    CHECK(seq[3] == Poll{1, 80, 60, L});
    CHECK(seq[4] == Poll{1, 120, 60, L});
    CHECK(seq[5] == Poll{1, 120, 60, 0});
    CHECK(seq[6] == Poll{1, 120, 60, 0});
    CHECK_FALSE(ptr::busy(*r.ctx));
}

TEST_CASE("pointer: world placements keep a 1 px inset, UI placements clamp to the screen") {
    Rig r;
    r.tap_a();
    REQUIRE(ptr::place(*r.ctx, -5, 10000, ptr::Space::World));
    CHECK(r.poll() == Poll{1, 1, 478, 0});
    REQUIRE(ptr::place(*r.ctx, 639, 0, ptr::Space::World));
    CHECK(r.poll() == Poll{1, 638, 1, 0});
    REQUIRE(ptr::place(*r.ctx, -5, 10000, ptr::Space::Ui));
    CHECK(r.poll() == Poll{1, 0, 479, 0});
    REQUIRE(ptr::click(*r.ctx, 700, 3, ptr::Space::World));
    CHECK(r.poll() == Poll{1, 638, 3, 0});
    CHECK(r.poll() == Poll{1, 638, 3, 0}); /* leave */
    CHECK(r.poll() == Poll{1, 638, 3, L});
}

TEST_CASE("pointer: mouse takeover and pad return") {
    SUBCASE("motion over 3 px, accumulated") {
        Rig r;
        r.tap_a();
        r.notify(FGP_N_MOUSE_MOTION, 2);
        CHECK(r.mode() == ptr::InputMode::Pad);
        r.notify(FGP_N_MOUSE_MOTION, 1);
        CHECK(r.mode() == ptr::InputMode::Pad); /* 3 px is not over 3 px */
        r.notify(FGP_N_MOUSE_MOTION, 1);
        CHECK(r.mode() == ptr::InputMode::Mouse);
    }
    SUBCASE("small motions far apart do not add up") {
        Rig r;
        r.tap_a();
        r.notify(FGP_N_MOUSE_MOTION, 2);
        r.polls(30); /* ~480 ms, past the accumulation window */
        r.notify(FGP_N_MOUSE_MOTION, 2);
        CHECK(r.mode() == ptr::InputMode::Pad);
    }
    SUBCASE("click, key and touch switch at once") {
        const fgp_notify_kind kinds[] = {FGP_N_MOUSE_BUTTON, FGP_N_KEYBOARD, FGP_N_TOUCH};
        for (fgp_notify_kind k : kinds) {
            Rig r;
            r.tap_a();
            r.notify(k, 1);
            CHECK(r.mode() == ptr::InputMode::Mouse);
        }
    }
    SUBCASE("takeover mid-click releases and unowns before the next engine poll") {
        Rig r;
        r.tap_a();
        REQUIRE(ptr::hold_click(*r.ctx, 100, 100));
        r.polls(3); /* move, leave, down */
        fgp_pointer p;
        std::memset(&p, 0, sizeof p);
        p.struct_size = sizeof p;
        fgp_get_pointer(r.ctx, &p);
        REQUIRE(p.buttons == L);
        r.notify(FGP_N_MOUSE_BUTTON, 1);
        fgp_get_pointer(r.ctx, &p); /* no tick in between */
        CHECK(p.owned == 0);
        CHECK(p.buttons == 0);
        CHECK_FALSE(ptr::busy(*r.ctx));
        CHECK(r.poll().owned == 0);
    }
    SUBCASE("pad return hands the mouse position to focus, once") {
        Rig r;
        /* On the map: in a UI context the focus runtime (L11) would consume the point itself. */
        r.fh.state.player_tile = 1;
        r.tap_a();
        int32_t x = -1, y = -1;
        CHECK(ptr::take_resume_point(*r.ctx, &x, &y)); /* the first pad input is a return too */
        r.notify(FGP_N_MOUSE_BUTTON, 1);
        r.fh.state.cursor_x = 411; /* the user moved the real mouse */
        r.fh.state.cursor_y = 222;
        r.poll();
        CHECK_FALSE(ptr::take_resume_point(*r.ctx, &x, &y));
        r.tap_a();
        CHECK(r.mode() == ptr::InputMode::Pad);
        REQUIRE(ptr::take_resume_point(*r.ctx, &x, &y));
        CHECK(x == 411);
        CHECK(y == 222);
        CHECK_FALSE(ptr::take_resume_point(*r.ctx, &x, &y));
        CHECK(r.poll().owned == 0); /* nothing placed yet: no jump */
        REQUIRE(ptr::place(*r.ctx, 30, 40));
        CHECK(r.poll() == Poll{1, 30, 40, 0});
    }
    SUBCASE("a trigger pull and a stick also return; a held button does not") {
        Rig r;
        r.pad.buttons = 1u << FGP_BTN_EAST;
        r.feed();
        r.poll();
        REQUIRE(r.mode() == ptr::InputMode::Pad);
        r.notify(FGP_N_KEYBOARD, 27);
        r.polls(3); /* B still held */
        CHECK(r.mode() == ptr::InputMode::Mouse);
        r.pad.axes[FGP_AXIS_RT] = 0.9f;
        r.feed();
        r.poll();
        CHECK(r.mode() == ptr::InputMode::Pad);
        r.notify(FGP_N_TOUCH);
        r.stick(0.0f, -0.6f);
        r.poll();
        CHECK(r.mode() == ptr::InputMode::Pad);
    }
    SUBCASE("stick drift below the deadzone never switches") {
        Rig r;
        r.stick(0.1f, 0.05f);
        r.polls(5);
        CHECK(r.mode() == ptr::InputMode::Mouse);
    }
    SUBCASE("mouse mode shows a hidden engine cursor") {
        Rig r;
        r.tap_a();
        r.fh.clear_recordings();
        r.fh.state.cursor_hidden = 1;
        r.fh.state.cursor_mode = FGP_CURSOR_MOVE;
        r.poll();
        r.notify(FGP_N_MOUSE_BUTTON, 1);
        REQUIRE(r.fh.cursor_calls.size() == 1);
        CHECK(r.fh.cursor_calls[0].visible);
        CHECK(r.fh.cursor_calls[0].mode == FGP_CURSOR_MOVE);
    }
    SUBCASE("pad mode hides the engine cursor, mouse mode shows it again") {
        Rig r;
        r.fh.state.cursor_mode = FGP_CURSOR_ARROW;
        r.poll();
        CHECK(r.fh.cursor_calls.empty()); /* mouse mode at start: the game looks original */
        r.tap_a();
        REQUIRE(r.fh.cursor_calls.size() == 1);
        CHECK_FALSE(r.fh.cursor_calls[0].visible);
        CHECK(r.fh.cursor_calls[0].mode == FGP_CURSOR_ARROW);
        r.fh.state.cursor_hidden = 1; /* what the host now reports */
        r.tap_a();
        r.polls(3);
        CHECK(r.fh.cursor_calls.size() == 1); /* only on the switch, not per press */
        r.notify(FGP_N_MOUSE_BUTTON, 1);
        REQUIRE(r.fh.cursor_calls.size() == 2);
        CHECK(r.fh.cursor_calls[1].visible);
        CHECK(r.fh.cursor_calls[1].mode == FGP_CURSOR_ARROW);
    }
    SUBCASE("an already hidden cursor is left alone on pad takeover") {
        Rig r;
        r.fh.state.cursor_hidden = 1; /* a movie or a screen hid it */
        r.tap_a();
        CHECK(r.fh.cursor_calls.empty());
    }
}

TEST_CASE("pointer: owned = 0 in mouse mode") {
    Rig r;
    r.tap_a();
    REQUIRE(ptr::place(*r.ctx, 100, 100));
    CHECK(r.poll().owned == 1);
    r.notify(FGP_N_KEYBOARD, 13);
    for (int i = 0; i < 5; ++i) {
        fgp_pointer p;
        std::memset(&p, 0, sizeof p);
        p.struct_size = sizeof p;
        r.poll();
        fgp_get_pointer(r.ctx, &p);
        CHECK(p.owned == 0);
        CHECK(p.buttons == 0);
    }
    CHECK_FALSE(ptr::click(*r.ctx, 1, 1));
}

TEST_CASE("pointer: warp echo is ignored") {
    Rig r;
    r.tap_a();
    REQUIRE(ptr::place(*r.ctx, 600, 400));
    r.poll();
    REQUIRE(r.fh.warps.size() == 1);
    r.notify(FGP_N_MOUSE_MOTION, 340); /* the OS reports our own warp */
    CHECK(r.mode() == ptr::InputMode::Pad);
    r.poll();
    r.notify(FGP_N_MOUSE_MOTION, 20); /* a late echo, one poll later */
    CHECK(r.mode() == ptr::InputMode::Pad);
    r.polls(2);
    r.notify(FGP_N_MOUSE_MOTION, 20); /* real motion, long after the warp */
    CHECK(r.mode() == ptr::InputMode::Mouse);
}

TEST_CASE("pointer: an engine-moved cursor is adopted") {
    Rig r;
    r.tap_a();
    REQUIRE(ptr::place(*r.ctx, 100, 100));
    r.polls(2);
    r.fh.warps.clear();
    r.fh.state.cursor_x = 320; /* the engine re-centred its cursor (e.g. a new screen) */
    r.fh.state.cursor_y = 200;
    CHECK(r.poll() == Poll{1, 320, 200, 0});
    CHECK(r.poll() == Poll{1, 320, 200, 0});
    CHECK(r.fh.warps.empty()); /* adopted, not fought */
    CHECK(r.mode() == ptr::InputMode::Pad);
}

TEST_CASE("pointer: an engine lagging one poll behind a placement is not adopted") {
    Rig r;
    r.tap_a();
    REQUIRE(ptr::place(*r.ctx, 100, 100));
    r.poll();
    r.poll();
    REQUIRE(ptr::place(*r.ctx, 200, 200));
    /* tick without the engine's mouse poll: the engine still reports the old spot */
    r.now += 16000;
    fgp_tick(r.ctx, r.now);
    r.fh.state.cursor_x = 101; /* ...and then nudges it a pixel on its own: adopt that */
    r.now += 16000;
    fgp_tick(r.ctx, r.now);
    fgp_pointer p;
    std::memset(&p, 0, sizeof p);
    p.struct_size = sizeof p;
    fgp_get_pointer(r.ctx, &p);
    CHECK(p.x == 101);
    CHECK(p.y == 100);

    Rig q;
    q.tap_a();
    REQUIRE(ptr::place(*q.ctx, 100, 100));
    q.poll();
    REQUIRE(ptr::place(*q.ctx, 200, 200));
    q.now += 16000;
    fgp_tick(q.ctx, q.now); /* engine still at 100,100: our previous spot, not a foreign move */
    fgp_get_pointer(q.ctx, &p);
    CHECK(p.x == 200);
    CHECK(p.y == 200);
    CHECK(q.poll() == Poll{1, 200, 200, 0});
}

TEST_CASE("pointer: mouse motion during stick deflection does not switch modes") {
    Rig r;
    r.stick(0.8f, 0.0f);
    r.poll();
    REQUIRE(r.mode() == ptr::InputMode::Pad);
    CHECK(ptr::stick_deflected(*r.ctx));
    for (int i = 0; i < 10; ++i) {
        r.notify(FGP_N_MOUSE_MOTION, 25); /* Steam desktop layout: the stick also moves a mouse */
        r.poll();
        CHECK(r.mode() == ptr::InputMode::Pad);
    }
    r.stick(0.0f, 0.0f);
    r.poll();
    CHECK_FALSE(ptr::stick_deflected(*r.ctx));
    r.notify(FGP_N_MOUSE_MOTION, 25);
    CHECK(r.mode() == ptr::InputMode::Mouse);
}

TEST_CASE("pointer: release-all drops a held button but keeps the spot") {
    Rig r;
    r.tap_a();
    REQUIRE(ptr::hold_click(*r.ctx, 70, 80));
    r.polls(2);
    REQUIRE(ptr::busy(*r.ctx));
    fgp_notify(r.ctx, FGP_N_FOCUS_LOST, 0, nullptr);
    fgp_pointer p;
    std::memset(&p, 0, sizeof p);
    p.struct_size = sizeof p;
    fgp_get_pointer(r.ctx, &p);
    CHECK(p.buttons == 0);
    CHECK_FALSE(ptr::busy(*r.ctx));
    CHECK(r.poll() == Poll{1, 70, 80, 0});
}

TEST_CASE("pointer: state JSON has both sections") {
    Rig r;
    r.tap_a();
    char *json = nullptr;
    REQUIRE(fgp_debug_state_json(r.ctx, &json) == FGP_OK);
    std::string s(json);
    fgp_free(json);
    CHECK(s.find("\"pointer_arbiter\"") != std::string::npos);
    CHECK(s.find("\"mode\":\"pad\"") != std::string::npos);
    CHECK(s.find("\"pointer_driver\"") != std::string::npos);
}

TEST_CASE("pointer: thresholds come from the tunables registry") {
    Rig r;
    r.tap_a();
    REQUIRE(fgp_tunable_set(r.ctx, "pointer.mouse_motion_px", 10) == FGP_OK);
    REQUIRE(fgp_tunable_set(r.ctx, "pointer.world_inset_px", 4) == FGP_OK);
    r.poll();
    r.notify(FGP_N_MOUSE_MOTION, 8);
    CHECK(r.mode() == ptr::InputMode::Pad);
    r.notify(FGP_N_MOUSE_MOTION, 3);
    CHECK(r.mode() == ptr::InputMode::Mouse);
    r.tap_a();
    REQUIRE(ptr::place(*r.ctx, 0, 0, ptr::Space::World));
    CHECK(r.poll() == Poll{1, 4, 4, 0});
}
