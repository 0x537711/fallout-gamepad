/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* world.interact / world.look / world.cancel, the "A <verb>" hint (A01, drawn by the hud) and tap
 * Menu = Options (the world bindings). */

#include "doctest.h"

#include "bind_rig.h"
#include "cJSON.h"
#include "overlay/drawlist.h"
#include "overlay/hud.h"
#include "world/act.h"
#include "world/focus.h"

#include <cstring>
#include <string>

using bindtest::Rig;
namespace act = fgp::world::act;
namespace wf = fgp::world::focus;

namespace {

struct WorldRig : Rig {
    WorldRig() {
        fh.state.player_tile = 5000;
        fh.state.player_x = 320;
        fh.state.player_y = 240;
        fh.state.screen_w = 640;
        fh.state.screen_h = 480;
        fh.state.map_generation = 1;
        fgp_object o;
        std::memset(&o, 0, sizeof o);
        o.handle = 7;
        o.kind = FGP_OBJ_DOOR;
        o.flags = FGP_OF_ON_SCREEN | FGP_OF_HAS_DEFAULT_ACTION;
        o.hot_x = 400;
        o.hot_y = 200;
        o.sprite_rect = {390, 170, 20, 40};
        o.hex_distance = 3;
        std::snprintf(o.name, sizeof o.name, "Door");
        REQUIRE(fgp_tunable_set(ctx, "ambient.enabled", 0) == FGP_OK); /* only choose() focuses */
        fgp_test::FakeObject f;
        f.obj = o;
        std::snprintf(f.target.name, sizeof f.target.name, "Door");
        std::snprintf(f.target.verb, sizeof f.target.verb, "Open");
        fh.objects.push_back(f);
        tick();
        click(FGP_BTN_GUIDE); /* pad mode: the hud draws only for the pad */
    }
    int performs_of(int32_t type) const {
        int n = 0;
        for (const fgp_test::PerformRecord &p : fh.performs)
            n += p.cmd.type == type;
        return n;
    }
    void safe() { fgp_safe_point(ctx, FGP_PHASE_WORLD); }
    int images() const { return ctx->draw_list.image_count; }
    /* the hud's world badge, "[A] <verb>" beside the name label (glyph id first) */
    bool draws_hint() const {
        return fgp::overlay::hud::world_badge(*ctx).rfind("a ", 0) == 0 &&
               fgp::overlay::hud::drawn_cmds(*ctx) > 0;
    }
};

} // namespace

TEST_CASE("world act: tap A interacts with the target, with none it does nothing") {
    WorldRig r;
    r.click(FGP_BTN_SOUTH);
    r.safe();
    CHECK(r.performs_of(FGP_CMD_INTERACT) == 0);

    wf::choose(*r.ctx, 7, wf::Source::Step);
    r.tick();
    CHECK(r.fh.highlights.back().handle == 7);
    CHECK(r.fh.highlights.back().style == FGP_HL_FOCUS);
    r.click(FGP_BTN_SOUTH);
    r.safe();
    REQUIRE(r.performs_of(FGP_CMD_INTERACT) == 1);
    const fgp_command &c = r.fh.performs.back().cmd;
    CHECK(c.target == 7);
    CHECK((c.phases & FGP_PHASE_WORLD) != 0);
    CHECK(c.map_generation == 1);
}

TEST_CASE("world act: tap Y looks, B drops the target and stops a walk") {
    WorldRig r;
    wf::choose(*r.ctx, 7, wf::Source::Step);
    r.tick();
    r.click(FGP_BTN_NORTH);
    r.safe();
    REQUIRE(r.performs_of(FGP_CMD_LOOK) == 1);
    CHECK(r.fh.performs.back().cmd.target == 7);

    r.fh.state.player_flags = FGP_PF_MOVING;
    r.tick();
    r.click(FGP_BTN_EAST);
    r.safe();
    CHECK(wf::info(*r.ctx).handle == FGP_HANDLE_NONE);
    CHECK(r.fh.highlights.back().style == FGP_HL_NONE);
    CHECK(r.performs_of(FGP_CMD_STOP_MOVE) == 1);
    /* with no target A does nothing again */
    r.click(FGP_BTN_SOUTH);
    r.safe();
    CHECK(r.performs_of(FGP_CMD_INTERACT) == 0);
}

TEST_CASE("world act: a vanished target is dropped before it is acted on") {
    WorldRig r;
    wf::choose(*r.ctx, 7, wf::Source::Step);
    r.tick();
    r.fh.objects.clear();
    r.click(FGP_BTN_SOUTH);
    r.safe();
    CHECK(r.performs_of(FGP_CMD_INTERACT) == 0);
    CHECK(wf::info(*r.ctx).handle == FGP_HANDLE_NONE);
}

TEST_CASE("world act: a map change drops the queued act") {
    WorldRig r;
    wf::choose(*r.ctx, 7, wf::Source::Step);
    r.tick();
    r.click(FGP_BTN_SOUTH);
    r.fh.state.map_generation = 2;
    r.tick();
    r.safe();
    CHECK(r.performs_of(FGP_CMD_INTERACT) == 0);
    CHECK(wf::info(*r.ctx).handle == FGP_HANDLE_NONE);
}

TEST_CASE("world act: the world badge reads [A] <verb> while there is a target") {
    WorldRig r;
    CHECK(!r.draws_hint());
    wf::choose(*r.ctx, 7, wf::Source::Step);
    r.tick();
    CHECK(act::hint_text(*r.ctx) == "A Open");
    CHECK(r.draws_hint());
    /* the rasteriser is asked once for an unchanged text */
    r.tick();
    r.tick();
    CHECK(r.draws_hint());
    r.fh.objects[0].target.verb[0] = 'U';
    r.fh.objects[0].target.verb[1] = 's';
    r.fh.objects[0].target.verb[2] = 'e';
    r.fh.objects[0].target.verb[3] = 0;
    r.tick();
    CHECK(act::hint_text(*r.ctx) == "A Use");
    r.click(FGP_BTN_EAST);
    CHECK(act::hint_text(*r.ctx).empty());
    CHECK(!r.draws_hint());
    CHECK(r.fh.live_buffers == 0);
}

TEST_CASE("world act: no world badge off the map") {
    WorldRig r;
    wf::choose(*r.ctx, 7, wf::Source::Step);
    r.tick();
    r.fh.screen_tag = "inventory";
    r.tick();
    CHECK(!r.draws_hint());
}

TEST_CASE("world act: while the right stick browses A does nothing (R02 drawn gate); the badge "
          "names the browsed thing's verb") {
    WorldRig r;
    wf::choose(*r.ctx, 7, wf::Source::Step);
    r.tick();
    REQUIRE(r.draws_hint());
    r.pad.axes[FGP_AXIS_RX] = 1.0f; /* a bare push browses */
    for (int i = 0; i < 30; ++i)
        r.tick();
    REQUIRE(wf::info(*r.ctx).browsing);
    CHECK(act::hint_text(*r.ctx).empty());
    CHECK(r.draws_hint() == (wf::info(*r.ctx).shown != FGP_HANDLE_NONE));
    /* B while pointing: the browse ends, nothing chosen; then the stick centres */
    r.down(FGP_BTN_EAST);
    r.tick();
    r.up(FGP_BTN_EAST);
    r.pad.axes[FGP_AXIS_RX] = 0;
    for (int i = 0; i < 5; ++i)
        r.tick();
    CHECK(wf::info(*r.ctx).handle == 7);
    CHECK(!wf::info(*r.ctx).browsing);
    CHECK(act::hint_text(*r.ctx) == "A Open");
    CHECK(r.draws_hint());
}

TEST_CASE("world act: state JSON section") {
    WorldRig r;
    wf::choose(*r.ctx, 7, wf::Source::Step);
    r.tick();
    char *json = nullptr;
    REQUIRE(fgp_debug_state_json(r.ctx, &json) == FGP_OK);
    cJSON *doc = cJSON_Parse(json);
    REQUIRE(doc);
    const cJSON *wa = cJSON_GetObjectItemCaseSensitive(
        cJSON_GetObjectItemCaseSensitive(doc, "modules"), "world_act");
    REQUIRE(wa);
    CHECK(std::string(cJSON_GetObjectItemCaseSensitive(wa, "hint")->valuestring) == "A Open");
    cJSON_Delete(doc);
    fgp_free(json);
}

TEST_CASE("bindings: tap Menu in the world is Options (host:options), in combat too") {
    WorldRig r;
    r.click(FGP_BTN_START);
    r.safe();
    REQUIRE(r.performs_of(FGP_CMD_HOST_ACTION) == 1);
    CHECK(r.fh.performs.back().cmd.arg == r.fh.actions["options"]);

    /* a hold opens the shortcuts wheel instead and does not press Options */
    r.fh.performs.clear();
    r.down(FGP_BTN_START);
    r.run(900);
    r.up(FGP_BTN_START);
    r.tick();
    r.safe();
    CHECK(r.performs_of(FGP_CMD_HOST_ACTION) == 0);
}

TEST_CASE(
    "world act: with the automatic focus on, tap A acts on the thing in front of the player") {
    WorldRig r;
    REQUIRE(fgp_tunable_set(r.ctx, "ambient.enabled", 1) == FGP_OK);
    r.run(600);
    r.click(FGP_BTN_SOUTH);
    r.safe();
    REQUIRE(r.performs_of(FGP_CMD_INTERACT) == 1);
    CHECK(r.fh.performs.back().cmd.target == 7);
    CHECK(act::hint_text(*r.ctx) == "A Open");
}
