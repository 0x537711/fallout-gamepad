/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Camera (K01): follow dead box, LT look + Survey, park and return, recentre, edge arrow. The
 * FakeHost plays the engine: SCROLL_MAP moves the player's screen point by the step size,
 * CENTER_ON puts it at the view centre. */

#include "doctest.h"

#include "bind_rig.h"
#include "cJSON.h"
#include "world/camera.h"
#include "world/candidates.h"

#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace cam = fgp::camera;
namespace w = fgp::world;

namespace {

constexpr int kCenterTile = 1;
constexpr int kCx = 640, kCy = 310; /* view centre: 1280 x 620 iso window */

struct CamRig : bindtest::Rig {
    size_t applied = 0;
    int scroll_cmds = 0, center_cmds = 0;
    int32_t phase = FGP_PHASE_WORLD; /* the safe point step() runs */

    CamRig() {
        fh.state.screen_w = 1280;
        fh.state.screen_h = 720;
        fh.state.player_tile = 120;
        fh.state.player_x = kCx;
        fh.state.player_y = kCy;
        fh.state.camera_center_tile = kCenterTile;
        fh.state.map_generation = 1;
        fgp_test::FakeTile t;
        t.x = kCx;
        t.y = kCy;
        fh.tiles[kCenterTile] = t;
        tick();
    }
    /* one tick plus a safe point, then the fake engine applies what was performed */
    void step(uint64_t ms = 16) {
        tick(ms);
        fgp_safe_point(ctx, phase);
        for (; applied < fh.performs.size(); ++applied) {
            const fgp_test::PerformRecord &p = fh.performs[applied];
            if (!p.result)
                continue;
            if (p.cmd.type == FGP_CMD_SCROLL_MAP) {
                fh.state.player_x -= 32 * p.cmd.arg;
                fh.state.player_y -= 24 * p.cmd.arg2;
                scroll_cmds++;
            } else if (p.cmd.type == FGP_CMD_CENTER_ON) {
                fh.state.player_x = kCx;
                fh.state.player_y = kCy;
                center_cmds++;
            }
        }
    }
    void steps(uint64_t ms) {
        const uint64_t end = t_ms + ms;
        while (t_ms < end)
            step(end - t_ms < 16 ? end - t_ms : 16);
    }
    cam::Mode mode() { return cam::mode(*ctx); }
    int dx() const { return fh.state.player_x - kCx; }
    int dy() const { return fh.state.player_y - kCy; }
    /* the player steps one hex (the engine never scrolls by itself) */
    void walk_hex(int px = 32, int py = 0) {
        fh.state.player_tile += 1;
        fh.state.player_x += px;
        fh.state.player_y += py;
    }
    int count_ops(int op) {
        const fgp_draw_list *dl = fgp_get_draw_list(ctx);
        int n = 0;
        for (int i = 0; i < dl->cmd_count; ++i)
            n += dl->cmds[i].op == op;
        return n;
    }
    /* image commands of the Survey label cache (camera.cc kLabelImageBase) */
    int survey_labels() {
        const fgp_draw_list *dl = fgp_get_draw_list(ctx);
        int n = 0;
        for (int i = 0; i < dl->cmd_count; ++i)
            n += dl->cmds[i].op == FGP_DRAW_IMAGE && dl->cmds[i].image_id >= 0x4B3000 &&
                 dl->cmds[i].image_id < 0x4B3000 + 96;
        return n;
    }
    std::string state_value(const char *key) {
        char *json = nullptr;
        REQUIRE(fgp_debug_state_json(ctx, &json) == FGP_OK);
        cJSON *root = cJSON_Parse(json);
        std::free(json);
        REQUIRE(root);
        const cJSON *m = cJSON_GetObjectItem(cJSON_GetObjectItem(root, "modules"), "camera");
        const cJSON *v = cJSON_GetObjectItem(m, key);
        std::string out = cJSON_IsString(v)   ? v->valuestring
                          : cJSON_IsBool(v)   ? (cJSON_IsTrue(v) ? "true" : "false")
                          : cJSON_IsNumber(v) ? std::to_string(v->valueint)
                                              : "";
        cJSON_Delete(root);
        return out;
    }
    void lt(bool down) { pad.axes[FGP_AXIS_LT] = down ? 1.0f : 0.0f; }
};

fgp_object thing(fgp_handle h, const char *name, int x, int y) {
    fgp_object o;
    std::memset(&o, 0, sizeof o);
    o.handle = h;
    o.kind = FGP_OBJ_ITEM;
    o.flags = FGP_OF_ON_SCREEN | FGP_OF_HAS_DEFAULT_ACTION;
    o.hex_distance = static_cast<int32_t>(h);
    o.tile = static_cast<int32_t>(h) * 10;
    o.hot_x = x;
    o.hot_y = y;
    o.sprite_rect = {x - 10, y - 30, 20, 40};
    std::snprintf(o.name, sizeof o.name, "%s", name);
    return o;
}

} // namespace

TEST_CASE("camera: pure helpers") {
    CHECK(cam::nearest_steps(16, 32) == 0); /* ties towards zero */
    CHECK(cam::nearest_steps(-12, 24) == 0);
    CHECK(cam::nearest_steps(17, 32) == 1);
    CHECK(cam::nearest_steps(-81, 32) == -3);
    CHECK(cam::nearest_steps(-80, 32) == -2);
    CHECK(cam::follow_steps(0, 100, 32) == 0);
    CHECK(cam::follow_steps(100, 100, 32) == 0);
    CHECK(cam::follow_steps(101, 100, 32) == 1);
    CHECK(cam::follow_steps(200, 100, 32) == 4);
    CHECK(cam::follow_steps(-200, 100, 32) == -4);
    CHECK(cam::follow_steps(30, 0, 24) == 2);

    CHECK(cam::ease_steps(0, 1000, 16, nullptr) == 0);
    CHECK(cam::ease_steps(10, 0, 16, nullptr) == 10); /* time is up: all of it */
    CHECK(cam::ease_steps(-10, 16, 16, nullptr) == -10);
    CHECK(cam::ease_steps(100, 160000, 16000, nullptr) == 10);
    /* 10 steps over 400 ms in 16 ms ticks: spread, the fraction carried */
    double carry = 0;
    int left = 10, ticks_with_steps = 0;
    for (uint64_t t = 400000; t > 0 && left != 0; t -= 16000) {
        const int n = cam::ease_steps(left, t, 16000, &carry);
        CHECK(std::abs(n) <= 1);
        ticks_with_steps += n != 0;
        left -= n;
    }
    CHECK(left == 0);
    CHECK(ticks_with_steps == 10);
    carry = 0;
    CHECK(cam::ease_steps(-3, 400000, 16000, &carry) == 0);
    CHECK(carry < 0);

    const fgp_rect view{0, 0, 1000, 600};
    int x = 0, y = 0;
    cam::edge_point(view, 10, 2000, 300, &x, &y);
    CHECK(x == 990);
    CHECK(y == 300);
    cam::edge_point(view, 10, 500, -500, &x, &y);
    CHECK(x == 500);
    CHECK(y == 10);
    cam::edge_point(view, 10, -1000, 1500, &x, &y); /* down-left: the bottom edge first */
    CHECK(y == 590);
    CHECK(x < 500);
}

TEST_CASE("camera: follow keeps the player inside the scaled dead box") {
    CamRig r;
    CHECK(r.mode() == cam::Mode::Follow);
    CHECK(r.state_value("state") == "follow");
    /* half box at 1280x720: 100 * 2 / 2 = 100 px wide, 75 * 1.5 / 2 = 56 px high */
    r.walk_hex(90, 50);
    r.steps(100);
    CHECK(r.scroll_cmds == 0); /* inside the box: nothing */
    r.walk_hex(40, 20);        /* 130, 70 */
    r.step();
    CHECK(r.scroll_cmds == 1);
    CHECK(r.fh.performs.back().cmd.type == FGP_CMD_SCROLL_MAP);
    CHECK(r.fh.performs.back().cmd.arg == 1);  /* 130 - 100 = 30 -> one 32 px step */
    CHECK(r.fh.performs.back().cmd.arg2 == 1); /* 70 - 56 = 14 -> one 24 px step */
    CHECK(std::abs(r.dx()) <= 100);
    CHECK(std::abs(r.dy()) <= 56);
    r.steps(200);
    CHECK(r.scroll_cmds == 1); /* settled: no oscillation */

    SUBCASE("camera.follow off: never scrolls") {
        REQUIRE(fgp_tunable_set(r.ctx, "camera.follow", 0) == FGP_OK);
        r.walk_hex(400, 0);
        r.steps(200);
        CHECK(r.scroll_cmds == 1);
    }
    SUBCASE("a refused scroll is not retried until something moves") {
        r.fh.perform_result = 0;
        r.walk_hex(400, 0);
        r.steps(200);
        int tries = 0;
        for (const auto &p : r.fh.performs)
            tries += p.cmd.type == FGP_CMD_SCROLL_MAP && !p.result;
        CHECK(tries == 1);
    }
}

TEST_CASE("camera: LT pans, parks on release, and the next step returns the camera") {
    CamRig r;
    r.lt(true);
    r.step();
    CHECK(r.top() == "world.look");
    CHECK(r.mode() == cam::Mode::Look);
    /* full left stick (it pans under LT) for 500 ms at 1.0 screen heights/s: 360 px -> 11 x-steps
     */
    r.pad.axes[FGP_AXIS_LX] = 1.0f;
    r.steps(500);
    r.pad.axes[FGP_AXIS_LX] = 0;
    r.step();
    CHECK(r.scroll_cmds > 0);
    CHECK(r.dx() <= -320);
    CHECK(r.dx() >= -400);
    /* the player moving under LT (a walk already under way): the camera does not follow */
    const int before = r.scroll_cmds;
    const int dx_look = r.dx();
    r.walk_hex(-32, 0);
    r.steps(100);
    CHECK(r.scroll_cmds == before);
    CHECK(r.dx() == dx_look - 32);

    r.lt(false);
    r.step();
    CHECK(r.mode() == cam::Mode::Parked);
    CHECK(r.state_value("state") == "parked");
    CHECK(r.center_cmds == 0); /* panned: the release is not a tap */
    CHECK(!bindtest::contains(r.take_actions(), "camera.center/tap"));
    r.steps(1000);
    CHECK(r.mode() == cam::Mode::Parked); /* stays put without a move */
    CHECK(r.scroll_cmds == before);

    /* a step: ease back over camera.recenter_ms (400) */
    r.walk_hex(32, 0);
    r.step();
    CHECK(r.mode() == cam::Mode::Return);
    CHECK(r.state_value("state") == "return");
    const uint64_t t0 = r.t_ms;
    while (r.mode() == cam::Mode::Return && r.t_ms - t0 < 2000)
        r.step();
    CHECK(r.mode() == cam::Mode::Follow);
    CHECK(r.t_ms - t0 <= 400 + 48);
    CHECK(r.t_ms - t0 >= 300); /* spread over the ease, not one cut */
    CHECK(std::abs(r.dx()) <= 16);
    CHECK(std::abs(r.dy()) <= 12);
    CHECK(r.scroll_cmds - before >= 5);
}

TEST_CASE("camera: LT held through a screen close does not pan or push world.look until pressed "
          "again") {
    CamRig r;
    r.fh.screen_tag = "inventory";
    r.step();
    r.step();
    REQUIRE(r.top() == "inventory");
    r.lt(true); /* pressed on the screen, held while it closes */
    r.steps(100);
    r.fh.screen_tag.clear();
    r.step();
    REQUIRE(r.top() == "world.walk");
    r.take_actions();
    r.pad.axes[FGP_AXIS_LX] = 1.0f;
    r.steps(600);
    CHECK(r.top() == "world.walk");
    CHECK(r.mode() == cam::Mode::Follow);
    CHECK(r.scroll_cmds == 0);
    CHECK(!bindtest::contains(r.take_actions(), "camera.look/enter"));
    r.pad.axes[FGP_AXIS_LX] = 0;
    r.lt(false);
    r.steps(100);
    CHECK(r.top() == "world.walk");
    CHECK(r.center_cmds == 0); /* the release of a suppressed LT is not a tap */
    r.lt(true);
    r.step();
    CHECK(r.top() == "world.look");
    CHECK(r.mode() == cam::Mode::Look);
}

TEST_CASE("camera: released while walking returns at once; return_mode tap_only waits") {
    CamRig r;
    r.lt(true);
    r.step();
    r.pad.axes[FGP_AXIS_LX] = -1.0f;
    r.steps(300);
    r.pad.axes[FGP_AXIS_LX] = 0;

    SUBCASE("already walking") {
        r.fh.state.player_flags = FGP_PF_MOVING;
        r.lt(false);
        r.step();
        CHECK(r.mode() == cam::Mode::Return);
    }
    SUBCASE("tap_only") {
        REQUIRE(fgp_tunable_set(r.ctx, "camera.return_mode", 1) == FGP_OK);
        r.lt(false);
        r.step();
        r.walk_hex();
        r.fh.state.player_flags = FGP_PF_MOVING;
        r.steps(500);
        CHECK(r.mode() == cam::Mode::Parked);
        /* tap LT recentres */
        r.lt(true);
        r.step();
        r.lt(false);
        r.step();
        r.step();
        CHECK(r.center_cmds == 1);
        CHECK(r.mode() == cam::Mode::Follow);
        CHECK(r.dx() == 0);
    }
    SUBCASE("recenter_ms 0 is one cut") {
        REQUIRE(fgp_tunable_set(r.ctx, "camera.recenter_ms", 0) == FGP_OK);
        r.lt(false);
        r.step();
        const int before = r.scroll_cmds;
        r.walk_hex();
        r.step();
        r.step();
        CHECK(r.scroll_cmds == before + 1);
        CHECK(r.mode() == cam::Mode::Follow);
    }
    SUBCASE("a refused scroll (map limit) ends the return") {
        r.lt(false);
        r.step();
        r.fh.perform_result = 0;
        r.walk_hex();
        r.steps(200);
        CHECK(r.mode() == cam::Mode::Follow);
    }
}

TEST_CASE("camera: the return ends when the centred player sits half a step off (EDG alignment)") {
    CamRig r;
    r.fh.state.player_x = kCx + 16; /* the engine's centred view: +16, +12 (fo1in2 Vault 13) */
    r.fh.state.player_y = kCy + 12;
    r.step();
    r.lt(true);
    r.step();
    r.pad.axes[FGP_AXIS_LY] = 1.0f;
    r.steps(300);
    r.pad.axes[FGP_AXIS_LY] = 0;
    r.lt(false);
    r.step();
    r.walk_hex(0, 0);
    r.steps(600);
    CHECK(r.mode() == cam::Mode::Follow);
    CHECK(r.dx() == 16);
    CHECK(std::abs(r.dy()) == 12); /* within half a step of the centre */
    const int n = r.scroll_cmds;
    r.steps(500);
    CHECK(r.scroll_cmds == n); /* no back-and-forth */
}

TEST_CASE("camera: a return whose steps do not move the view ends after a second ease time") {
    CamRig r;
    r.lt(true);
    r.step();
    r.pad.axes[FGP_AXIS_LX] = 1.0f;
    r.steps(300);
    r.pad.axes[FGP_AXIS_LX] = 0;
    r.lt(false);
    r.step();
    /* the fake engine now accepts scrolls without moving the view */
    r.applied = static_cast<size_t>(-1) / 2;
    r.walk_hex();
    r.steps(400 + 400 + 200);
    CHECK(r.mode() == cam::Mode::Follow);
}

TEST_CASE("camera: tap LT recentres on the player at once") {
    CamRig r;
    r.walk_hex(90, 40); /* inside the box: follow leaves it */
    r.steps(50);
    r.lt(true);
    r.step();
    r.lt(false);
    r.step();
    r.step();
    REQUIRE(r.center_cmds == 1);
    bool found = false;
    for (const auto &p : r.fh.performs)
        if (p.cmd.type == FGP_CMD_CENTER_ON) {
            CHECK(p.cmd.arg == -1);
            found = true;
        }
    CHECK(found);
    CHECK(r.dx() == 0);
    CHECK(r.mode() == cam::Mode::Follow);
}

TEST_CASE("camera: toggle mode, tap in and out; a double tap recentres") {
    CamRig r;
    REQUIRE(fgp_tunable_set(r.ctx, "hold.camera_mode", 1) == FGP_OK);
    r.step();
    r.lt(true);
    r.step();
    r.lt(false);
    r.step();
    CHECK(r.mode() == cam::Mode::Look);
    CHECK(r.top() == "world.look");
    r.pad.axes[FGP_AXIS_LY] = 1.0f;
    r.steps(400);
    r.pad.axes[FGP_AXIS_LY] = 0;
    r.step();
    CHECK(r.dy() < 0);
    r.lt(true);
    r.step();
    r.lt(false);
    r.step();
    CHECK(r.mode() == cam::Mode::Parked);
    CHECK(r.top() != "world.look");
    CHECK(r.center_cmds == 0);
    /* double tap: in, out within camera.tap_ms */
    r.walk_hex(90, 0);
    r.lt(true);
    r.step();
    r.lt(false);
    r.step();
    r.lt(true);
    r.step();
    r.lt(false);
    r.step();
    r.step();
    CHECK(r.center_cmds == 1);
    CHECK(r.mode() == cam::Mode::Follow);
}

TEST_CASE("camera: Survey outlines every candidate faintly and names it while LT is held") {
    CamRig r;
    fgp_test::FakeObject a, b, c;
    a.obj = thing(1, "Rope", 500, 300);
    b.obj = thing(2, "Door", 700, 250);
    c.obj = thing(3, "Hakunin", 800, 350);
    r.fh.objects = {a, b, c};
    r.steps(300);
    /* the world focus (P01) outlines one of them FGP_HL_FOCUS */
    fgp_handle focus = FGP_HANDLE_NONE;
    for (fgp_handle h = 1; h <= 3; ++h)
        if (w::highlight_of(*r.ctx, h) == FGP_HL_FOCUS)
            focus = h;
    REQUIRE(focus != FGP_HANDLE_NONE);
    std::vector<fgp_handle> others;
    for (fgp_handle h = 1; h <= 3; ++h)
        if (h != focus)
            others.push_back(h);
    r.fh.highlights.clear();

    r.lt(true);
    r.step();
    r.step();
    for (fgp_handle h : others)
        CHECK(w::highlight_of(*r.ctx, h) == FGP_HL_FAINT);
    CHECK(w::highlight_of(*r.ctx, focus) == FGP_HL_FOCUS); /* the focus keeps its outline */
    CHECK(r.state_value("survey_count") == "3");
    CHECK(r.survey_labels() == 2); /* labels for the two, not the focus (it has its own) */
    int faint_calls = 0;
    for (const auto &h : r.fh.highlights)
        faint_calls += h.style == FGP_HL_FAINT;
    CHECK(faint_calls == 2);
    r.steps(200);
    faint_calls = 0;
    for (const auto &h : r.fh.highlights)
        faint_calls += h.style == FGP_HL_FAINT;
    CHECK(faint_calls == 2); /* set once, not every tick */

    /* a thing that leaves drops its outline */
    const fgp_handle gone = others[0];
    for (auto it = r.fh.objects.begin(); it != r.fh.objects.end(); ++it)
        if (it->obj.handle == gone) {
            r.fh.objects.erase(it);
            break;
        }
    r.steps(300);
    CHECK(w::highlight_of(*r.ctx, gone) == FGP_HL_NONE);

    r.lt(false);
    r.step();
    CHECK(w::highlight_of(*r.ctx, others[1]) == FGP_HL_NONE);
    CHECK(w::highlight_of(*r.ctx, focus) == FGP_HL_FOCUS);
    CHECK(r.survey_labels() == 0);

    SUBCASE("camera.look_survey off") {
        REQUIRE(fgp_tunable_set(r.ctx, "camera.look_survey", 0) == FGP_OK);
        r.lt(true);
        r.steps(100);
        CHECK(w::highlight_of(*r.ctx, others[1]) == FGP_HL_NONE);
        CHECK(r.survey_labels() == 0);
    }
}

TEST_CASE("camera: an edge arrow points at the player when off screen") {
    CamRig r;
    r.steps(50);
    CHECK(r.state_value("edge_arrow") == "false");
    CHECK(r.count_ops(FGP_DRAW_POLYLINE) == 0);
    r.lt(true);
    r.step();
    r.pad.axes[FGP_AXIS_LX] = 1.0f;
    r.steps(2500); /* 1800 px: the player leaves the 1280 px view */
    r.pad.axes[FGP_AXIS_LX] = 0;
    r.step();
    CHECK(r.fh.state.player_x < 0);
    CHECK(r.state_value("edge_arrow") == "true");
    CHECK(r.count_ops(FGP_DRAW_POLYLINE) == 2); /* rim + arrow */
    const fgp_draw_list *dl = fgp_get_draw_list(r.ctx);
    REQUIRE(dl->point_count >= 1);
    CHECK(dl->points[0].x == 18); /* the tip at the left edge, inset */
    r.lt(false);
    r.step();
    CHECK(r.state_value("edge_arrow") == "true"); /* parked: still shown */
}

TEST_CASE("camera: combat start and turn start recentre; off the map nothing scrolls") {
    CamRig r;
    r.walk_hex(90, 0);
    r.steps(50);
    r.set_conditions({"combat", "player_turn"});
    r.step();
    r.step();
    CHECK(r.center_cmds == 1);
    r.set_conditions({"combat"});
    r.steps(50);
    r.set_conditions({"combat", "player_turn"});
    r.step();
    r.step();
    CHECK(r.center_cmds == 2);

    SUBCASE("a turn boundary the host reports, with no tick in between (B3)") {
        /* the engine ticks the library only from its input poll: no tick sees combat.wait */
        for (int i = 0; i < 3; ++i) {
            r.walk_hex(90, 0);
            r.steps(50);
            fgp_notify(r.ctx, FGP_N_PLAYER_TURN_END, 0, nullptr);
            fgp_notify(r.ctx, FGP_N_PLAYER_TURN_BEGIN, 0, nullptr);
            r.step();
            r.step();
            CHECK(r.center_cmds == 3 + i);
        }
        /* nothing reported: no recentre */
        r.steps(50);
        CHECK(r.center_cmds == 5);
        SUBCASE("with recenter_on_turn off") {
            REQUIRE(fgp_tunable_set(r.ctx, "camera.recenter_on_turn", 0) == FGP_OK);
            fgp_notify(r.ctx, FGP_N_PLAYER_TURN_END, 0, nullptr);
            r.steps(50);
            CHECK(r.center_cmds == 5);
        }
    }
    SUBCASE("recenter_on_turn off") {
        REQUIRE(fgp_tunable_set(r.ctx, "camera.recenter_on_turn", 0) == FGP_OK);
        r.set_conditions({"combat"});
        r.steps(50);
        r.set_conditions({"combat", "player_turn"});
        r.steps(50);
        CHECK(r.center_cmds == 2);
    }
    SUBCASE("a screen over the map") {
        r.set_conditions({"inventory"});
        r.fh.screen_tag = "";
        r.walk_hex(600, 0);
        r.steps(100);
        CHECK(r.state_value("on_map") == "false");
        const int n = r.scroll_cmds;
        r.steps(100);
        CHECK(r.scroll_cmds == n);
    }
    SUBCASE("the destination is the combat subject (M02)") {
        fgp_test::FakeTile d;
        d.x = kCx + 300;
        d.y = kCy;
        r.fh.tiles[777] = d;
        cam::set_subject_tile(*r.ctx, 777);
        r.step();
        CHECK(r.state_value("state") == "follow");
        bool scrolled_right = false;
        for (const auto &p : r.fh.performs)
            scrolled_right |= p.cmd.type == FGP_CMD_SCROLL_MAP && p.cmd.arg > 0;
        CHECK(scrolled_right);
    }
}

TEST_CASE("camera: in someone else's turn only scrolls run, and no input centres (F1)") {
    CamRig r;
    r.set_conditions({"combat", "player_turn"});
    r.steps(50);
    REQUIRE(r.center_cmds == 1); /* combat start */
    /* the host ticks during the other combatants' turns and runs the COMBAT_WAIT safe point */
    r.set_conditions({"combat"});
    r.phase = FGP_PHASE_COMBAT_WAIT;
    r.steps(50);
    CHECK(r.top() == "combat.wait");

    SUBCASE("LT held and the left stick pan: scrolls (the engine's edge scroll works then)") {
        r.lt(true);
        r.step();
        CHECK(r.top() == "world.look");
        r.pad.axes[FGP_AXIS_LX] = 1.0f;
        r.steps(300);
        r.pad.axes[FGP_AXIS_LX] = 0;
        r.step();
        CHECK(r.scroll_cmds > 0);
        CHECK(r.dx() < 0);
        for (const auto &p : r.fh.performs)
            if (p.cmd.type == FGP_CMD_SCROLL_MAP)
                CHECK((p.cmd.phases & FGP_PHASE_COMBAT_WAIT) != 0);
        r.lt(false);
        r.steps(50);
    }
    SUBCASE("tap LT does not centre; counted") {
        r.walk_hex(300, 0); /* knocked back, say: off the follow box */
        const int centers = r.center_cmds;
        r.lt(true);
        r.step();
        r.lt(false);
        r.steps(50);
        CHECK(r.center_cmds == centers);
        char *json = nullptr;
        REQUIRE(fgp_debug_state_json(r.ctx, &json) == FGP_OK);
        CHECK(std::string(json).find("\"wait_ignored\":1") != std::string::npos);
        std::free(json);
    }
    SUBCASE("the next turn start still recentres once, at the player's safe point") {
        r.walk_hex(300, 0);
        r.steps(50);
        r.set_conditions({"combat", "player_turn"});
        r.phase = FGP_PHASE_COMBAT_TURN;
        r.steps(50);
        CHECK(r.center_cmds == 2);
        /* two more rounds with ticks in the enemy turns: one recentre per turn start */
        for (int i = 0; i < 2; ++i) {
            r.set_conditions({"combat"});
            r.phase = FGP_PHASE_COMBAT_WAIT;
            r.steps(50);
            fgp_notify(r.ctx, FGP_N_PLAYER_TURN_BEGIN, 0, nullptr); /* B3, as the host sends it */
            r.set_conditions({"combat", "player_turn"});
            r.phase = FGP_PHASE_COMBAT_TURN;
            r.steps(50);
        }
        CHECK(r.center_cmds == 4);
    }
}

TEST_CASE("camera: combat that starts in an enemy turn recentres at the player's turn (F1)") {
    CamRig r;
    r.walk_hex(300, 0);
    r.set_conditions({"combat"});
    r.phase = FGP_PHASE_COMBAT_WAIT;
    r.steps(100);
    CHECK(r.center_cmds == 0); /* pending: no CENTER_ON in the other turns */
    r.set_conditions({"combat", "player_turn"});
    r.phase = FGP_PHASE_COMBAT_TURN;
    r.steps(50);
    CHECK(r.center_cmds == 1);
}
