/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Camera (K01): follow dead box, LT look + Survey, park and return, recentre, edge arrow. The
 * FakeHost plays the engine: SCROLL_MAP moves the player's screen point by the step size,
 * CENTER_ON puts it at the view centre. CamRig(true) plays an engine with FGP_CMD_SCROLL_PX
 * (smooth-camera spec): a residual map_offset within half a step, whole steps of the centre tile,
 * optional camera px limits. */

#include "doctest.h"

#include "bind_rig.h"
#include "cJSON.h"
#include "world/camera.h"
#include "world/candidates.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace cam = fgp::camera;
namespace w = fgp::world;

namespace {

constexpr int kCenterTile = 1;
constexpr int kCx = 640, kCy = 310; /* view centre: 1280 x 620 iso window */

constexpr int kStepX = 32, kStepY = 24; /* the engine's scroll step */
constexpr int kNoLimit = 1000000;

struct CamRig : bindtest::Rig {
    size_t applied = 0;
    int scroll_cmds = 0, center_cmds = 0;
    int32_t phase = FGP_PHASE_WORLD; /* the safe point step() runs */

    /* SCROLL_PX model (px = true). The view has moved cam px (right / down) since the start; the
     * centre tile is grid cell `grid` and the residual off = grid * step - cam stays within half
     * a step (16 / 12). Every grid tile is drawn at kC + grid * step - cam, so the centre tile at
     * kC + off, and state.map_offset = off. lim_*: camera px limits; a move is clamped to them
     * per axis and reports 0 only when nothing moved. */
    bool px = false;
    int cam_x = 0, cam_y = 0, grid_x = 0, grid_y = 0, off_x = 0, off_y = 0;
    int lim_x_min = -kNoLimit, lim_x_max = kNoLimit, lim_y_min = -kNoLimit, lim_y_max = kNoLimit;
    int px_cmds = 0, map_salt = 0;
    int partial = 0; /* SCROLL_PX clamped on one axis that moved the other */
    std::vector<std::pair<int, int>> px_moves;         /* accepted SCROLL_PX, as moved */
    std::map<int32_t, std::pair<int, int>> grid_tiles; /* tile id -> grid cell */

    explicit CamRig(bool px_model = false) : px(px_model) {
        fh.scroll_px = px;
        if (px) {
            fh.perform_hook = [this](const fgp_command &c) { return engine(c); };
            layout();
        }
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
    int32_t tile_id(int gx, int gy) const {
        if (map_salt == 0 && gx == 0 && gy == 0)
            return kCenterTile;
        return 1000000 * (map_salt + 1) + (gy + 500) * 1000 + (gx + 500);
    }
    /* the centre tile, the grid tiles seen so far and map_offset after the view moved */
    void layout() {
        const int32_t id = tile_id(grid_x, grid_y);
        grid_tiles[id] = {grid_x, grid_y};
        for (const auto &[tile, g] : grid_tiles) {
            fgp_test::FakeTile t;
            t.x = kCx + g.first * kStepX - cam_x;
            t.y = kCy + g.second * kStepY - cam_y;
            fh.tiles[tile] = t;
        }
        fh.state.camera_center_tile = id;
        fh.state.map_offset_x = off_x;
        fh.state.map_offset_y = off_y;
    }
    static void rebase(int *off, int *grid, int step) {
        while (*off < -step / 2) {
            *off += step;
            ++*grid;
        }
        while (*off > step / 2) {
            *off -= step;
            --*grid;
        }
    }
    int scroll_px(int dx, int dy) {
        const int nx =
            std::clamp(cam_x + dx, std::min(lim_x_min, cam_x), std::max(lim_x_max, cam_x));
        const int ny =
            std::clamp(cam_y + dy, std::min(lim_y_min, cam_y), std::max(lim_y_max, cam_y));
        const int mx = nx - cam_x, my = ny - cam_y;
        if (mx == 0 && my == 0)
            return 0;
        partial += mx != dx || my != dy;
        cam_x = nx;
        cam_y = ny;
        fh.state.player_x -= mx;
        fh.state.player_y -= my;
        off_x -= mx;
        off_y -= my;
        rebase(&off_x, &grid_x, kStepX);
        rebase(&off_y, &grid_y, kStepY);
        px_moves.emplace_back(mx, my);
        px_cmds++;
        return 1;
    }
    /* the px engine applies every command at once (perform_hook) */
    int engine(const fgp_command &c) {
        int result = 1;
        if (c.type == FGP_CMD_SCROLL_PX) {
            result = scroll_px(c.arg, c.arg2);
        } else if (c.type == FGP_CMD_SCROLL_MAP) {
            cam_x += kStepX * c.arg;
            cam_y += kStepY * c.arg2;
            grid_x += c.arg;
            grid_y += c.arg2;
            fh.state.player_x -= kStepX * c.arg;
            fh.state.player_y -= kStepY * c.arg2;
            scroll_cmds++;
        } else if (c.type == FGP_CMD_CENTER_ON) {
            /* the player's grid cell to the centre, residual 0 */
            const int wx = player_wx(), wy = player_wy();
            grid_x = static_cast<int>(std::lround(double(wx) / kStepX));
            grid_y = static_cast<int>(std::lround(double(wy) / kStepY));
            cam_x = grid_x * kStepX;
            cam_y = grid_y * kStepY;
            off_x = off_y = 0;
            set_player_world(wx, wy);
            center_cmds++;
        }
        layout();
        return result;
    }
    /* camera-free player position: px from where the view centre was at the start */
    int player_wx() const { return fh.state.player_x - kCx + cam_x; }
    int player_wy() const { return fh.state.player_y - kCy + cam_y; }
    void set_player_world(int wx, int wy) {
        fh.state.player_x = kCx + wx - cam_x;
        fh.state.player_y = kCy + wy - cam_y;
    }
    /* a new map: the view now looks `shift` px further right (the player and the centre tile move
       that far in camera-free terms; on screen the player stays). renumber: the tile ids of the
       old map are gone. */
    void new_map(int shift, bool renumber) {
        if (renumber) {
            for (const auto &tg : grid_tiles)
                fh.tiles.erase(tg.first);
            grid_tiles.clear();
            map_salt++;
        }
        const int px_before = fh.state.player_x;
        cam_x += shift;
        grid_x = static_cast<int>(std::lround(double(cam_x) / kStepX));
        off_x = grid_x * kStepX - cam_x;
        fh.state.player_x = px_before;
        fh.state.map_generation++;
        layout();
    }
    double px_value(const char *key) {
        char *json = nullptr;
        REQUIRE(fgp_debug_state_json(ctx, &json) == FGP_OK);
        cJSON *root = cJSON_Parse(json);
        std::free(json);
        REQUIRE(root);
        const cJSON *m = cJSON_GetObjectItem(cJSON_GetObjectItem(root, "modules"), "camera");
        const cJSON *v = cJSON_GetObjectItem(cJSON_GetObjectItem(m, "px"), key);
        const double out = cJSON_IsNumber(v) ? v->valuedouble
                           : cJSON_IsBool(v) ? (cJSON_IsTrue(v) ? 1 : 0)
                                             : -1e9;
        cJSON_Delete(root);
        return out;
    }
    /* one tick plus a safe point, then the fake engine applies what was performed */
    void step(uint64_t ms = 16) {
        tick(ms);
        fgp_safe_point(ctx, phase);
        if (px) {
            applied = fh.performs.size(); /* engine() applied them */
            return;
        }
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

/* ---- pixel scrolling (FGP_CMD_SCROLL_PX, camera.scroll_px; smooth-camera spec) ---- */

namespace {

constexpr int kHalfW = 100, kHalfH = 56; /* the default half box at 1280x720 (see above) */
constexpr double kSpeed = 60.0;          /* px/s */
constexpr uint64_t kQuantMs = 100;       /* the engine moves the player's point at 10 Hz */

/* the six hex screen directions (E, W and the four diagonals at 16 x 12 px per half hex) */
const double kDirs[6][2] = {{1, 0}, {-1, 0}, {0.8, -0.6}, {0.8, 0.6}, {-0.8, 0.6}, {-0.8, -0.6}};

/* Walk the player from its current camera-free point along (ux, uy) at kSpeed for walk_ms, its
 * reported point updated at 10 Hz (its tile per 32 x 24 px cell), in 16 ms steps; then stand for
 * stand_ms. per_step runs after every step with the time since the walk began. */
template <typename F>
void walk_px(CamRig &r, double ux, double uy, uint64_t walk_ms, uint64_t stand_ms, F per_step,
             double speed = kSpeed) {
    const int x0 = r.player_wx(), y0 = r.player_wy();
    const uint64_t t0 = r.t_ms;
    while (r.t_ms - t0 < walk_ms + stand_ms) {
        /* the engine's FGP_PF_MOVING while the walk lasts */
        if (r.t_ms - t0 < walk_ms)
            r.fh.state.player_flags |= FGP_PF_MOVING;
        else
            r.fh.state.player_flags &= ~FGP_PF_MOVING;
        r.step();
        const uint64_t t = std::min<uint64_t>(r.t_ms - t0, walk_ms);
        const double q = double(t / kQuantMs * kQuantMs) / 1000.0;
        const int wx = x0 + static_cast<int>(std::lround(ux * speed * q));
        const int wy = y0 + static_cast<int>(std::lround(uy * speed * q));
        r.set_player_world(wx, wy);
        r.fh.state.player_tile = 500000 + (wy / kStepY) * 1000 + wx / kStepX;
        per_step(r.t_ms - t0);
    }
    if (r.t_ms - t0 >= walk_ms)
        r.fh.state.player_flags &= ~FGP_PF_MOVING; /* stopped (the next tick sees it) */
}

} // namespace

TEST_CASE("camera: px capability absent keeps the step path") {
    CamRig r; /* the host does not answer camera.scroll_px */
    int moved = 0;
    for (int i = 1; i <= 30; ++i) {
        const int to = static_cast<int>(std::lround(200.0 * i / 30));
        r.walk_hex(to - moved, 0);
        moved = to;
        r.step();
    }
    r.steps(200);
    /* the step follow: a scroll each time the player passes 100, 132, 164, 196 px */
    CHECK(r.scroll_cmds == 4);
    for (const auto &p : r.fh.performs) {
        CHECK(p.cmd.type == FGP_CMD_SCROLL_MAP);
        CHECK(p.cmd.arg == 1);
        CHECK(p.cmd.arg2 == 0);
    }
    CHECK(r.fh.int_query_calls["camera.scroll_px"] == 1); /* asked once per map */
    int lines = 0;
    for (const auto &l : r.fh.logs)
        lines += l.second.find("camera.scroll_px") != std::string::npos;
    CHECK(lines == 1);
    r.fh.state.map_generation++;
    r.steps(50);
    CHECK(r.fh.int_query_calls["camera.scroll_px"] == 2); /* asked again on a new map */
}

TEST_CASE("camera: px follow keeps the subject in the box, all directions") {
    for (const auto &d : kDirs) {
        CAPTURE(d[0]);
        CAPTURE(d[1]);
        CamRig r(true);
        r.steps(100);
        double worst_x = 0, worst_y = 0, worst_raw_x = 0, worst_raw_y = 0;
        walk_px(r, d[0], d[1], 3000, 0, [&](uint64_t t) {
            if (t < 1000)
                return;
            /* the filtered subject against the camera (both camera-free) */
            worst_x = std::max(worst_x, std::abs(r.px_value("subj_x") - r.cam_x));
            worst_y = std::max(worst_y, std::abs(r.px_value("subj_y") - r.cam_y));
            worst_raw_x = std::max(worst_raw_x, double(std::abs(r.dx())));
            worst_raw_y = std::max(worst_raw_y, double(std::abs(r.dy())));
        });
        CHECK(worst_x <= kHalfW + 2);
        CHECK(worst_y <= kHalfH + 2);
        /* the reported point leads the filtered one by the filter's lag (2 tau v for a critically
           damped spring, tau = camera.smooth_ms 120) plus one 10 Hz jump */
        const double lag = 2 * 0.120 * kSpeed, jump = kSpeed * kQuantMs / 1000.0;
        CHECK(worst_raw_x <= kHalfW + 2 + (lag + jump) * std::abs(d[0]));
        CHECK(worst_raw_y <= kHalfH + 2 + (lag + jump) * std::abs(d[1]));
        /* it did follow, in the walk's direction */
        CHECK(r.cam_x * d[0] >= 20 * std::abs(d[0]));
        CHECK(r.cam_y * d[1] >= 20 * std::abs(d[1]));
        CHECK(r.scroll_cmds == 0); /* no SCROLL_MAP */
        CHECK(r.px_cmds > 0);
    }
}

TEST_CASE("camera: px follow has no overshoot") {
    for (const auto &d : kDirs) {
        CAPTURE(d[0]);
        CAPTURE(d[1]);
        CamRig r(true);
        r.steps(100);
        walk_px(r, d[0], d[1], 2500, 2000, [](uint64_t) {});
        REQUIRE(!r.px_moves.empty());
        /* the camera only ever moves along the walk: never back towards where it was */
        for (const auto &m : r.px_moves) {
            CHECK(m.first * d[0] >= 0);
            CHECK(m.second * d[1] >= 0);
            if (d[1] == 0)
                CHECK(m.second == 0);
        }
        /* at rest the subject sits inside the box, and the camera has stopped */
        CHECK(std::abs(r.dx()) <= kHalfW + 1);
        CHECK(std::abs(r.dy()) <= kHalfH + 1);
        const size_t n = r.px_moves.size();
        r.steps(500);
        CHECK(r.px_moves.size() == n);
    }
}

namespace {

/* per-step camera x motion while the camera pushes the box at 60 px/s, the player's point jumping
   6 px every 100 ms */
std::vector<int> stair_steps(int smooth_ms) {
    CamRig r(true);
    REQUIRE(fgp_tunable_set(r.ctx, "camera.smooth_ms", smooth_ms) == FGP_OK);
    r.steps(100);
    std::vector<int> out;
    int last = r.cam_x;
    walk_px(r, 1, 0, 5000, 0, [&](uint64_t t) {
        if (t > 2500) /* the box edge was reached at ~1.7 s */
            out.push_back(r.cam_x - last);
        last = r.cam_x;
    });
    return out;
}

} // namespace

TEST_CASE("camera: px filter removes the 10 Hz stair") {
    const std::vector<int> v = stair_steps(120);
    REQUIRE(!v.empty());
    double sum = 0;
    int peak = 0;
    for (int dx : v) {
        sum += std::abs(dx);
        peak = std::max(peak, std::abs(dx));
    }
    const double mean = sum / double(v.size());
    CHECK(mean > 0.8); /* it follows at the walk's speed (0.96 px per 16 ms) */
    CHECK(peak <= 2 * mean);

    SUBCASE("camera.smooth_ms 0: the raw point, in 6 px bursts") {
        const std::vector<int> raw = stair_steps(0);
        CHECK(*std::max_element(raw.begin(), raw.end()) >= 5);
    }
}

TEST_CASE("camera: px map change snaps the filter and the anchor") {
    for (const bool far : {false, true}) {
        CAPTURE(far);
        CamRig r(true);
        /* follow alone: the settle at rest (camera.settle_ms) would add its own moves */
        REQUIRE(fgp_tunable_set(r.ctx, "camera.settle_ms", 0) == FGP_OK);
        r.steps(100);
        walk_px(r, 1, 0, 1000, 0, [](uint64_t) {});
        /* the new map: the player and the centre tile 200 (or 2000, the tiles renumbered) px
           away in camera-free terms; on screen the player now stands 50 px past the box edge */
        r.new_map(far ? 2000 : 200, far);
        r.fh.state.player_x = kCx + kHalfW + 50;
        const size_t before = r.px_moves.size();
        r.steps(500);
        int total = 0;
        for (size_t i = before; i < r.px_moves.size(); ++i) {
            CHECK(std::abs(r.px_moves[i].first) <= 50); /* never more than the box overflow */
            CHECK(r.px_moves[i].first >= 0);
            CHECK(r.px_moves[i].second == 0);
            total += r.px_moves[i].first;
        }
        CHECK(total == 50);
        CHECK(r.px_moves.size() == before + 1); /* the filter snapped: one move, at once */
        CHECK(r.dx() == kHalfW);
    }
}

TEST_CASE("camera: px a jump of more than half a screen snaps the filter") {
    CamRig r(true);
    /* follow alone: the settle at rest (camera.settle_ms) would add its own moves */
    REQUIRE(fgp_tunable_set(r.ctx, "camera.settle_ms", 0) == FGP_OK);
    r.steps(100);
    r.set_player_world(r.player_wx() + 500, r.player_wy()); /* same map: an elevator, say */
    const size_t before = r.px_moves.size();
    r.steps(500);
    REQUIRE(r.px_moves.size() == before + 1); /* at once, not chased over the filter time */
    CHECK(r.px_moves.back().first == 500 - kHalfW);
    CHECK(r.dx() == kHalfW);
}

TEST_CASE("camera: px follow at a limit moves the free axis; a move that moves nothing is 0") {
    CamRig r(true);
    r.lim_x_max = 20;
    r.steps(100);
    walk_px(r, 0.8, 0.6, 4000, 0, [](uint64_t) {});
    CHECK(r.cam_x == 20);
    CHECK(r.partial > 0);                                          /* x clamped, y applied */
    CHECK(std::abs(r.px_value("subj_y") - r.cam_y) <= kHalfH + 2); /* y kept following */
    /* both axes held, the player standing past the box: one refused move, not retried */
    r.lim_y_max = r.cam_y;
    walk_px(r, 0, 1, 300, 0, [](uint64_t) {});
    auto refused = [&r] {
        int n = 0;
        for (const auto &p : r.fh.performs)
            n += p.cmd.type == FGP_CMD_SCROLL_PX && !p.result;
        return n;
    };
    const int before = refused();
    CHECK(before >= 1);
    r.steps(500);
    CHECK(refused() == before);
    CHECK(r.state_value("state") == "follow");
}

/* ---- pixel look, return, recentre, settle and refusals (smooth-camera Task 3) ---- */

namespace {

/* the SCROLL_PX commands performed from index `from` on */
std::vector<fgp_test::PerformRecord> px_since(const CamRig &r, size_t from) {
    std::vector<fgp_test::PerformRecord> out;
    for (size_t i = from; i < r.fh.performs.size(); ++i)
        if (r.fh.performs[i].cmd.type == FGP_CMD_SCROLL_PX)
            out.push_back(r.fh.performs[i]);
    return out;
}

/* LT held, the left stick at (x, y) for ms, then released (stick first, then LT) */
void look_pan(CamRig &r, float x, float y, uint64_t ms) {
    r.lt(true);
    r.step();
    REQUIRE(r.mode() == cam::Mode::Look);
    r.pad.axes[FGP_AXIS_LX] = x;
    r.pad.axes[FGP_AXIS_LY] = y;
    r.steps(ms);
    r.pad.axes[FGP_AXIS_LX] = 0;
    r.pad.axes[FGP_AXIS_LY] = 0;
    r.step();
    r.lt(false);
    r.step();
}

} // namespace

TEST_CASE("camera: px look pans in pixels") {
    CamRig r(true);
    r.steps(100);
    r.lt(true);
    r.step();
    REQUIRE(r.mode() == cam::Mode::Look);
    const size_t from = r.fh.performs.size();
    /* the raw axis whose deflection after the radial deadzone (device.cc) is 0.5 */
    double dz = 0, outer = 0;
    REQUIRE(fgp_tunable_get(r.ctx, "stick.l.deadzone", &dz) == FGP_OK);
    REQUIRE(fgp_tunable_get(r.ctx, "stick.l.outer_deadzone", &outer) == FGP_OK);
    r.pad.axes[FGP_AXIS_LX] = static_cast<float>(dz + 0.5 * (outer - dz));
    r.steps(500);
    r.pad.axes[FGP_AXIS_LX] = 0;
    r.step();
    int sum = 0;
    bool small = false;
    for (size_t i = from; i < r.fh.performs.size(); ++i) {
        const fgp_command &c = r.fh.performs[i].cmd;
        CHECK(c.type == FGP_CMD_SCROLL_PX);
        CHECK(c.arg2 == 0);
        sum += c.arg;
        small |= c.arg != 0 && std::abs(c.arg) < kStepX;
    }
    /* 0.5 deflection x camera.pan_speed 1.0 screen heights/s x 720 px x 0.5 s */
    const double want = 0.5 * 1.0 * 720 * 0.5;
    CHECK(std::abs(sum - want) <= 2);
    CHECK(small);
    CHECK(r.cam_x == sum);
    CHECK(r.scroll_cmds == 0);
}

TEST_CASE("camera: px return ends within 1 px") {
    CamRig r(true);
    r.steps(100);
    look_pan(r, 1.0f, 0.5f, 300);
    REQUIRE(r.mode() == cam::Mode::Parked);
    r.steps(1000); /* parked at rest */
    REQUIRE(std::abs(r.px_value("subj_x") - r.cam_x) > 100);
    const size_t from = r.fh.performs.size();
    r.walk_hex(32, 0);
    r.step();
    REQUIRE(r.mode() == cam::Mode::Return);
    const uint64_t t0 = r.t_ms;
    while (r.mode() == cam::Mode::Return && r.t_ms - t0 < 2000)
        r.step();
    CHECK(r.mode() == cam::Mode::Follow);
    CHECK(std::abs(r.px_value("subj_x") - r.cam_x) <= 1);
    CHECK(std::abs(r.px_value("subj_y") - r.cam_y) <= 1);
    /* camera.recenter_ms 400, +-2 ticks */
    CHECK(r.t_ms - t0 >= 400 - 32);
    CHECK(r.t_ms - t0 <= 400 + 32);
    const auto cmds = px_since(r, from);
    CHECK(cmds.size() >= 10); /* eased, not one cut */
    CHECK(cmds.size() == r.fh.performs.size() - from);
    CHECK(r.scroll_cmds == 0);
    CHECK(r.center_cmds == 0);
}

TEST_CASE("camera: px tap recentre eases") {
    CamRig r(true);
    REQUIRE(fgp_tunable_set(r.ctx, "camera.settle_ms", 0) == FGP_OK);
    r.walk_hex(90, 40); /* inside the box: follow leaves it */
    r.steps(500);
    REQUIRE(r.px_cmds == 0);

    SUBCASE("camera.recenter_ms 400: the return ease") {
        r.lt(true);
        r.step();
        r.lt(false);
        r.step();
        CHECK(r.mode() == cam::Mode::Return);
        const uint64_t t0 = r.t_ms;
        while (r.mode() == cam::Mode::Return && r.t_ms - t0 < 2000)
            r.step();
        CHECK(r.t_ms - t0 >= 400 - 48);
        CHECK(r.center_cmds == 0);
        CHECK(r.px_cmds >= 10);
        /* ease in and out (smoothstep): the first and the last moves are the small ones */
        REQUIRE(r.px_moves.size() >= 4);
        auto len = [](const std::pair<int, int> &m) {
            return std::abs(m.first) + std::abs(m.second);
        };
        int peak = 0;
        for (const auto &m : r.px_moves)
            peak = std::max(peak, len(m));
        CHECK(2 * len(r.px_moves.front()) < peak);
        CHECK(2 * len(r.px_moves.back()) < peak);
        CHECK(std::abs(r.dx()) <= 1);
        CHECK(std::abs(r.dy()) <= 1);
        CHECK(r.mode() == cam::Mode::Follow);
    }
    SUBCASE("camera.recenter_ms 0: one CENTER_ON") {
        REQUIRE(fgp_tunable_set(r.ctx, "camera.recenter_ms", 0) == FGP_OK);
        r.lt(true);
        r.step();
        r.lt(false);
        r.steps(500);
        CHECK(r.center_cmds == 1);
        CHECK(r.px_cmds == 0);
        CHECK(r.mode() == cam::Mode::Follow);
    }
}

TEST_CASE("camera: px CENTER_ON snaps the filter") {
    CamRig r(true);
    REQUIRE(fgp_tunable_set(r.ctx, "camera.recenter_ms", 0) == FGP_OK);
    REQUIRE(fgp_tunable_set(r.ctx, "camera.settle_ms", 0) == FGP_OK);
    r.steps(100);
    /* a jump under half a screen: the filter glides after it */
    r.set_player_world(r.player_wx() + 300, r.player_wy());
    r.lt(true);
    r.step();
    r.lt(false);
    r.step();
    r.step();
    REQUIRE(r.center_cmds == 1);
    /* the view was cut to the player: no lagged glide (the filter pulling the view back) */
    const size_t n = r.px_moves.size();
    r.steps(500);
    CHECK(r.px_moves.size() == n);
    /* 2 px past the box edge: the snapped filter glides up to it from where the player stood, so
       the view moves forwards by at most those 2 px (the filter approaches the point from below,
       and the overflow is truncated) */
    r.set_player_world(r.cam_x + kHalfW + 2, r.player_wy());
    r.steps(1500);
    int total = 0;
    for (size_t i = n; i < r.px_moves.size(); ++i) {
        CHECK(r.px_moves[i].first >= 0);
        total += r.px_moves[i].first;
    }
    CHECK(total >= 1);
    CHECK(total <= 2);
}

TEST_CASE("camera: px settle reaches residual 0") {
    CamRig r(true);
    REQUIRE(fgp_tunable_set(r.ctx, "camera.smooth_ms", 0) == FGP_OK); /* the subject stops when
                                                                          the player does */
    r.steps(100);
    walk_px(r, 0.8, 0.6, 3300, 0, [](uint64_t) {});
    REQUIRE((r.fh.state.map_offset_x != 0 || r.fh.state.map_offset_y != 0));

    SUBCASE("settles within camera.settle_delay_ms + camera.settle_ms + 2 ticks") {
        const uint64_t t0 = r.t_ms, bound = 250 + 300 + 2 * 16;
        const size_t from = r.px_moves.size();
        while (r.t_ms - t0 <= bound + 500) {
            r.step();
            CHECK(std::abs(r.dx()) <= kHalfW);
            CHECK(std::abs(r.dy()) <= kHalfH);
            if (r.fh.state.map_offset_x == 0 && r.fh.state.map_offset_y == 0)
                break;
        }
        CHECK(r.fh.state.map_offset_x == 0);
        CHECK(r.fh.state.map_offset_y == 0);
        CHECK(r.t_ms - t0 <= bound);
        CHECK(r.t_ms - t0 >= 250); /* not before the delay */
        /* the subject sits at the leading edges of the box: the settle never moves the view back
           against the walk (that would push it out) */
        for (size_t i = from; i < r.px_moves.size(); ++i) {
            CHECK(r.px_moves[i].first >= 0);
            CHECK(r.px_moves[i].second >= 0);
        }
        const size_t n = r.px_moves.size();
        r.steps(1000);
        CHECK(r.px_moves.size() == n); /* at rest */
    }
    SUBCASE("camera.settle_ms 0: the residual stays") {
        REQUIRE(fgp_tunable_set(r.ctx, "camera.settle_ms", 0) == FGP_OK);
        r.step(); /* follow's move for the walk's last 10 Hz jump */
        const int off_x = r.fh.state.map_offset_x, off_y = r.fh.state.map_offset_y;
        REQUIRE((off_x != 0 || off_y != 0));
        r.steps(2000);
        CHECK(r.fh.state.map_offset_x == off_x);
        CHECK(r.fh.state.map_offset_y == off_y);
    }
}

TEST_CASE(
    "camera: px settle keeps the subject in the box when the nearest grid position would not") {
    /* walk east (no filter) until the view rests with a residual whose own grid position lies
       behind the walk: moving there would put the subject past the box's leading edge */
    bool tried = false;
    for (uint64_t ms = 2000; ms <= 3500 && !tried; ms += 100) {
        CamRig r(true);
        REQUIRE(fgp_tunable_set(r.ctx, "camera.smooth_ms", 0) == FGP_OK);
        r.steps(100);
        walk_px(r, 1, 0, ms, 0, [](uint64_t) {});
        r.step();
        if (r.fh.state.map_offset_x >= 0 || r.dx() < kHalfW + r.fh.state.map_offset_x / 2)
            continue;
        tried = true;
        CAPTURE(ms);
        CAPTURE(r.fh.state.map_offset_x);
        const size_t from = r.px_moves.size();
        for (int i = 0; i < 1000 / 16; ++i) {
            r.step();
            CHECK(std::abs(r.dx()) <= kHalfW);
        }
        CHECK(r.fh.state.map_offset_x == 0);
        REQUIRE(r.px_moves.size() > from);
        for (size_t i = from; i < r.px_moves.size(); ++i)
            CHECK(r.px_moves[i].first > 0); /* forwards, to the next grid position */
    }
    CHECK(tried);
}

TEST_CASE("camera: px settle at default smoothing also ends at residual 0, subject in the box") {
    CamRig r(true);
    r.steps(100);
    walk_px(r, -0.8, 0.6, 2700, 0, [](uint64_t) {});
    REQUIRE((r.fh.state.map_offset_x != 0 || r.fh.state.map_offset_y != 0));
    /* the box holds the filtered subject (the reported point leads it by the filter's lag) */
    for (int i = 0; i < 2000 / 16; ++i) {
        r.step();
        CHECK(std::abs(r.px_value("subj_x") - r.cam_x) <= kHalfW + 1);
        CHECK(std::abs(r.px_value("subj_y") - r.cam_y) <= kHalfH + 1);
    }
    CHECK(std::abs(r.dx()) <= kHalfW + 1); /* at rest the filter is on the point */
    CHECK(std::abs(r.dy()) <= kHalfH + 1);
    CHECK(r.fh.state.map_offset_x == 0);
    CHECK(r.fh.state.map_offset_y == 0);
}

TEST_CASE("camera: px settle cancelled by motion") {
    CamRig r(true);
    r.steps(100);
    walk_px(r, 1, 0, 2600, 0, [](uint64_t) {});
    REQUIRE(r.fh.state.map_offset_x != 0);
    const uint64_t t0 = r.t_ms;
    while (r.px_value("settling") != 1 && r.t_ms - t0 < 2000)
        r.step();
    REQUIRE(r.px_value("settling") == 1);
    r.steps(80); /* mid-settle */
    REQUIRE(r.px_value("settling") == 1);
    const size_t n = r.px_moves.size();
    REQUIRE(n > 0);
    bool cancelled = false;
    walk_px(r, 1, 0, 1500, 0, [&](uint64_t t) {
        if (r.px_value("settling") != 1)
            cancelled = true;
        if (t >= 200) /* the walk's first 10 Hz jump moved the subject */
            CHECK(cancelled);
    });
    CHECK(cancelled);
    /* follow took over: the camera only moves along the walk, never back */
    for (size_t i = n; i < r.px_moves.size(); ++i) {
        CHECK(r.px_moves[i].first >= 0);
        CHECK(r.px_moves[i].second == 0);
    }
    CHECK(std::abs(r.px_value("subj_x") - r.cam_x) <= kHalfW + 2);
}

TEST_CASE("camera: px refusal records blocked pair") {
    /* straight walks: one command per (centre, player) pair. Diagonals: a refusal holds only the
       refused direction (the other axis may still be free, see the slide case below), so each
       axis direction is tried at most once per pair. */
    const double dirs[][2] = {{1, 0},      {-1, 0},    {0, 1},      {0, -1},
                              {0.8, -0.6}, {0.8, 0.6}, {-0.8, 0.6}, {-0.8, -0.6}};
    for (const auto &d : dirs) {
        CAPTURE(d[0]);
        CAPTURE(d[1]);
        const bool straight = d[0] == 0 || d[1] == 0;
        CamRig r(true);
        r.lim_x_min = r.lim_x_max = 0; /* nothing ever moves: every SCROLL_PX is 0 */
        r.lim_y_min = r.lim_y_max = 0;
        using Pair = std::pair<int32_t, int32_t>;
        std::map<Pair, int> per_pair;
        std::map<std::pair<Pair, int>, int> per_dir; /* (pair, axis * 2 + (sign > 0)) */
        r.fh.perform_hook = [&r, &per_pair, &per_dir](const fgp_command &c) {
            if (c.type == FGP_CMD_SCROLL_PX) {
                const Pair p{r.fh.state.camera_center_tile, r.fh.state.player_tile};
                per_pair[p]++;
                if (c.arg)
                    per_dir[{p, c.arg > 0}]++;
                if (c.arg2)
                    per_dir[{p, 2 + (c.arg2 > 0)}]++;
            }
            return r.engine(c);
        };
        r.steps(100);
        walk_px(r, d[0], d[1], 4000, 1000, [](uint64_t) {});
        REQUIRE(!per_pair.empty());
        for (const auto &pp : per_pair)
            CHECK(pp.second <= (straight ? 1 : 2));
        for (const auto &pd : per_dir)
            CHECK(pd.second == 1);
        CHECK(r.px_cmds == 0);
        CHECK(r.mode() == cam::Mode::Follow);
    }
}

TEST_CASE("camera: px diagonal slides along blocked axis") {
    CamRig r(true);
    r.lim_y_max = 10;
    r.steps(100);
    uint64_t last_x_move = 0, worst_gap = 0;
    int cam_x = r.cam_x;
    walk_px(r, 0.8, 0.6, 5000, 0, [&](uint64_t t) {
        if (r.cam_x != cam_x) {
            if (t > 2500)
                worst_gap = std::max(worst_gap, t - last_x_move);
            last_x_move = t;
            cam_x = r.cam_x;
        }
    });
    CHECK(r.cam_y == 10); /* exactly at the limit */
    CHECK(r.cam_x > 100);
    CHECK(worst_gap <= 4 * 16); /* dx keeps flowing while dy is held */
    CHECK(std::abs(r.px_value("subj_x") - r.cam_x) <= kHalfW + 2);
    for (const auto &m : r.px_moves)
        CHECK(m.first >= 0);
}

TEST_CASE("camera: px tap recentre in combat eases to the player, not the destination") {
    CamRig r(true);
    REQUIRE(fgp_tunable_set(r.ctx, "camera.settle_ms", 0) == FGP_OK);
    /* the destination hex (M02) ten steps right of the start, drawn with the map */
    constexpr int32_t kDest = 777;
    r.grid_tiles[kDest] = {10, 0};
    r.layout();
    cam::set_subject_tile(*r.ctx, kDest);
    r.set_conditions({"combat", "player_turn"});
    r.steps(1500); /* the turn-start recentre, then follow pushes the box to the destination */
    REQUIRE(r.mode() == cam::Mode::Follow);
    REQUIRE(r.dx() < -150); /* the player is well left of the centre */
    r.lt(true);
    r.step();
    r.lt(false);
    r.step();
    REQUIRE(r.mode() == cam::Mode::Return);
    const uint64_t t0 = r.t_ms;
    while (r.mode() == cam::Mode::Return && r.t_ms - t0 < 2000)
        r.step();
    CHECK(r.t_ms - t0 >= 400 - 48); /* eased, not cut */
    CHECK(r.center_cmds == 0);
    CHECK(std::abs(r.dx()) <= 1); /* centred on the player, as the CENTER_ON cut is */
    CHECK(std::abs(r.dy()) <= 1);
}

TEST_CASE("camera: px return while the player keeps walking hands over to follow") {
    for (const double speed : {60.0, 150.0})
        for (const float pan : {-1.0f, 1.0f}) {
            CAPTURE(speed);
            CAPTURE(pan);
            CamRig r(true);
            r.steps(100);
            look_pan(r, pan, 0, 300); /* the view 216 px behind or ahead of the walk */
            REQUIRE(r.mode() == cam::Mode::Parked);
            r.steps(200);
            uint64_t ret_start = 0, ret_end = 0;
            double worst_x = 0, worst_y = 0;
            walk_px(
                r, 0.8, 0.6, 3000, 1000,
                [&](uint64_t t) {
                    if (r.mode() == cam::Mode::Return && !ret_start)
                        ret_start = t + 1;
                    if (ret_start && !ret_end && r.mode() == cam::Mode::Follow)
                        ret_end = t;
                    if (ret_end && t > ret_end) {
                        worst_x = std::max(worst_x, std::abs(r.px_value("subj_x") - r.cam_x));
                        worst_y = std::max(worst_y, std::abs(r.px_value("subj_y") - r.cam_y));
                    }
                },
                speed);
            REQUIRE(ret_start != 0);
            REQUIRE(ret_end != 0); /* not stuck in Return */
            /* done within 1 px or by the guard: by a second ease time (400 + 400 ms) + a tick */
            CHECK(ret_end - (ret_start - 1) <= 400 + 400 + 100 + 16);
            CHECK(r.mode() == cam::Mode::Follow);
            CHECK(worst_x <= kHalfW + 2); /* follow kept the subject in the box after it */
            CHECK(worst_y <= kHalfH + 2);
            CHECK(std::abs(r.dx()) <= kHalfW + 1); /* at rest */
            CHECK(std::abs(r.dy()) <= kHalfH + 1);
        }
}

namespace {

/* walk east until the view rests at the box edge, then wait for the settle to finish */
void settle_at_edge(CamRig &r) {
    r.steps(100);
    walk_px(r, 1, 0, 2600, 0, [](uint64_t) {});
    r.steps(2000);
    REQUIRE(r.fh.state.map_offset_x == 0);
    REQUIRE(r.fh.state.map_offset_y == 0);
    REQUIRE(r.px_value("settling") == 0);
    /* the subject exactly on the box's leading edge at residual 0 (as live: the settle ended with
       the point on the edge) */
    r.set_player_world(r.cam_x + kHalfW, r.player_wy());
    r.steps(2000);
    REQUIRE(r.dx() == kHalfW);
    REQUIRE(r.fh.state.map_offset_x == 0);
}

} // namespace

TEST_CASE("camera: px idle jitter at the box edge after a settle does not move the view") {
    CamRig r(true);
    settle_at_edge(r);
    const int wx = r.player_wx();
    const size_t n = r.fh.performs.size();
    /* the idle animation: the point 1 px further for 2 s (the filter's tail reaches it), then
       +-1 px every 150 ms for 3 s */
    r.set_player_world(wx + 1, r.player_wy());
    r.steps(2000);
    for (int i = 0; i < 20; ++i) {
        r.set_player_world(wx + (i % 2 ? 1 : -1), r.player_wy());
        r.steps(150);
    }
    r.set_player_world(wx + 1, r.player_wy());
    r.steps(2000);
    CHECK(r.fh.state.map_offset_x == 0);
    CHECK(r.fh.state.map_offset_y == 0);
    CHECK(r.fh.performs.size() == n); /* no move at all, so no oscillation */
}

TEST_CASE("camera: px a small walk after a settle still follows") {
    CamRig r(true);
    settle_at_edge(r);
    const int cam0 = r.cam_x;
    walk_px(r, 1, 0, 1000, 0, [](uint64_t) {});
    r.steps(1500);
    CHECK(r.cam_x - cam0 >= 50); /* 60 px walked, from the box edge */
    CHECK(std::abs(r.dx()) <= kHalfW + 1);
    CHECK(r.fh.state.map_offset_x == 0); /* and settled again */
}

TEST_CASE("camera: px an idle excursion far past the box at rest does not move the view") {
    CamRig r(true);
    settle_at_edge(r);
    REQUIRE(r.px_value("rest_hold") == 1);
    const int wx = r.player_wx(), wy = r.player_wy();
    const size_t n = r.fh.performs.size();
    /* fidget frames: the point 8 px out (either way, both axes), the tile unchanged, not moving */
    for (int i = 0; i < 20; ++i) {
        const int d = i % 4 == 0 ? 8 : i % 4 == 2 ? -8 : 0;
        r.set_player_world(wx + d, wy + d);
        r.steps(150);
    }
    r.set_player_world(wx + 8, wy);
    r.steps(3000);
    /* a slow drift, 1 px per 400 ms to 12 px out: no re-armed hold creeps along with it */
    for (int d = 1; d <= 12; ++d) {
        r.set_player_world(wx + d, wy);
        r.steps(400);
    }
    r.steps(2000);
    CHECK(r.fh.performs.size() == n);
    CHECK(r.fh.state.map_offset_x == 0);
    CHECK(r.fh.state.map_offset_y == 0);
    CHECK(r.px_value("rest_hold") == 1);
}

TEST_CASE("camera: px a residual at rest settles to 0 and stays") {
    for (const int push : {1, -13, 7}) {
        CAPTURE(push);
        CamRig r(true);
        settle_at_edge(r);
        /* the view moved off the grid with the player standing (the adapter's view of a stray
           move): residual != 0 */
        REQUIRE(r.scroll_px(push, 0) == 1);
        r.layout();
        REQUIRE(r.fh.state.map_offset_x != 0);
        r.steps(1500);
        CHECK(r.fh.state.map_offset_x == 0);
        CHECK(r.fh.state.map_offset_y == 0);
        CHECK(std::abs(r.dx()) <= kHalfW);
        const size_t n = r.fh.performs.size();
        r.steps(3000);
        CHECK(r.fh.performs.size() == n); /* and stays */
    }
}

TEST_CASE("camera: px a follow move after a settle is settled again") {
    CamRig r(true);
    settle_at_edge(r);
    for (int i = 0; i < 3; ++i) {
        CAPTURE(i);
        /* a short walk across a tile, then rest: follow moves the view, then the settle */
        const size_t n = r.px_moves.size();
        walk_px(r, 1, 0, 700, 0, [](uint64_t) {});
        REQUIRE(r.px_moves.size() > n);
        r.steps(2000);
        CHECK(r.fh.state.map_offset_x == 0);
        CHECK(r.px_value("rest_hold") == 1);
        const size_t m = r.fh.performs.size();
        r.steps(2000);
        CHECK(r.fh.performs.size() == m);
    }
}

TEST_CASE("camera: px the rest hold ends on look, return, a map change and CENTER_ON") {
    CamRig r(true);
    settle_at_edge(r);
    REQUIRE(r.px_value("rest_hold") == 1);
    SUBCASE("look, then the return") {
        r.lt(true);
        r.step();
        CHECK(r.px_value("rest_hold") == 0);
        r.pad.axes[FGP_AXIS_LX] = -1.0f;
        r.steps(300);
        r.pad.axes[FGP_AXIS_LX] = 0;
        r.step();
        r.lt(false);
        r.steps(1500); /* parked: settles, holds */
        REQUIRE(r.mode() == cam::Mode::Parked);
        CHECK(r.fh.state.map_offset_x == 0);
        CHECK(r.px_value("rest_hold") == 1);
        r.walk_hex(32, 0);
        r.step();
        REQUIRE(r.mode() == cam::Mode::Return);
        CHECK(r.px_value("rest_hold") == 0);
    }
    SUBCASE("a map change") {
        r.new_map(200, false);
        r.step();
        CHECK(r.px_value("rest_hold") == 0);
    }
    SUBCASE("CENTER_ON") {
        REQUIRE(fgp_tunable_set(r.ctx, "camera.recenter_ms", 0) == FGP_OK);
        r.lt(true);
        r.step();
        r.lt(false);
        r.step();
        r.step();
        REQUIRE(r.center_cmds == 1);
        CHECK(r.px_value("rest_hold") == 0);
        /* the subject now inside the box: it follows again when pushed past it */
        r.steps(1000);
        CHECK(r.px_value("rest_hold") == 1); /* rest again, on the grid */
    }
    /* after the hold ends, follow works: a walk moves the view */
    const int cam0 = r.cam_x;
    walk_px(r, 1, 0, 3000, 0, [](uint64_t) {});
    CHECK(r.cam_x > cam0);
}

TEST_CASE("camera: px in combat the rest hold ends when the destination changes (M02)") {
    CamRig r(true);
    REQUIRE(fgp_tunable_set(r.ctx, "camera.recenter_on_turn", 0) == FGP_OK);
    r.set_conditions({"combat", "player_turn"});
    r.steps(100);
    r.grid_tiles[777] = {2, 0};
    r.grid_tiles[778] = {12, 0}; /* far right: past the box */
    r.layout();
    cam::set_subject_tile(*r.ctx, 777);
    r.steps(2000);
    REQUIRE(r.px_value("rest_hold") == 1);
    const int cam0 = r.cam_x;
    cam::set_subject_tile(*r.ctx, 778);
    r.steps(1500);
    CHECK(r.cam_x - cam0 >= 12 * kStepX - kHalfW - 2 * kStepX); /* followed the new destination */
    CHECK(r.fh.state.map_offset_x == 0);
}

TEST_CASE("camera: px a settle cut short by a map limit is not retried") {
    CamRig r(true);
    settle_at_edge(r);
    /* off the grid on both axes, then x frozen at a limit: the settle can only fix y */
    REQUIRE(r.scroll_px(5, 5) == 1);
    r.layout();
    r.lim_x_min = r.lim_x_max = r.cam_x;
    const size_t n = r.fh.performs.size();
    r.steps(2000);
    CHECK(r.fh.state.map_offset_y == 0);
    CHECK(r.fh.state.map_offset_x != 0); /* held by the limit */
    CHECK(r.fh.performs.size() > n);
    const size_t m = r.fh.performs.size();
    r.steps(4000);
    CHECK(r.fh.performs.size() == m); /* no settle loop */
}

namespace {

/* Walk west (10 Hz point updates, FGP_PF_MOVING, a tile per 32 px) until the point is `extra` px
   inside the box's left edge, then stand 3 s; true if the x moves after the stop change sign. */
bool reverses_after_stop(int p, int extra, double speed, std::vector<int> *moves) {
    CamRig r(true);
    settle_at_edge(r);
    r.scroll_px(p, 0); /* the residual the walk starts with (the walk begins at once) */
    r.layout();
    const int target = r.cam_x - kHalfW + extra; /* camera-free x of the stop */
    const int wy = r.player_wy();
    int wx = r.player_wx();
    uint64_t since = 0;
    r.fh.state.player_flags |= FGP_PF_MOVING;
    while (wx > target) {
        r.step();
        since += 16;
        if (since >= kQuantMs) {
            since -= kQuantMs;
            wx = std::max(target, wx - static_cast<int>(std::lround(speed * kQuantMs / 1000.0)));
            r.set_player_world(wx, wy);
            r.fh.state.player_tile = 500000 + (wy / kStepY) * 1000 + wx / kStepX;
        }
    }
    r.step();
    r.fh.state.player_flags &= ~FGP_PF_MOVING;
    const size_t from = r.px_moves.size();
    r.steps(3000);
    int sgn = 0;
    bool rev = false;
    for (size_t i = from; i < r.px_moves.size(); ++i) {
        const int x = r.px_moves[i].first;
        if (moves)
            moves->push_back(x);
        const int sg = (x > 0) - (x < 0);
        rev |= sg && sgn && sg != sgn;
        if (sg)
            sgn = sg;
    }
    CHECK(r.fh.state.map_offset_x == 0);
    return rev;
}

} // namespace

TEST_CASE("camera: px no reversal after the stop: the settle waits for the filter") {
    int runs = 0, reversed = 0;
    for (const double speed : {60.0, 120.0})
        for (int p = -31; p <= 31; p += 4)
            for (int extra = 0; extra <= 30; extra += 5) {
                std::vector<int> mv;
                const bool rev = reverses_after_stop(p, extra, speed, &mv);
                runs++;
                reversed += rev;
                if (rev) {
                    std::string m;
                    for (int x : mv)
                        m += std::to_string(x) + " ";
                    CAPTURE(speed);
                    CAPTURE(p);
                    CAPTURE(extra);
                    CAPTURE(m);
                    CHECK(!rev);
                }
            }
    MESSAGE("runs " << runs << " reversed " << reversed);
}

TEST_CASE("camera: px a view moved by something else is settled again, never fought") {
    CamRig r(true);
    settle_at_edge(r);
    /* off the grid while standing (the subject on the box's right edge: the view moves right,
       so the subject stays in the box and follow has nothing to do): a settle starts */
    REQUIRE(r.scroll_px(9, 0) == 1);
    r.layout();
    const uint64_t t0 = r.t_ms;
    while (r.px_value("settling") != 1 && r.t_ms - t0 < 1000)
        r.step();
    REQUIRE(r.px_value("settling") == 1);
    r.step();
    SUBCASE("one stray move during the settle") {
        REQUIRE(r.scroll_px(32, 0) == 1); /* a mouse step */
        r.layout();
        const size_t n = r.fh.performs.size();
        r.steps(200); /* under camera.settle_delay_ms since the stray move: nothing */
        CHECK(r.px_value("settling") == 0);
        CHECK(r.fh.performs.size() == n);
    }
    SUBCASE("the mouse keeps scrolling: never fought") {
        const size_t n = r.fh.performs.size();
        for (int i = 0; i < 10; ++i) {
            REQUIRE(r.scroll_px(i % 2 ? -32 : 32, 0) == 1); /* the subject stays in the box */
            r.layout();
            r.steps(100);
        }
        CHECK(r.fh.performs.size() == n);
    }
    SUBCASE("a stray move during the hold") {
        r.steps(1500);
        REQUIRE(r.px_value("rest_hold") == 1);
        REQUIRE(r.scroll_px(5, 0) == 1);
        r.layout();
        r.step();
        CHECK(r.px_value("rest_hold") == 0);
    }
    /* then it settles to residual 0 and holds there */
    r.steps(1500);
    CHECK(r.fh.state.map_offset_x == 0);
    CHECK(r.fh.state.map_offset_y == 0);
    CHECK(r.px_value("rest_hold") == 1);
    const size_t m = r.fh.performs.size();
    r.steps(2000);
    CHECK(r.fh.performs.size() == m);
}

TEST_CASE("camera: px a dead box under a step still rests on the grid, quiet") {
    /* dead box 0, 2 or 10 (640x480): no grid position may keep the subject in it, so the settle
       goes to the nearest and the hold keeps follow from pulling the view back */
    for (const int box : {0, 2, 10})
        for (const auto &d : kDirs) {
            CAPTURE(box);
            CAPTURE(d[0]);
            CAPTURE(d[1]);
            CamRig r(true);
            REQUIRE(fgp_tunable_set(r.ctx, "camera.dead_box_w", box) == FGP_OK);
            REQUIRE(fgp_tunable_set(r.ctx, "camera.dead_box_h", box) == FGP_OK);
            r.steps(100);
            walk_px(r, d[0], d[1], 2700, 0, [](uint64_t) {});
            r.steps(2000);
            CHECK(r.fh.state.map_offset_x == 0);
            CHECK(r.fh.state.map_offset_y == 0);
            CHECK(r.px_value("rest_hold") == 1);
            /* the subject is off by at most half a step from the view centre */
            CHECK(std::abs(r.dx()) <= kStepX / 2 + 1);
            CHECK(std::abs(r.dy()) <= kStepY / 2 + 1);
            const size_t n = r.fh.performs.size();
            r.steps(3000);
            CHECK(r.fh.performs.size() == n);
        }
}

TEST_CASE("camera: px parked settles to the nearest grid position only") {
    CamRig r(true);
    settle_at_edge(r);
    r.lt(true);
    r.steps(500); /* held past camera.tap_ms: the release is not a tap */
    REQUIRE(r.mode() == cam::Mode::Look);
    /* the view off the grid by 14 px right, the subject 95 px right of it: the nearest grid
       position (14 px left) puts the subject past the box, the next one (18 px right) would not */
    REQUIRE(r.scroll_px(14, 0) == 1);
    r.layout();
    REQUIRE(r.fh.state.map_offset_x == -14);
    r.set_player_world(r.cam_x + 95, r.player_wy());
    r.steps(100);
    r.lt(false);
    r.step();
    REQUIRE(r.mode() == cam::Mode::Parked);
    const int cam0 = r.cam_x;
    const size_t from = r.px_moves.size();
    r.steps(1500);
    CHECK(r.mode() == cam::Mode::Parked);
    CHECK(r.fh.state.map_offset_x == 0);
    CHECK(r.fh.state.map_offset_y == 0);
    CHECK(r.cam_x - cam0 == -14); /* the camera stays put but for the nearest grid position */
    for (size_t i = from; i < r.px_moves.size(); ++i)
        CHECK(r.px_moves[i].first <= 0);
    CHECK(r.dx() == 109); /* past the box: parked does not prefer the box */
    CHECK(r.px_value("rest_hold") == 1);
    const size_t n = r.fh.performs.size();
    r.steps(2000);
    CHECK(r.fh.performs.size() == n);
}

TEST_CASE("camera: px a tap recentre that ends short falls back to the CENTER_ON cut") {
    CamRig r(true);
    REQUIRE(fgp_tunable_set(r.ctx, "camera.settle_ms", 0) == FGP_OK);
    auto tap = [&r]() {
        r.lt(true);
        r.step();
        r.lt(false);
        r.step();
        REQUIRE(r.mode() == cam::Mode::Return);
    };
    SUBCASE("refused at a limit before the player") {
        r.walk_hex(90, 40); /* inside the box: follow leaves it */
        r.steps(500);
        REQUIRE(r.px_cmds == 0);
        r.lim_x_max = r.cam_x + 50;
        tap();
        const uint64_t t0 = r.t_ms;
        while (r.center_cmds == 0 && r.t_ms - t0 < 2000)
            r.step();
        CHECK(r.center_cmds == 1);
        CHECK(r.t_ms - t0 < 800); /* at the refusal, not the guard */
        /* the cut: the player's grid cell at the centre (the fake engine's CENTER_ON) */
        CHECK(std::abs(r.dx()) <= kStepX / 2);
        CHECK(std::abs(r.dy()) <= kStepY / 2);
        CHECK(r.mode() == cam::Mode::Follow);
        r.steps(1500);
        CHECK(r.center_cmds == 1); /* one cut, no loop */
    }
    SUBCASE("timed out with the player off the view") {
        r.fh.perform_hook = [&r](const fgp_command &c) {
            return c.type == FGP_CMD_SCROLL_PX ? 1 : r.engine(c); /* takes it, moves nothing */
        };
        r.set_player_world(r.player_wx() + 700, r.player_wy()); /* past the view's right edge */
        r.steps(200);
        tap();
        r.steps(1500);
        CHECK(r.center_cmds == 1);
        CHECK(std::abs(r.dx()) <= kStepX / 2);
        CHECK(r.mode() == cam::Mode::Follow);
        r.steps(1500);
        CHECK(r.center_cmds == 1);
    }
    SUBCASE("timed out with the player on the view: no cut") {
        r.fh.perform_hook = [&r](const fgp_command &c) {
            return c.type == FGP_CMD_SCROLL_PX ? 1 : r.engine(c);
        };
        r.set_player_world(r.player_wx() + 300, r.player_wy());
        r.steps(200);
        tap();
        r.steps(1500);
        CHECK(r.center_cmds == 0);
        CHECK(r.mode() == cam::Mode::Follow);
    }
}

TEST_CASE("camera: px a settle refused in an enemy turn is retried at the turn boundary") {
    CamRig r(true);
    REQUIRE(fgp_tunable_set(r.ctx, "camera.recenter_on_turn", 0) == FGP_OK);
    /* the adapter refuses SCROLL_PX while the engine's own scrolling is off (enemy turns) */
    r.fh.perform_hook = [&r](const fgp_command &c) {
        if (c.type == FGP_CMD_SCROLL_PX && r.phase == FGP_PHASE_COMBAT_WAIT)
            return 0;
        return r.engine(c);
    };
    settle_at_edge(r);
    r.set_conditions({"combat", "player_turn"});
    r.phase = FGP_PHASE_COMBAT_TURN;
    r.steps(100);
    fgp_notify(r.ctx, FGP_N_PLAYER_TURN_END, 0, nullptr);
    r.set_conditions({"combat"});
    r.phase = FGP_PHASE_COMBAT_WAIT;
    r.steps(100);
    /* the view off the grid while the player stands: the settle is refused */
    REQUIRE(r.scroll_px(9, 0) == 1);
    r.layout();
    const size_t n = r.fh.performs.size();
    r.steps(2000);
    REQUIRE(r.fh.performs.size() > n); /* tried */
    REQUIRE(r.fh.state.map_offset_x == -9);
    fgp_notify(r.ctx, FGP_N_PLAYER_TURN_BEGIN, 0, nullptr);
    r.set_conditions({"combat", "player_turn"});
    r.phase = FGP_PHASE_COMBAT_TURN;
    r.steps(1500);
    CHECK(r.fh.state.map_offset_x == 0);
    CHECK(r.fh.state.map_offset_y == 0);
    CHECK(r.center_cmds == 0);
    const size_t m = r.fh.performs.size();
    r.steps(2000);
    CHECK(r.fh.performs.size() == m);
}
