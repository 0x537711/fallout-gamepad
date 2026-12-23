/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Gesture engine (L05): one or more cases per UX 2.2 row, with the default tunables. */

#include "doctest.h"

#include "core/ctx_internal.h"
#include "fake_host/fake_host.h"
#include "fallout_gamepad/fallout_gamepad.h"
#include "input/gesture.h"

#include "cJSON.h"

#include <string>
#include <vector>

using namespace fgp_test;
namespace g = fgp::gesture;

namespace {

uint64_t B(int i) {
    return uint64_t(1) << i;
}

struct Rec {
    g::Ev type;
    int input;
    int32_t binding;
    uint64_t ms;
};

/* A context (for the tunables) and its gesture engine, driven at explicit times in ms. */
struct Rig {
    FakeHost fh;
    fgp_ctx *ctx = nullptr;
    g::Engine *e = nullptr;
    g::Frame f;
    std::vector<g::Event> all;

    Rig() {
        fgp_host h = fh.host();
        fgp_init init;
        fgp_init_defaults(&init);
        init.profile = "fo2";
        ctx = fgp_create(&h, &init);
        REQUIRE(ctx);
        e = g::engine(*ctx);
        REQUIRE(e);
    }
    ~Rig() { fgp_destroy(ctx); }

    void spec(int input, g::Kind k, int32_t binding, g::Spec s = g::Spec()) {
        s.kind = k;
        s.binding = binding;
        e->set_spec(*ctx, input, s);
    }
    void set(const char *key, double v) { REQUIRE(fgp_tunable_set(ctx, key, v) == FGP_OK); }

    /* one update at time t; returns that tick's events */
    std::vector<g::Event> at(uint64_t t_ms) {
        const std::vector<g::Event> &ev = e->update(*ctx, f, t_ms * 1000);
        all.insert(all.end(), ev.begin(), ev.end());
        return ev;
    }
    std::vector<g::Event> press(int i, uint64_t t) {
        f.down |= B(i);
        return at(t);
    }
    std::vector<g::Event> release(int i, uint64_t t) {
        f.down &= ~B(i);
        return at(t);
    }
    /* update every ms in (from, to] */
    void run(uint64_t from, uint64_t to) {
        for (uint64_t t = from + 1; t <= to; ++t)
            at(t);
    }
    std::vector<Rec> recs() const {
        std::vector<Rec> r;
        for (const g::Event &x : all)
            r.push_back(Rec{x.type, x.input, x.binding, x.t_us / 1000});
        return r;
    }
    int count(g::Ev type) const {
        int n = 0;
        for (const g::Event &x : all)
            n += x.type == type;
        return n;
    }
    const g::Event *first(g::Ev type) const {
        for (const g::Event &x : all)
            if (x.type == type)
                return &x;
        return nullptr;
    }
};

} // namespace

TEST_CASE("gesture: press fires on down, nothing on release") {
    Rig r;
    r.spec(FGP_BTN_EAST, g::Kind::Press, 7);
    auto ev = r.press(FGP_BTN_EAST, 0);
    REQUIRE(ev.size() == 1);
    CHECK(ev[0].type == g::Ev::Press);
    CHECK(ev[0].binding == 7);
    r.run(0, 2000);
    r.release(FGP_BTN_EAST, 2001);
    CHECK(r.all.size() == 1); /* no repeat without a repeat curve */
}

TEST_CASE("gesture: tap vs hold boundary (face 300 ms)") {
    struct Row {
        uint64_t release_ms;
        int taps, holds;
    } rows[] = {{1, 1, 0}, {299, 1, 0}, {300, 0, 1}, {301, 0, 1}, {2000, 0, 1}};
    for (const Row &row : rows) {
        CAPTURE(row.release_ms);
        Rig r;
        r.spec(FGP_BTN_SOUTH, g::Kind::TapHold, 1);
        r.press(FGP_BTN_SOUTH, 0);
        r.run(0, row.release_ms - 1);
        r.release(FGP_BTN_SOUTH, row.release_ms);
        CHECK(r.count(g::Ev::Tap) == row.taps);
        CHECK(r.count(g::Ev::Hold) == row.holds);
        if (row.holds && r.first(g::Ev::Hold))
            CHECK(r.first(g::Ev::Hold)->t_us == 300000); /* once, at the threshold, while held */
    }
}

TEST_CASE("gesture: RT hold threshold 450 ms, separate from face buttons") {
    Rig r;
    r.spec(g::kRT, g::Kind::TapHold, 2);
    r.spec(FGP_BTN_SOUTH, g::Kind::TapHold, 1);
    r.press(g::kRT, 0);
    r.press(FGP_BTN_SOUTH, 0);
    r.run(0, 449);
    CHECK(r.count(g::Ev::Hold) == 1); /* A at 300 */
    CHECK(r.first(g::Ev::Hold)->input == FGP_BTN_SOUTH);
    r.at(450);
    CHECK(r.count(g::Ev::Hold) == 2);
    CHECK(r.all.back().input == g::kRT);
    CHECK(r.all.back().t_us == 450000);

    Rig r2;
    r2.spec(g::kRT, g::Kind::TapHold, 2);
    r2.press(g::kRT, 0);
    r2.run(0, 448);
    r2.release(g::kRT, 449);
    CHECK(r2.count(g::Ev::Tap) == 1);
    CHECK(r2.count(g::Ev::Hold) == 0);

    SUBCASE("threshold by key") {
        Rig r3;
        g::Spec s;
        s.threshold = "hold.face_ms";
        r3.spec(g::kRT, g::Kind::TapHold, 3, s);
        r3.press(g::kRT, 0);
        r3.run(0, 300);
        CHECK(r3.count(g::Ev::Hold) == 1);
        CHECK(r3.first(g::Ev::Hold)->t_us == 300000);
    }
}

TEST_CASE("gesture: hold-to-confirm (enter combat 600 ms), progress, early release") {
    auto make = [](Rig &r) {
        g::Spec s;
        s.confirm = "hold.enter_combat_ms";
        r.spec(FGP_BTN_NORTH, g::Kind::HoldConfirm, 5, s);
        r.press(FGP_BTN_NORTH, 0);
    };
    SUBCASE("progress values and completion") {
        Rig r;
        make(r);
        struct P {
            uint64_t t;
            float p;
        } ps[] = {{0, 0.0f}, {150, 0.25f}, {300, 0.5f}, {450, 0.75f}, {599, 599.0f / 600}};
        uint64_t last = 0;
        for (const P &p : ps) {
            CAPTURE(p.t);
            if (p.t > last)
                r.run(last, p.t);
            last = p.t;
            CHECK(r.e->progress(FGP_BTN_NORTH) == doctest::Approx(p.p));
        }
        CHECK(r.count(g::Ev::Confirm) == 0);
        r.at(600);
        CHECK(r.count(g::Ev::Confirm) == 1);
        CHECK(r.all.back().binding == 5);
        CHECK(r.e->progress(FGP_BTN_NORTH) == 0);
        r.run(600, 1500);
        r.release(FGP_BTN_NORTH, 1501);
        CHECK(r.all.size() == 1); /* fires once; the release reports nothing */
    }
    SUBCASE("early release past the tap time does nothing") {
        Rig r;
        make(r);
        r.run(0, 450);
        r.release(FGP_BTN_NORTH, 451);
        CHECK(r.all.empty());
        CHECK(r.e->progress(FGP_BTN_NORTH) == 0);
    }
    SUBCASE("a short press is the tap (Y tap = look)") {
        Rig r;
        make(r);
        r.run(0, 100);
        r.release(FGP_BTN_NORTH, 101);
        REQUIRE(r.all.size() == 1);
        CHECK(r.all[0].type == g::Ev::Tap);
    }
    SUBCASE("end turn 400 ms") {
        Rig r;
        g::Spec s;
        s.confirm = "hold.end_turn_ms";
        r.spec(FGP_BTN_NORTH, g::Kind::HoldConfirm, 5, s);
        r.press(FGP_BTN_NORTH, 0);
        r.run(0, 400);
        REQUIRE(r.first(g::Ev::Confirm));
        CHECK(r.first(g::Ev::Confirm)->t_us == 400000);
    }
}

TEST_CASE("gesture: tap/hold progress") {
    Rig r;
    r.spec(FGP_BTN_DPAD_DOWN, g::Kind::TapHold, 1);
    r.press(FGP_BTN_DPAD_DOWN, 0);
    r.run(0, 150);
    CHECK(r.e->progress(FGP_BTN_DPAD_DOWN) == doctest::Approx(0.5));
    r.run(150, 300);
    CHECK(r.e->progress(FGP_BTN_DPAD_DOWN) == 0);
}

TEST_CASE("gesture: wheel (hold-release) opens at the threshold, latch 120 ms") {
    auto open = [](Rig &r) {
        g::Spec s;
        s.aim = g::AimStick::Either;
        r.spec(FGP_BTN_SOUTH, g::Kind::HoldRelease, 9, s);
        r.press(FGP_BTN_SOUTH, 0);
        r.run(0, 300);
        REQUIRE(r.count(g::Ev::Open) == 1);
        CHECK(r.first(g::Ev::Open)->t_us == 300000);
        CHECK(r.e->active(FGP_BTN_SOUTH));
        r.f.lx = 0.8f; /* left stick right, past the 0.5 wedge deadzone */
        r.run(300, 350);
    };
    SUBCASE("release within the latch picks the latched wedge") {
        Rig r;
        open(r);
        r.run(350, 399);
        r.f.lx = 0.2f;   /* below the deadzone at 400 */
        r.run(399, 519); /* release 120 ms after the drop */
        r.release(FGP_BTN_SOUTH, 520);
        const g::Event *rel = r.first(g::Ev::Release);
        REQUIRE(rel);
        CHECK(rel->aimed);
        CHECK(rel->ax == doctest::Approx(1));
        CHECK(rel->ay == doctest::Approx(0));
        CHECK(rel->binding == 9);
    }
    SUBCASE("stick and button let go together still pick") {
        Rig r;
        open(r);
        r.f.lx = 0;
        r.release(FGP_BTN_SOUTH, 351);
        REQUIRE(r.first(g::Ev::Release));
        CHECK(r.first(g::Ev::Release)->aimed);
    }
    SUBCASE("release after the latch has nothing highlighted") {
        Rig r;
        open(r);
        r.f.lx = 0;
        r.at(351); /* stick dropped at 351 */
        r.run(351, 471);
        r.release(FGP_BTN_SOUTH, 472);
        REQUIRE(r.first(g::Ev::Release));
        CHECK_FALSE(r.first(g::Ev::Release)->aimed);
    }
    SUBCASE("right stick steers too (either stick)") {
        Rig r;
        open(r);
        r.f.lx = 0;
        r.f.ry = -0.9f; /* up */
        r.at(360);
        r.release(FGP_BTN_SOUTH, 361);
        const g::Event *rel = r.first(g::Ev::Release);
        REQUIRE(rel);
        CHECK(rel->aimed);
        CHECK(rel->ay == doctest::Approx(-1));
    }
    SUBCASE("a short press is the tap") {
        Rig r;
        g::Spec s;
        s.aim = g::AimStick::Either;
        r.spec(FGP_BTN_SOUTH, g::Kind::HoldRelease, 9, s);
        r.press(FGP_BTN_SOUTH, 0);
        r.run(0, 200);
        r.release(FGP_BTN_SOUTH, 201);
        REQUIRE(r.all.size() == 1);
        CHECK(r.all[0].type == g::Ev::Tap);
    }
    SUBCASE("toggle mode: the release after opening reports nothing") {
        Rig r;
        g::Spec s;
        s.toggle = true;
        r.spec(FGP_BTN_START, g::Kind::HoldRelease, 4, s);
        r.press(FGP_BTN_START, 0);
        r.run(0, 400);
        r.release(FGP_BTN_START, 401);
        CHECK(r.count(g::Ev::Open) == 1);
        CHECK(r.count(g::Ev::Release) == 0);
        CHECK(r.count(g::Ev::Tap) == 0);
    }
}

TEST_CASE("gesture: navigation and adjuster repeat timestamps") {
    SUBCASE("navigation: 350, then 120, then 60 after 1 s") {
        Rig r;
        g::Spec s;
        s.repeat = g::Repeat::Nav;
        r.spec(FGP_BTN_DPAD_DOWN, g::Kind::Press, 1, s);
        r.press(FGP_BTN_DPAD_DOWN, 0);
        r.run(0, 1300);
        std::vector<uint64_t> t;
        for (const Rec &x : r.recs())
            if (x.type == g::Ev::Repeat)
                t.push_back(x.ms);
        std::vector<uint64_t> want = {350, 470, 590, 710, 830, 950, 1070, 1130, 1190, 1250};
        CHECK(t == want);
        CHECK(r.count(g::Ev::Press) == 1);
    }
    SUBCASE("adjuster: 350, then 80") {
        Rig r;
        g::Spec s;
        s.repeat = g::Repeat::Adjust;
        r.spec(g::kLsRight, g::Kind::Press, 1, s);
        r.press(g::kLsRight, 0);
        r.run(0, 700);
        std::vector<uint64_t> t;
        for (const Rec &x : r.recs())
            if (x.type == g::Ev::Repeat)
                t.push_back(x.ms);
        std::vector<uint64_t> want = {350, 430, 510, 590, 670};
        CHECK(t == want);
    }
    SUBCASE("rate 0 turns repeat off") {
        Rig r;
        r.set("repeat.nav_rate_ms", 0);
        g::Spec s;
        s.repeat = g::Repeat::Nav;
        r.spec(FGP_BTN_DPAD_DOWN, g::Kind::Press, 1, s);
        r.press(FGP_BTN_DPAD_DOWN, 0);
        r.run(0, 2000);
        CHECK(r.count(g::Ev::Repeat) == 0);
    }
    SUBCASE("activations never repeat") {
        Rig r;
        g::Spec s;
        s.repeat = g::Repeat::Nav; /* ignored on anything but Press */
        r.spec(FGP_BTN_SOUTH, g::Kind::TapHold, 1, s);
        r.press(FGP_BTN_SOUTH, 0);
        r.run(0, 2000);
        CHECK(r.count(g::Ev::Repeat) == 0);
    }
    SUBCASE("a long tick does not burst") {
        Rig r;
        g::Spec s;
        s.repeat = g::Repeat::Nav;
        r.spec(FGP_BTN_DPAD_DOWN, g::Kind::Press, 1, s);
        r.press(FGP_BTN_DPAD_DOWN, 0);
        r.at(900);
        CHECK(r.count(g::Ev::Repeat) == 1);
    }
}

TEST_CASE("gesture: suppression across a context change") {
    SUBCASE("a held tap/hold button does nothing until released") {
        Rig r;
        r.spec(FGP_BTN_SOUTH, g::Kind::TapHold, 1);
        r.press(FGP_BTN_SOUTH, 0);
        r.at(100);
        fgp::reset_all(*r.ctx, fgp::ResetReason::ContextChange);
        CHECK(r.e->suppressed(FGP_BTN_SOUTH));
        r.run(100, 1000);
        r.release(FGP_BTN_SOUTH, 1001);
        CHECK(r.all.empty());
        /* the next press is live again */
        r.press(FGP_BTN_SOUTH, 1100);
        r.release(FGP_BTN_SOUTH, 1150);
        CHECK(r.count(g::Ev::Tap) == 1);
    }
    SUBCASE("a button pressed in the old context is ignored even if the new one binds Press") {
        Rig r;
        r.spec(FGP_BTN_EAST, g::Kind::TapHold, 1);
        r.press(FGP_BTN_EAST, 0);
        r.e->release_all(50000);
        r.spec(FGP_BTN_EAST, g::Kind::Press, 2, g::Spec());
        r.run(0, 500);
        r.release(FGP_BTN_EAST, 501);
        CHECK(r.all.empty());
    }
    SUBCASE("active gestures report Cancel on the next update") {
        Rig r;
        g::Spec s;
        s.confirm = "hold.end_turn_ms";
        r.spec(FGP_BTN_NORTH, g::Kind::HoldConfirm, 3, s);
        r.spec(g::kLT, g::Kind::HeldMode, 4);
        r.press(FGP_BTN_NORTH, 0);
        r.press(g::kLT, 0);
        r.at(100);
        fgp::reset_all(*r.ctx, fgp::ResetReason::ContextChange);
        auto ev = r.at(101);
        int cancels = 0;
        for (const g::Event &x : ev)
            cancels += x.type == g::Ev::Cancel;
        CHECK(cancels == 2);
        CHECK(r.e->held_mode() == -1);
        r.run(101, 1000);
        r.release(FGP_BTN_NORTH, 1001);
        r.release(g::kLT, 1001);
        CHECK(r.count(g::Ev::Confirm) == 0);
        CHECK(r.count(g::Ev::Exit) == 0);
        CHECK(r.count(g::Ev::Tap) == 0);
    }
}

TEST_CASE("gesture: left stick must return to neutral after a release-all") {
    Rig r;
    g::Spec s;
    s.repeat = g::Repeat::Nav;
    r.spec(g::kLsUp, g::Kind::Press, 1, s);
    r.f.ly = -0.3f; /* deflected, but not yet a menu direction */
    r.at(0);
    CHECK(r.e->ls_live());
    r.e->release_all(0);
    CHECK_FALSE(r.e->ls_live());
    r.f.ly = -0.9f; /* now past the menu threshold: still ignored */
    r.press(g::kLsUp, 10);
    r.run(10, 500);
    CHECK(r.all.empty());
    CHECK_FALSE(r.e->ls_live());
    r.f.ly = 0;
    r.release(g::kLsUp, 501);
    CHECK(r.e->ls_live());
    r.f.ly = -0.9f;
    r.press(g::kLsUp, 600);
    CHECK(r.count(g::Ev::Press) == 1);
}

TEST_CASE("gesture: right stick must return to neutral after a release-all") {
    Rig r;
    r.spec(g::kRsUp, g::Kind::Press, 1);
    r.f.rx = 0.8f;
    r.at(0);
    CHECK(r.e->rs_live());
    r.e->release_all(0);
    CHECK_FALSE(r.e->rs_live());
    CHECK(r.e->ls_live() == false); /* release_all holds both sticks */
    r.f.ry = -0.9f;                 /* an RS up push: still ignored */
    r.press(g::kRsUp, 10);
    r.run(10, 500);
    CHECK(r.all.empty());
    CHECK_FALSE(r.e->rs_live());
    r.f.rx = r.f.ry = 0;
    r.release(g::kRsUp, 501);
    CHECK(r.e->rs_live());
    r.f.ry = -0.9f;
    r.press(g::kRsUp, 600);
    CHECK(r.count(g::Ev::Press) == 1);
}

TEST_CASE("gesture: a gated right stick does not aim a held mode") {
    Rig r;
    g::Spec s;
    s.tap = false;
    s.aim = g::AimStick::Right;
    r.spec(FGP_BTN_RSHOULDER, g::Kind::HeldMode, 20, s);
    r.f.rx = 0.8f; /* RS held through the reset */
    r.at(0);
    r.e->release_all(0);
    r.press(FGP_BTN_RSHOULDER, 10); /* a fresh press, RS still pushed */
    r.run(10, 300);
    CHECK_FALSE(r.e->aim(FGP_BTN_RSHOULDER, nullptr, nullptr));
    r.release(FGP_BTN_RSHOULDER, 301);
    REQUIRE(r.first(g::Ev::Exit));
    CHECK_FALSE(r.first(g::Ev::Exit)->aimed);
    /* centre, then push again under a new press: aimed */
    r.f.rx = 0;
    r.at(400);
    CHECK(r.e->rs_live());
    r.all.clear();
    r.press(FGP_BTN_RSHOULDER, 500);
    r.f.rx = 0.8f;
    r.run(500, 700);
    r.release(FGP_BTN_RSHOULDER, 701);
    REQUIRE(r.first(g::Ev::Exit));
    CHECK(r.first(g::Ev::Exit)->aimed);
}

TEST_CASE("gesture: a trigger held through a release-all stays silent until released") {
    Rig r;
    g::Spec cam;
    cam.threshold = "camera.tap_ms";
    r.spec(g::kLT, g::Kind::HeldMode, 8, cam);
    r.spec(g::kRT, g::Kind::TapHold, 9);
    r.press(g::kLT, 0);
    r.press(g::kRT, 0);
    REQUIRE(r.count(g::Ev::Enter) == 1);
    r.all.clear();
    fgp::reset_all(*r.ctx, fgp::ResetReason::FocusLost);
    /* bindings may have re-set the specs on reset: put ours back */
    r.spec(g::kLT, g::Kind::HeldMode, 8, cam);
    r.spec(g::kRT, g::Kind::TapHold, 9);
    r.run(0, 1500); /* past every hold threshold */
    CHECK(r.e->suppressed(g::kLT));
    CHECK(r.e->suppressed(g::kRT));
    CHECK(r.count(g::Ev::Enter) == 0);
    CHECK(r.count(g::Ev::Tap) == 0);
    CHECK(r.count(g::Ev::Hold) == 0);
    r.release(g::kLT, 1501);
    r.release(g::kRT, 1501);
    CHECK(r.count(g::Ev::Exit) == 0);
    CHECK(r.count(g::Ev::Tap) == 0);
    r.press(g::kLT, 1600);
    CHECK(r.count(g::Ev::Enter) == 1);
}

TEST_CASE("gesture: the binding latched at press owns the release") {
    Rig r;
    r.spec(FGP_BTN_SOUTH, g::Kind::TapHold, 1);
    r.press(FGP_BTN_SOUTH, 0);
    r.spec(FGP_BTN_SOUTH, g::Kind::Press, 2); /* binding changes while held */
    r.run(0, 100);
    r.release(FGP_BTN_SOUTH, 101);
    REQUIRE(r.all.size() == 1);
    CHECK(r.all[0].type == g::Ev::Tap);
    CHECK(r.all[0].binding == 1);
    r.press(FGP_BTN_SOUTH, 200);
    REQUIRE(r.all.size() == 2);
    CHECK(r.all[1].type == g::Ev::Press);
    CHECK(r.all[1].binding == 2);

    SUBCASE("a held wheel keeps its shape") {
        Rig r2;
        r2.spec(FGP_BTN_START, g::Kind::HoldRelease, 6);
        r2.press(FGP_BTN_START, 0);
        r2.spec(FGP_BTN_START, g::Kind::None, 0);
        r2.run(0, 400);
        r2.release(FGP_BTN_START, 401);
        CHECK(r2.count(g::Ev::Open) == 1);
        CHECK(r2.count(g::Ev::Release) == 1);
        CHECK(r2.first(g::Ev::Release)->binding == 6);
    }
}

TEST_CASE("gesture: recovery chord fires at 1 s and blocks both buttons") {
    auto setup = [](Rig &r) {
        r.spec(FGP_BTN_BACK, g::Kind::TapHold, 1);
        r.spec(FGP_BTN_START, g::Kind::HoldRelease, 2);
    };
    SUBCASE("held together") {
        Rig r;
        setup(r);
        r.press(FGP_BTN_BACK, 0);
        r.press(FGP_BTN_START, 100);
        r.run(100, 1099);
        CHECK(r.all.empty()); /* no hold of View at 300, no wheel at 400 */
        CHECK(r.e->chord_down());
        r.at(1100);
        REQUIRE(r.all.size() == 1);
        CHECK(r.all[0].type == g::Ev::Chord);
        CHECK(r.all[0].t_us == 1100000);
        r.run(1100, 3000);
        CHECK(r.count(g::Ev::Chord) == 1);
        r.release(FGP_BTN_START, 3001);
        r.run(3001, 3100);
        r.release(FGP_BTN_BACK, 3101);
        CHECK(r.all.size() == 1); /* neither tap fires afterwards either */
    }
    SUBCASE("released before 1 s: nothing at all") {
        Rig r;
        setup(r);
        r.press(FGP_BTN_START, 0);
        r.press(FGP_BTN_BACK, 50);
        r.run(50, 500);
        r.release(FGP_BTN_BACK, 501);
        r.release(FGP_BTN_START, 502);
        r.run(502, 2000);
        CHECK(r.all.empty());
    }
    SUBCASE("an open wheel is cancelled when the chord forms") {
        Rig r;
        setup(r);
        r.press(FGP_BTN_START, 0);
        r.run(0, 400); /* Menu wheel open */
        r.press(FGP_BTN_BACK, 401);
        CHECK(r.count(g::Ev::Open) == 1);
        CHECK(r.count(g::Ev::Cancel) == 1);
        r.release(FGP_BTN_START, 402);
        CHECK(r.count(g::Ev::Release) == 0);
    }
    SUBCASE("through the module: the chord runs release-all") {
        Rig r;
        setup(r);
        r.spec(FGP_BTN_SOUTH, g::Kind::TapHold, 3);
        g::Frame f;
        f.down = B(FGP_BTN_BACK) | B(FGP_BTN_START) | B(FGP_BTN_SOUTH);
        f.lx = 0.7f;
        r.ctx->now_us = 0;
        g::run(*r.ctx, f);
        r.ctx->now_us = 1000000;
        auto ev = g::run(*r.ctx, f);
        bool chord = false;
        for (const g::Event &x : ev)
            chord |= x.type == g::Ev::Chord;
        CHECK(chord);
        CHECK(r.e->suppressed(FGP_BTN_SOUTH));
        CHECK_FALSE(r.e->ls_live());
    }
}

TEST_CASE("gesture: hold.scale 2.0 doubles every threshold") {
    struct Row {
        const char *what;
        int input;
        g::Kind kind;
        const char *threshold, *confirm;
        g::Ev ev;
        uint64_t base_ms;
    } rows[] = {
        {"face hold", FGP_BTN_SOUTH, g::Kind::TapHold, nullptr, nullptr, g::Ev::Hold, 300},
        {"RT hold", g::kRT, g::Kind::TapHold, nullptr, nullptr, g::Ev::Hold, 450},
        {"wheel open", FGP_BTN_START, g::Kind::HoldRelease, nullptr, nullptr, g::Ev::Open, 300},
        {"end turn", FGP_BTN_NORTH, g::Kind::HoldConfirm, nullptr, "hold.end_turn_ms",
         g::Ev::Confirm, 400},
        {"end combat", FGP_BTN_NORTH, g::Kind::HoldConfirm, nullptr, "hold.end_combat_ms",
         g::Ev::Confirm, 400},
        {"enter combat", FGP_BTN_NORTH, g::Kind::HoldConfirm, nullptr, "hold.enter_combat_ms",
         g::Ev::Confirm, 600},
    };
    for (double scale : {1.0, 2.0, 0.5}) {
        for (const Row &row : rows) {
            CAPTURE(row.what);
            CAPTURE(scale);
            Rig r;
            r.set("hold.scale", scale);
            g::Spec s;
            s.threshold = row.threshold;
            s.confirm = row.confirm;
            r.spec(row.input, row.kind, 1, s);
            r.press(row.input, 0);
            uint64_t want = uint64_t(row.base_ms * scale);
            r.run(0, want - 1);
            CHECK(r.count(row.ev) == 0);
            r.at(want);
            CHECK(r.count(row.ev) == 1);
        }
        /* the tap boundary moves with it */
        {
            Rig r;
            r.set("hold.scale", scale);
            r.spec(FGP_BTN_SOUTH, g::Kind::TapHold, 1);
            r.press(FGP_BTN_SOUTH, 0);
            r.release(FGP_BTN_SOUTH, uint64_t(300 * scale) - 1);
            CHECK(r.count(g::Ev::Tap) == 1);
        }
        /* camera tap time */
        {
            Rig r;
            r.set("hold.scale", scale);
            g::Spec s;
            s.threshold = "camera.tap_ms";
            r.spec(g::kLT, g::Kind::HeldMode, 1, s);
            r.press(g::kLT, 0);
            r.release(g::kLT, uint64_t(300 * scale) - 1);
            CHECK(r.count(g::Ev::Tap) == 1);
            r.press(g::kLT, 5000);
            r.release(g::kLT, 5000 + uint64_t(300 * scale));
            CHECK(r.count(g::Ev::Tap) == 1);
        }
        /* recovery chord */
        {
            Rig r;
            r.set("hold.scale", scale);
            r.f.down = B(FGP_BTN_BACK) | B(FGP_BTN_START);
            r.at(0);
            r.at(uint64_t(1000 * scale) - 1);
            CHECK(r.count(g::Ev::Chord) == 0);
            r.at(uint64_t(1000 * scale));
            CHECK(r.count(g::Ev::Chord) == 1);
        }
    }
}

TEST_CASE("gesture: held mode (LT camera) with tap detection") {
    auto make = [](Rig &r) {
        g::Spec s;
        s.threshold = "camera.tap_ms";
        s.aim = g::AimStick::Right;
        r.spec(g::kLT, g::Kind::HeldMode, 8, s);
    };
    SUBCASE("enter at once; a short unused hold is a tap") {
        Rig r;
        make(r);
        auto ev = r.press(g::kLT, 0);
        REQUIRE(ev.size() == 1);
        CHECK(ev[0].type == g::Ev::Enter);
        CHECK(r.e->held_mode() == g::kLT);
        r.run(0, 200);
        ev = r.release(g::kLT, 201);
        REQUIRE(ev.size() == 2);
        CHECK(ev[0].type == g::Ev::Exit);
        CHECK(ev[1].type == g::Ev::Tap);
        CHECK(r.e->held_mode() == -1);
    }
    SUBCASE("panning makes it not a tap") {
        Rig r;
        make(r);
        r.press(g::kLT, 0);
        r.f.rx = 0.9f;
        r.at(50);
        r.f.rx = 0;
        r.run(50, 200);
        r.release(g::kLT, 201);
        CHECK(r.count(g::Ev::Exit) == 1);
        CHECK(r.count(g::Ev::Tap) == 0);
    }
    SUBCASE("mark_used makes it not a tap") {
        Rig r;
        make(r);
        r.press(g::kLT, 0);
        r.e->mark_used(g::kLT);
        r.release(g::kLT, 100);
        CHECK(r.count(g::Ev::Tap) == 0);
    }
    SUBCASE("held past the tap time is not a tap") {
        Rig r;
        make(r);
        r.press(g::kLT, 0);
        r.run(0, 299);
        r.release(g::kLT, 300);
        CHECK(r.count(g::Ev::Exit) == 1);
        CHECK(r.count(g::Ev::Tap) == 0);
    }
}

TEST_CASE("gesture: held selection (RB/LB) commits on release, one held mode at a time") {
    auto make = [](Rig &r) {
        g::Spec s;
        s.tap = false;
        s.aim = g::AimStick::Right;
        r.spec(FGP_BTN_RSHOULDER, g::Kind::HeldMode, 20, s);
        r.spec(FGP_BTN_LSHOULDER, g::Kind::HeldMode, 21, s);
        g::Spec cam;
        cam.threshold = "camera.tap_ms";
        r.spec(g::kLT, g::Kind::HeldMode, 22, cam);
    };
    SUBCASE("release with the stick pointing keeps the direction") {
        Rig r;
        make(r);
        r.press(FGP_BTN_RSHOULDER, 0);
        r.f.rx = -0.7f;
        r.f.ry = 0.7f;
        r.run(0, 500);
        float x = 0, y = 0;
        REQUIRE(r.e->aim(FGP_BTN_RSHOULDER, &x, &y));
        CHECK(x < 0);
        CHECK(y > 0);
        r.release(FGP_BTN_RSHOULDER, 501);
        const g::Event *ex = r.first(g::Ev::Exit);
        REQUIRE(ex);
        CHECK(ex->aimed);
        CHECK(ex->binding == 20);
        CHECK(r.count(g::Ev::Tap) == 0);
    }
    SUBCASE("release with the stick centred changes nothing") {
        Rig r;
        make(r);
        r.press(FGP_BTN_RSHOULDER, 0);
        r.run(0, 100);
        r.release(FGP_BTN_RSHOULDER, 101);
        REQUIRE(r.first(g::Ev::Exit));
        CHECK_FALSE(r.first(g::Ev::Exit)->aimed);
        CHECK(r.count(g::Ev::Tap) == 0); /* no tap meaning */
    }
    SUBCASE("a second bumper or LT is ignored until the first is released") {
        Rig r;
        make(r);
        r.press(FGP_BTN_RSHOULDER, 0);
        r.press(FGP_BTN_LSHOULDER, 10);
        r.press(g::kLT, 20);
        CHECK(r.count(g::Ev::Enter) == 1);
        CHECK(r.e->suppressed(FGP_BTN_LSHOULDER));
        CHECK(r.e->suppressed(g::kLT));
        r.release(FGP_BTN_RSHOULDER, 100);
        r.release(FGP_BTN_LSHOULDER, 110);
        r.release(g::kLT, 120);
        CHECK(r.count(g::Ev::Exit) == 1);
        CHECK(r.count(g::Ev::Tap) == 0);
        r.press(FGP_BTN_LSHOULDER, 200);
        CHECK(r.count(g::Ev::Enter) == 2);
        CHECK(r.e->held_mode() == FGP_BTN_LSHOULDER);
    }
    SUBCASE("B cancels: Cancel, then the bumper is ignored until released") {
        Rig r;
        make(r);
        r.press(FGP_BTN_RSHOULDER, 0);
        r.f.rx = 0.9f;
        r.run(0, 100);
        r.e->cancel(FGP_BTN_RSHOULDER, 100000);
        auto ev = r.at(101);
        REQUIRE(ev.size() == 1);
        CHECK(ev[0].type == g::Ev::Cancel);
        r.release(FGP_BTN_RSHOULDER, 200);
        CHECK(r.count(g::Ev::Exit) == 0);
        CHECK(r.e->held_mode() == -1);
    }
    SUBCASE("select.* keys drive the aim hysteresis") {
        Rig r;
        g::Spec s;
        s.tap = false;
        s.aim = g::AimStick::Right;
        s.aim_engage = "select.engage";
        s.aim_release = "select.release";
        s.aim_latch = "select.latch_ms";
        r.spec(FGP_BTN_RSHOULDER, g::Kind::HeldMode, 20, s);
        r.press(FGP_BTN_RSHOULDER, 0);
        r.f.rx = 0.45f; /* below engage 0.50 */
        r.at(10);
        CHECK_FALSE(r.e->aim(FGP_BTN_RSHOULDER, nullptr, nullptr));
        r.f.rx = 0.55f;
        r.at(20);
        CHECK(r.e->aim(FGP_BTN_RSHOULDER, nullptr, nullptr));
        r.f.rx = 0.40f; /* above release 0.35: still pointing */
        r.at(30);
        r.f.rx = 0.30f; /* let go at 40 */
        r.at(40);
        r.release(FGP_BTN_RSHOULDER, 161); /* 121 ms later: past the 120 ms latch */
        REQUIRE(r.first(g::Ev::Exit));
        CHECK_FALSE(r.first(g::Ev::Exit)->aimed);
    }
}

TEST_CASE("gesture: state dump") {
    Rig r;
    r.spec(FGP_BTN_SOUTH, g::Kind::TapHold, 1);
    r.press(FGP_BTN_SOUTH, 0);
    r.at(100);
    cJSON *o = cJSON_CreateObject();
    r.e->dump(o);
    cJSON *held = cJSON_GetObjectItem(o, "held");
    REQUIRE(cJSON_GetArraySize(held) == 1);
    cJSON *a = cJSON_GetArrayItem(held, 0);
    CHECK(std::string(cJSON_GetObjectItem(a, "input")->valuestring) == "a");
    CHECK(std::string(cJSON_GetObjectItem(a, "kind")->valuestring) == "tap_hold");
    CHECK(cJSON_IsTrue(cJSON_GetObjectItem(o, "rs_live")));
    cJSON_Delete(o);
    r.e->release_all(200);
    o = cJSON_CreateObject();
    r.e->dump(o);
    CHECK(cJSON_IsFalse(cJSON_GetObjectItem(o, "ls_live")));
    CHECK(cJSON_IsFalse(cJSON_GetObjectItem(o, "rs_live")));
    cJSON_Delete(o);
}

TEST_CASE("gesture: module tick reads the device state (FakeHost end to end)") {
    Rig r;
    fgp_device_state pad{};
    pad.struct_size = sizeof pad;
    pad.connected = 1;
    std::vector<g::Event> seen;
    uint64_t now = 0;
    auto tick = [&](uint64_t ms) {
        fgp_feed_device(r.ctx, 0, &pad);
        now = ms * 1000;
        fgp_tick(r.ctx, now);
        const std::vector<g::Event> &ev = g::events(*r.ctx);
        seen.insert(seen.end(), ev.begin(), ev.end());
    };
    tick(0);
    /* after the first tick: the bindings module sets every spec when it starts */
    g::Spec s;
    s.repeat = g::Repeat::Nav;
    r.spec(g::kLsDown, g::Kind::Press, 30, s);
    r.spec(g::kRT, g::Kind::TapHold, 31);
    pad.axes[FGP_AXIS_LY] = 0.9f; /* left stick down: a menu direction */
    pad.axes[FGP_AXIS_RT] = 0.9f; /* RT past its engage threshold */
    tick(16);
    for (uint64_t t = 32; t <= 480; t += 16)
        tick(t);
    pad.axes[FGP_AXIS_LY] = 0;
    pad.axes[FGP_AXIS_RT] = 0;
    tick(496);
    int press = 0, repeat = 0, hold = 0;
    for (const g::Event &x : seen) {
        press += x.type == g::Ev::Press && x.input == g::kLsDown && x.binding == 30;
        repeat += x.type == g::Ev::Repeat && x.input == g::kLsDown;
        hold += x.type == g::Ev::Hold && x.input == g::kRT && x.binding == 31;
    }
    CHECK(press == 1);
    CHECK(repeat == 1); /* due 366, seen at 368; the next (486) is after the last held tick */
    CHECK(hold == 1);   /* RT 450 ms after 16: due 466, seen at the 480 tick */
}
