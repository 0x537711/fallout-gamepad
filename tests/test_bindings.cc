/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Bindings and dispatch (L06): inheritance, "none", suppression on context change, key/host
 * actions, the movie two-press skip, stick clicks, requires, remapping, presets, variants. */

#include "bind_rig.h"

#include "input/gesture.h"

#include "cJSON.h"

#include <cstring>

using bindtest::contains;
using bindtest::kEscape;
using bindtest::Rig;
namespace bd = fgp::bindings;
namespace cx = fgp::context;
namespace g = fgp::gesture;

namespace {

bool has_issue(fgp_ctx *ctx, const char *code, const char *where = nullptr) {
    for (const fgp::Issue &is : bd::issues(*ctx))
        if (is.code == code && (!where || is.where.find(where) != std::string::npos))
            return true;
    return false;
}

std::string action_text(const bd::Binding *b, bd::Slot s) {
    return b ? b->act[int(s)].text : std::string("(unbound)");
}

} // namespace

TEST_CASE("bindings: the default data and both presets load without errors") {
    for (const char *preset : {"default", "southpaw", "x-wheel"}) {
        Rig r;
        r.tick();
        REQUIRE(bd::set_preset(*r.ctx, preset) == FGP_OK);
        CHECK(std::string(bd::preset(*r.ctx)) == preset);
        for (const fgp::Issue &is : bd::issues(*r.ctx))
            CHECK_MESSAGE(!is.error,
                          preset << ": " << is.code << " " << is.where << " " << is.message);
    }
    Rig r;
    r.tick();
    CHECK(bd::set_preset(*r.ctx, "nosuch") == FGP_E_NOT_FOUND);
}

TEST_CASE("bindings: an inherited binding is found and none blocks inheritance") {
    Rig r;
    r.fh.screen_tag = "mainmenu";
    r.tick();
    const bd::Binding *a = bd::lookup(*r.ctx, FGP_BTN_SOUTH);
    REQUIRE(a);
    CHECK(action_text(a, bd::Slot::Press) == "nav.activate");
    CHECK(std::string(cx::id_of(*r.ctx, a->context)) == "ui"); /* inherited from ui */
    CHECK(bd::stick_role(*r.ctx, bd::Stick::Left) == bd::Role::Nav);
    CHECK(bd::stick_role(*r.ctx, bd::Stick::Right) == bd::Role::Scroll);

    /* worldmap: the left stick steers the party, so its menu directions are "none" */
    r.fh.screen_tag = "worldmap";
    r.tick();
    CHECK(bd::lookup(*r.ctx, g::kLsUp) == nullptr);
    CHECK(bd::lookup(*r.ctx, FGP_BTN_DPAD_UP) != nullptr); /* still inherited from ui */
    CHECK(bd::stick_role(*r.ctx, bd::Stick::Left) == bd::Role::SteerParty);

    /* a mod layer can block one input on one screen */
    Rig m({R"({"bindings":{"contexts":{"mainmenu":{"inputs":{"x":"none"}}}}})"});
    m.fh.screen_tag = "mainmenu";
    m.tick();
    CHECK(bd::lookup(*m.ctx, FGP_BTN_WEST) == nullptr);
    m.fh.screen_tag = "options";
    m.tick();
    CHECK(action_text(bd::lookup(*m.ctx, FGP_BTN_WEST), bd::Slot::Press) == "nav.secondary");
}

TEST_CASE("bindings: nav actions dispatch with press and navigation repeat") {
    Rig r;
    r.fh.screen_tag = "mainmenu";
    r.tick();
    r.take_actions();
    r.down(FGP_BTN_DPAD_DOWN);
    r.tick();
    CHECK(bd::fired(*r.ctx, "nav.down", bd::Phase::Press));
    r.run(400); /* past the 350 ms repeat delay */
    r.up(FGP_BTN_DPAD_DOWN);
    r.tick();
    auto acts = r.take_actions();
    CHECK(contains(acts, "nav.down/press"));
    CHECK(contains(acts, "nav.down/repeat"));
    r.click(FGP_BTN_SOUTH);
    r.click(FGP_BTN_START);
    r.click(FGP_BTN_RSHOULDER);
    acts = r.take_actions();
    CHECK(contains(acts, "nav.activate/press"));
    CHECK(contains(acts, "nav.commit/press"));
    CHECK(contains(acts, "nav.region_next/press"));
    /* left-stick menu direction */
    r.pad.axes[FGP_AXIS_LY] = -0.9f;
    r.tick();
    r.pad.axes[FGP_AXIS_LY] = 0;
    r.tick();
    CHECK(contains(r.take_actions(), "nav.up/press"));
    /* View does nothing in menus (the hint peek is retired: glyph badges only) */
    r.down(FGP_BTN_BACK);
    r.tick();
    r.up(FGP_BTN_BACK);
    r.tick();
    CHECK(r.take_actions().empty());
}

TEST_CASE("bindings: a context change suppresses a held A") {
    SUBCASE("menu to menu: A held across the change does nothing until released") {
        Rig r;
        r.fh.screen_tag = "mainmenu";
        r.tick();
        r.down(FGP_BTN_SOUTH);
        r.tick();
        CHECK(bd::fired(*r.ctx, "nav.activate", bd::Phase::Press));
        r.fh.screen_tag = "dialogbox"; /* the press opened a box */
        r.tick();
        r.take_actions();
        r.run(500);
        r.up(FGP_BTN_SOUTH);
        r.tick();
        CHECK(r.take_actions().empty());
        r.click(FGP_BTN_SOUTH); /* a fresh press works */
        CHECK(contains(r.take_actions(), "nav.activate/press"));
    }
    SUBCASE("world tap A: a screen opening before the release eats the tap") {
        Rig r;
        r.fh.state.player_tile = 120;
        r.tick();
        r.take_actions();
        r.down(FGP_BTN_SOUTH);
        r.tick();
        r.fh.screen_tag = "dialog";
        r.tick();
        r.up(FGP_BTN_SOUTH);
        r.tick();
        r.tick();
        auto acts = r.take_actions();
        CHECK(!contains(acts, "world.interact/tap"));
        CHECK(!contains(acts, "nav.activate/press"));
    }
    SUBCASE("a press on the tick of the change is dropped") {
        Rig r;
        r.fh.screen_tag = "mainmenu";
        r.tick();
        r.down(FGP_BTN_SOUTH);
        r.fh.screen_tag = "credits";
        r.tick();
        r.up(FGP_BTN_SOUTH);
        r.tick();
        CHECK(r.take_actions().empty());
    }
}

TEST_CASE("bindings: key:escape reaches inject_key with the resolved code") {
    Rig r;
    r.fh.screen_tag = "credits";
    r.tick();
    r.click(FGP_BTN_EAST);
    REQUIRE(r.fh.key_events.size() == 2);
    CHECK(r.fh.key_events[0].key == kEscape);
    CHECK(r.fh.key_events[0].down);
    CHECK(r.fh.key_events[1].key == kEscape);
    CHECK(!r.fh.key_events[1].down);
}

TEST_CASE("bindings: movie two-press skip") {
    SUBCASE("two presses within 3 s inject Esc once") {
        Rig r;
        r.fh.screen_tag = "movie";
        r.tick();
        r.click(FGP_BTN_EAST);
        CHECK(r.key_downs(kEscape) == 0);
        bool toast = false;
        for (const std::string &e : r.events)
            toast = toast || e.find("Press again to skip") != std::string::npos;
        CHECK(toast);
        r.run(2000);
        r.click(FGP_BTN_START); /* B then Menu counts */
        CHECK(r.key_downs(kEscape) == 1);
        r.run(100);
        r.click(FGP_BTN_EAST); /* re-arms, does not skip */
        CHECK(r.key_downs(kEscape) == 1);
    }
    SUBCASE("one press alone does nothing, and a press after the window re-arms") {
        Rig r;
        r.fh.screen_tag = "movie";
        r.tick();
        r.click(FGP_BTN_EAST);
        r.run(5000);
        CHECK(r.key_downs(kEscape) == 0);
        r.click(FGP_BTN_EAST);
        CHECK(r.key_downs(kEscape) == 0);
        r.click(FGP_BTN_EAST);
        CHECK(r.key_downs(kEscape) == 1);
    }
    SUBCASE("A never skips") {
        Rig r;
        r.fh.screen_tag = "movie";
        r.tick();
        for (int i = 0; i < 4; ++i)
            r.click(FGP_BTN_SOUTH);
        CHECK(r.key_downs(kEscape) == 0);
    }
    SUBCASE("hold mode (guard.movie_skip_mode = hold)") {
        Rig r;
        REQUIRE(fgp_tunable_set(r.ctx, "guard.movie_skip_mode", 1) == FGP_OK);
        r.fh.screen_tag = "movie";
        r.tick();
        r.click(FGP_BTN_EAST);
        r.click(FGP_BTN_EAST);
        CHECK(r.key_downs(kEscape) == 0);
        r.down(FGP_BTN_EAST);
        r.run(900);
        r.up(FGP_BTN_EAST);
        r.tick();
        CHECK(r.key_downs(kEscape) == 1);
    }
}

TEST_CASE("bindings: death screen ignores input during its entry guard") {
    Rig r;
    r.fh.screen_tag = "death";
    r.tick();
    r.click(FGP_BTN_SOUTH);
    CHECK(r.key_downs(kEscape) == 0);
    r.run(1100);
    r.click(FGP_BTN_SOUTH);
    CHECK(r.key_downs(kEscape) == 1);
}

TEST_CASE("bindings: host actions are queued and performed at the safe point") {
    Rig r;
    r.fh.state.player_tile = 120;
    r.tick();
    r.click(FGP_BTN_DPAD_UP); /* host:swap_hands */
    CHECK(bd::queued_commands(*r.ctx) == 1);
    CHECK(r.fh.performs.empty());
    fgp_safe_point(r.ctx, FGP_PHASE_WORLD);
    REQUIRE(r.fh.performs.size() == 1);
    CHECK(r.fh.performs[0].cmd.type == FGP_CMD_HOST_ACTION);
    CHECK(r.fh.performs[0].cmd.arg == r.fh.actions["swap_hands"]);
    CHECK(bd::queued_commands(*r.ctx) == 0);
    /* a context change drops what is queued */
    r.click(FGP_BTN_DPAD_UP);
    r.fh.screen_tag = "dialog";
    r.tick();
    CHECK(bd::queued_commands(*r.ctx) == 0);
}

TEST_CASE("bindings: world held modes and wheels push and pop overlays") {
    Rig r;
    r.fh.state.player_tile = 120;
    r.tick();
    /* LT held: world.look; tap: camera.center */
    r.pad.axes[FGP_AXIS_LT] = 1.0f;
    r.tick();
    CHECK(r.top() == "world.look");
    /* owner, 2026-12-21: the left stick pans, the right stick keeps browsing */
    CHECK(bd::stick_role(*r.ctx, bd::Stick::Left) == bd::Role::Pan);
    CHECK(bd::stick_role(*r.ctx, bd::Stick::Right) == bd::Role::Select);
    r.pad.axes[FGP_AXIS_LT] = 0;
    r.tick();
    CHECK(r.top() == "world.walk");
    CHECK(contains(r.take_actions(), "camera.center/tap"));

    /* the bare right stick browses; LB held (exploration): world.loot, D-pad steps lootables */
    CHECK(bd::stick_role(*r.ctx, bd::Stick::Right) == bd::Role::Select);
    r.down(FGP_BTN_LSHOULDER);
    r.tick();
    CHECK(r.top() == "world.loot");
    CHECK(bd::stick_role(*r.ctx, bd::Stick::Left) == bd::Role::Walk);
    CHECK(bd::stick_role(*r.ctx, bd::Stick::Right) == bd::Role::Select);
    r.take_actions();
    r.click(FGP_BTN_DPAD_RIGHT);
    auto acts = r.take_actions();
    CHECK(contains(acts, "target.next_loot/press"));
    CHECK(!contains(acts, "target.next/press"));
    r.up(FGP_BTN_LSHOULDER);
    r.tick();
    CHECK(r.top() == "world.walk");
    r.take_actions();
    r.click(FGP_BTN_DPAD_RIGHT);
    acts = r.take_actions();
    CHECK(contains(acts, "target.next/press"));
    CHECK(!contains(acts, "target.next_loot/press"));

    /* tap A: the default action */
    r.click(FGP_BTN_SOUTH);
    r.tick();
    acts = r.take_actions();
    CHECK(contains(acts, "world.interact/tap"));

    /* walking, then hold A: the wheel takes the left stick (no walking), release centred cancels,
     * and walking resumes only after the stick has been neutral */
    r.pad.axes[FGP_AXIS_LX] = 1.0f;
    r.tick();
    float wx = 0, wy = 0;
    CHECK(bd::stick(*r.ctx, bd::Role::Walk, &wx, &wy));
    CHECK(wx > 0.5f);
    r.down(FGP_BTN_SOUTH);
    r.run(320);
    CHECK(r.chain() == "radial.object>global");
    CHECK(bd::stick_role(*r.ctx, bd::Stick::Left) == bd::Role::Wheel);
    CHECK(!bd::stick(*r.ctx, bd::Role::Walk, &wx, &wy));
    r.pad.axes[FGP_AXIS_LX] = 0;
    r.tick();
    r.run(200); /* past the aim latch */
    r.up(FGP_BTN_SOUTH);
    r.tick();
    CHECK(r.top() == "world.walk");
    acts = r.take_actions();
    CHECK(contains(acts, "radial.open:object/open"));
    CHECK(!contains(acts, "world.interact/tap"));
    /* aimed with the left stick, released while still deflected: picks; the stick stays gated */
    r.down(FGP_BTN_SOUTH);
    r.run(320);
    r.pad.axes[FGP_AXIS_LX] = 1.0f;
    r.tick();
    r.up(FGP_BTN_SOUTH);
    r.tick();
    CHECK(r.top() == "world.walk");
    r.tick();
    CHECK(bd::stick(*r.ctx, bd::Role::Walk, &wx, &wy));
    CHECK(wx == 0.0f);
    r.pad.axes[FGP_AXIS_LX] = 0;
    r.tick();
    r.pad.axes[FGP_AXIS_LX] = 1.0f;
    r.tick();
    CHECK(bd::stick(*r.ctx, bd::Role::Walk, &wx, &wy));
    CHECK(wx > 0.5f);
    r.pad.axes[FGP_AXIS_LX] = 0;
    r.tick();
    r.take_actions();

    /* tap RB does nothing */
    r.click(FGP_BTN_RSHOULDER);
    r.tick();
    CHECK(r.top() == "world.walk");
    CHECK(r.take_actions().empty());

    /* hold RB: the action wheel opens, steered by the right stick; released with nothing aimed it
     * closes */
    r.down(FGP_BTN_RSHOULDER);
    r.run(320);
    CHECK(r.chain() == "radial.object>global");
    CHECK(bd::stick_role(*r.ctx, bd::Stick::Right) == bd::Role::Wheel);
    r.up(FGP_BTN_RSHOULDER);
    r.tick();
    CHECK(r.top() == "world.walk");
    acts = r.take_actions();
    CHECK(contains(acts, "radial.open:object/open"));

    /* aimed release picks and closes */
    r.down(FGP_BTN_RSHOULDER);
    r.run(320);
    r.pad.axes[FGP_AXIS_RX] = 1.0f;
    r.tick();
    r.up(FGP_BTN_RSHOULDER);
    r.tick();
    r.pad.axes[FGP_AXIS_RX] = 0;
    r.tick();
    CHECK(r.top() == "world.walk");
    bool aimed = false;
    for (const std::string &e : r.events)
        aimed = aimed || e.find("\"phase\":\"release\"") != std::string::npos;
    CHECK(aimed);

    /* hold Menu: the shortcuts wheel stays open when released with nothing aimed; B closes */
    r.down(FGP_BTN_START);
    r.run(320);
    CHECK(r.chain() == "radial.shortcuts>global");
    r.up(FGP_BTN_START);
    r.tick();
    CHECK(r.top() == "radial.shortcuts");
    r.click(FGP_BTN_EAST);
    CHECK(r.top() == "world.walk");
    acts = r.take_actions();
    CHECK(contains(acts, "radial.close/press"));
}

TEST_CASE("bindings: the loot modifier is exploration only; combat keeps LB free") {
    Rig r;
    r.fh.state.player_tile = 120;
    r.tick();
    const bd::Binding *lb = bd::lookup(*r.ctx, FGP_BTN_LSHOULDER);
    REQUIRE(lb);
    CHECK(lb->spec.kind == g::Kind::HeldMode);
    r.set_conditions({"combat", "player_turn"});
    r.tick();
    CHECK(r.top() == "combat.turn");
    CHECK(bd::lookup(*r.ctx, FGP_BTN_LSHOULDER) == nullptr);
    r.take_actions();
    r.down(FGP_BTN_LSHOULDER);
    r.tick();
    CHECK(r.top() == "combat.turn");
    CHECK(r.take_actions().empty());
    r.up(FGP_BTN_LSHOULDER);
    r.tick();
}

TEST_CASE("bindings: hold-to-confirm and tap/hold shapes come from the data") {
    Rig r;
    r.fh.state.player_tile = 120;
    r.tick();
    const bd::Binding *y = bd::lookup(*r.ctx, FGP_BTN_NORTH);
    REQUIRE(y);
    CHECK(y->spec.kind == g::Kind::HoldConfirm);
    CHECK(y->confirm == "hold.enter_combat_ms");
    r.set_conditions({"combat", "player_turn"});
    r.tick();
    y = bd::lookup(*r.ctx, FGP_BTN_NORTH);
    REQUIRE(y);
    CHECK(y->confirm == "hold.end_turn_ms");
    CHECK(std::string(cx::id_of(*r.ctx, y->context)) == "combat.turn");
    CHECK(bd::stick_role(*r.ctx, bd::Stick::Left) == bd::Role::Dest);
    r.run(50);
    r.down(FGP_BTN_NORTH);
    r.run(450);
    r.up(FGP_BTN_NORTH);
    r.tick();
    fgp_safe_point(r.ctx, FGP_PHASE_COMBAT_TURN);
    REQUIRE(r.fh.performs.size() == 1); /* combat.end (X01): no combat.can_end answer, end turn */
    CHECK(r.fh.performs[0].cmd.arg == r.fh.actions["end_turn"]);
}

TEST_CASE("bindings: toggle variants follow the hold.*_mode tunables") {
    Rig r;
    r.fh.state.player_tile = 120;
    r.tick();
    const bd::Binding *a = bd::lookup(*r.ctx, FGP_BTN_RSHOULDER);
    REQUIRE(a);
    CHECK(a->spec.kind == g::Kind::HoldRelease);
    CHECK(!a->spec.toggle);
    REQUIRE(fgp_tunable_set(r.ctx, "hold.radial_mode", 1) == FGP_OK); /* toggle */
    r.tick();
    a = bd::lookup(*r.ctx, FGP_BTN_RSHOULDER);
    REQUIRE(a);
    CHECK(a->spec.toggle);
    REQUIRE(fgp_tunable_set(r.ctx, "hold.camera_mode", 1) == FGP_OK);
    r.tick();
    const bd::Binding *lt = bd::lookup(*r.ctx, g::kLT);
    REQUIRE(lt);
    CHECK(lt->spec.kind == g::Kind::Press);
    CHECK(action_text(lt, bd::Slot::Press) == "camera.look_toggle");
    REQUIRE(fgp_tunable_set(r.ctx, "hold.aimed_shot_on_hold", 0) == FGP_OK);
    r.set_conditions({"combat", "player_turn"});
    r.tick();
    const bd::Binding *rt = bd::lookup(*r.ctx, g::kRT);
    REQUIRE(rt);
    CHECK(rt->act[int(bd::Slot::Hold)].kind == bd::ActKind::None);
}

TEST_CASE("bindings: stick clicks") {
    SUBCASE("L3 is never bindable; R3 only where the right stick is idle") {
        Rig r({R"({"bindings":{"contexts":{
            "world":   {"sticks":{"rs":"off"},"inputs":{"l3":"host:options","r3":"host:inventory"}},
            "ui":      {"inputs":{"r3":"nav.commit"}},
            "options": {"inputs":{"l3":"none"}} }}})"});
        r.fh.state.player_tile = 120;
        r.tick();
        CHECK(has_issue(r.ctx, "bind.stick_click", "$.bindings.contexts.world.inputs.l3"));
        CHECK(has_issue(r.ctx, "bind.stick_click", "$.bindings.contexts.ui.inputs.r3"));
        CHECK(!has_issue(r.ctx, "bind.stick_click", "world.inputs.r3"));
        CHECK(!has_issue(r.ctx, "bind.stick_click", "options"));
        CHECK(bd::lookup(*r.ctx, FGP_BTN_LSTICK) == nullptr);
        REQUIRE(bd::lookup(*r.ctx, FGP_BTN_RSTICK));

        /* R3 works while the right stick is idle ... */
        r.click(FGP_BTN_RSTICK);
        CHECK(bd::queued_commands(*r.ctx) == 1);
        /* ... and is ignored while a held mode is on (hold LT) */
        r.pad.axes[FGP_AXIS_LT] = 1.0f;
        r.tick();
        r.click(FGP_BTN_RSTICK);
        CHECK(bd::queued_commands(*r.ctx) == 1);
        r.pad.axes[FGP_AXIS_LT] = 0;
        r.tick();
        /* the ui R3 entry was refused: nothing bound on screens */
        r.fh.screen_tag = "options";
        r.tick();
        CHECK(bd::lookup(*r.ctx, FGP_BTN_RSTICK) == nullptr);
    }
    SUBCASE("a stick click cannot be remapped onto another input") {
        Rig r({R"({"bindings":{"remap":{"l3":"a","r3":"menu"}}})"});
        r.tick();
        CHECK(has_issue(r.ctx, "bind.remap_stick_click", "$.bindings.remap.l3"));
        CHECK(has_issue(r.ctx, "bind.remap_stick_click", "$.bindings.remap.r3"));
        r.fh.screen_tag = "mainmenu";
        r.tick();
        r.take_actions();
        r.click(FGP_BTN_LSTICK);
        CHECK(r.take_actions().empty());
    }
}

TEST_CASE("bindings: required actions cannot be left unbound") {
    Rig r({R"({"bindings":{"contexts":{"ui":{"inputs":{"b":"none","x":"nav.back"}},
                                         "mainmenu":{"inputs":{"a":"none"}}}}})"});
    r.fh.screen_tag = "mainmenu";
    r.tick();
    CHECK(has_issue(r.ctx, "bind.required_unbound", "mainmenu"));
    /* mainmenu's change and its chain were reverted: A activates again; ui's own change (back on
       X) keeps everything required in ui itself, so it stays */
    CHECK(action_text(bd::lookup(*r.ctx, FGP_BTN_SOUTH), bd::Slot::Press) == "nav.activate");
    /* user diffs with errors fall back to the default entry */
    Rig q({R"({"bindings":{"contexts":{"ui":{"inputs":{"a":"nav.nosuch"}}}}})"});
    q.fh.screen_tag = "mainmenu";
    q.tick();
    CHECK(has_issue(q.ctx, "bind.unknown_action", "$.bindings.contexts.ui.inputs.a"));
    CHECK(action_text(bd::lookup(*q.ctx, FGP_BTN_SOUTH), bd::Slot::Press) == "nav.activate");
}

TEST_CASE("bindings: data errors carry stable codes and JSON paths") {
    Rig r({R"({"bindings":{"contexts":{
        "nosuchctx": {"inputs":{"a":"nav.up"}},
        "options": {"sticks":{"ls":"sideways"},
                    "inputs":{"zz":"nav.up",
                              "a":{"press":"nav.activate","tap":"nav.back"},
                              "x":{"tap":"key:nosuchkey"},
                              "y":{"hold":"nav.tertiary","threshold":"no.such_tunable"},
                              "lb":"cmd:bogus"}}}}})"});
    r.tick();
    CHECK(has_issue(r.ctx, "bind.unknown_context"));
    CHECK(has_issue(r.ctx, "bind.bad_role", "options.sticks.ls"));
    CHECK(has_issue(r.ctx, "bind.unknown_input", "options.inputs.zz"));
    CHECK(has_issue(r.ctx, "bind.shape", "options.inputs.a"));
    CHECK(has_issue(r.ctx, "bind.unresolved_key", "options.inputs.x.tap"));
    CHECK(has_issue(r.ctx, "bind.unknown_tunable", "options.inputs.y.threshold"));
    CHECK(has_issue(r.ctx, "bind.bad_action", "options.inputs.lb"));
}

TEST_CASE("bindings: remap and sequences") {
    Rig r({R"({"bindings":{"remap":{"a":"b","b":"a"},
              "contexts":{"credits":{"inputs":{"y":"seq:[key:escape, key:return]",
                                               "x":["key:return","key:escape"]}}}}})"});
    r.fh.screen_tag = "mainmenu";
    r.tick();
    r.take_actions();
    r.click(FGP_BTN_EAST); /* physical B acts as A */
    CHECK(contains(r.take_actions(), "nav.activate/press"));
    r.fh.screen_tag = "credits";
    r.tick();
    r.fh.key_events.clear(); /* the focus fallback ladder's Enter for the main menu's A */
    r.click(FGP_BTN_NORTH);
    r.click(FGP_BTN_WEST);
    REQUIRE(r.fh.key_events.size() == 8);
    CHECK(r.fh.key_events[0].key == kEscape);
    CHECK(r.fh.key_events[2].key == bindtest::kReturn);
    CHECK(r.fh.key_events[4].key == bindtest::kReturn);
    CHECK(r.fh.key_events[6].key == kEscape);
}

TEST_CASE("bindings: southpaw preset swaps sticks, bumpers and triggers") {
    Rig r({R"({"bindings":{"preset":"southpaw"}})"});
    r.fh.state.player_tile = 120;
    r.tick();
    CHECK(std::string(bd::preset(*r.ctx)) == "southpaw");
    r.pad.axes[FGP_AXIS_RX] = 0.8f; /* physical right stick walks */
    r.tick();
    float x = 0, y = 0;
    CHECK(bd::stick(*r.ctx, bd::Role::Walk, &x, &y));
    CHECK(x > 0.5f);
    r.pad.axes[FGP_AXIS_RX] = 0;
    r.tick();
    /* the physical left stick browses */
    r.pad.axes[FGP_AXIS_LX] = 0.8f;
    r.tick();
    CHECK(bd::stick(*r.ctx, bd::Role::Select, &x, &y));
    CHECK(x > 0.5f);
    r.pad.axes[FGP_AXIS_LX] = 0;
    r.tick();
    /* physical LB is the logical RB: the action wheel (aimed with the physical left stick) */
    CHECK(bd::lookup(*r.ctx, FGP_BTN_RSHOULDER) != nullptr);
    /* physical RB is the logical LB: held, the loot modifier */
    r.down(FGP_BTN_RSHOULDER);
    r.tick();
    CHECK(r.top() == "world.loot");
    r.up(FGP_BTN_RSHOULDER);
    r.tick();
    CHECK(r.top() == "world.walk");
    /* in menus the physical right stick moves the focus */
    r.fh.screen_tag = "mainmenu";
    r.tick();
    r.tick(); /* the stick gate set by the context change opens on a neutral frame */
    r.take_actions();
    r.pad.axes[FGP_AXIS_RY] = 0.9f;
    r.tick();
    r.pad.axes[FGP_AXIS_RY] = 0;
    r.tick();
    CHECK(contains(r.take_actions(), "nav.down/press"));
    r.pad.axes[FGP_AXIS_LY] = 0.9f; /* the left stick scrolls now; no focus move */
    r.tick();
    r.pad.axes[FGP_AXIS_LY] = 0;
    r.tick();
    CHECK(!contains(r.take_actions(), "nav.down/press"));
    CHECK(bd::stick(*r.ctx, bd::Role::Scroll, &x, &y));
}

TEST_CASE("bindings: stick() reads zero on a gated right stick, also with swapped sticks") {
    float x = 0, y = 0;
    SUBCASE("default preset") {
        Rig r;
        r.fh.state.player_tile = 120;
        r.tick();
        r.pad.axes[FGP_AXIS_RX] = 0.8f;
        r.tick();
        CHECK(bd::stick(*r.ctx, bd::Role::Select, &x, &y));
        CHECK(x > 0.5f);
        fgp_notify(r.ctx, FGP_N_FOCUS_LOST, 0, nullptr);
        for (int i = 0; i < 5; ++i) {
            r.tick();
            CHECK(bd::stick(*r.ctx, bd::Role::Select, &x, &y));
            CHECK(x == 0);
            CHECK(y == 0);
        }
        CHECK_FALSE(g::engine(*r.ctx)->rs_live());
        r.pad.axes[FGP_AXIS_RX] = 0;
        r.tick();
        CHECK(g::engine(*r.ctx)->rs_live());
        r.pad.axes[FGP_AXIS_RX] = 0.8f;
        r.tick();
        CHECK(bd::stick(*r.ctx, bd::Role::Select, &x, &y));
        CHECK(x > 0.5f);
    }
    SUBCASE("southpaw: the physical left stick is the gated logical right") {
        Rig r({R"({"bindings":{"preset":"southpaw"}})"});
        r.fh.state.player_tile = 120;
        r.tick();
        r.pad.axes[FGP_AXIS_LX] = 0.8f; /* logical right: browse */
        r.pad.axes[FGP_AXIS_RX] = 0.8f; /* logical left: walk */
        r.tick();
        fgp_notify(r.ctx, FGP_N_FOCUS_LOST, 0, nullptr);
        r.tick();
        r.tick();
        CHECK(bd::stick(*r.ctx, bd::Role::Select, &x, &y));
        CHECK(x == 0);
        CHECK(bd::stick(*r.ctx, bd::Role::Walk, &x, &y));
        CHECK(x == 0);
        /* the physical left centres: the logical right counts, the logical left still waits */
        r.pad.axes[FGP_AXIS_LX] = 0;
        r.tick();
        CHECK(g::engine(*r.ctx)->rs_live());
        CHECK_FALSE(g::engine(*r.ctx)->ls_live());
        r.pad.axes[FGP_AXIS_LX] = 0.8f;
        r.tick();
        CHECK(bd::stick(*r.ctx, bd::Role::Select, &x, &y));
        CHECK(x > 0.5f);
        CHECK(bd::stick(*r.ctx, bd::Role::Walk, &x, &y));
        CHECK(x == 0);
        /* the physical right centres: walking counts again */
        r.pad.axes[FGP_AXIS_RX] = 0;
        r.tick();
        CHECK(g::engine(*r.ctx)->ls_live());
        r.pad.axes[FGP_AXIS_RX] = 0.8f;
        r.tick();
        CHECK(bd::stick(*r.ctx, bd::Role::Walk, &x, &y));
        CHECK(x > 0.5f);
    }
}

TEST_CASE("bindings: x-wheel preset (standing decision 3)") {
    Rig r({R"({"bindings":{"preset":"x-wheel"}})"});
    r.fh.state.player_tile = 120;
    r.tick();
    r.click(FGP_BTN_WEST);
    CHECK(r.top() == "radial.object");
    r.click(FGP_BTN_EAST);
    CHECK(r.top() == "world.walk");
}

TEST_CASE("bindings: the state dump lists the active bindings") {
    Rig r;
    r.fh.screen_tag = "mainmenu";
    r.tick();
    char *json = nullptr;
    REQUIRE(fgp_debug_state_json(r.ctx, &json) == FGP_OK);
    std::string s = json;
    fgp_free(json);
    CHECK(s.find("\"bindings\":{\"preset\":\"default\"") != std::string::npos);
    CHECK(s.find("\"nav.activate\"") != std::string::npos);
}

namespace {

/* Press physical input `name` (a button, a trigger or a stick direction, "rs_left" included)
   on the rig's pad, or release everything with an empty name. */
void press_physical(Rig &r, const std::string &name) {
    r.pad.buttons = 0;
    for (float &a : r.pad.axes)
        a = 0;
    if (name.empty())
        return;
    struct Dir {
        const char *name;
        int axis;
        float v;
    };
    static const Dir kDirs[] = {{"ls_up", FGP_AXIS_LY, -0.9f},   {"ls_down", FGP_AXIS_LY, 0.9f},
                                {"ls_left", FGP_AXIS_LX, -0.9f}, {"ls_right", FGP_AXIS_LX, 0.9f},
                                {"rs_up", FGP_AXIS_RY, -0.9f},   {"rs_down", FGP_AXIS_RY, 0.9f},
                                {"rs_left", FGP_AXIS_RX, -0.9f}, {"rs_right", FGP_AXIS_RX, 0.9f},
                                {"lt", FGP_AXIS_LT, 1.0f},       {"rt", FGP_AXIS_RT, 1.0f}};
    for (const Dir &d : kDirs)
        if (name == d.name) {
            r.pad.axes[d.axis] = d.v;
            return;
        }
    const int b = bd::input_index(name.c_str());
    REQUIRE_MESSAGE((b >= 0 && b < FGP_BTN_COUNT), name);
    r.pad.buttons = 1u << b;
}

} // namespace

TEST_CASE("bindings: physical_name inverts remap and swap_sticks for every input") {
    for (const char *preset : {"default", "southpaw"}) {
        Rig r({std::string(R"({"bindings":{"preset":")") + preset + "\"}}"});
        r.tick();
        REQUIRE(std::string(bd::preset(*r.ctx)) == preset);
        fgp::gesture::Engine *eng = fgp::gesture::engine(*r.ctx);
        REQUIRE(eng);
        for (int logical = 0; logical < fgp::gesture::kInputCount; ++logical) {
            const std::string lname = fgp::gesture::input_name(logical);
            bool right = false;
            const std::string phys = bd::physical_name(*r.ctx, logical, &right);
            INFO(preset << ": logical " << lname << " <- physical " << phys);
            REQUIRE_FALSE(phys.empty());
            CHECK(right == (phys.compare(0, 3, "rs_") == 0));
            press_physical(r, phys);
            r.tick();
            r.tick();
            CHECK(eng->down(logical));
            press_physical(r, "");
            r.tick();
            r.tick();
        }
        /* the identity without a remap */
        if (std::string(preset) == "default")
            CHECK(bd::physical_name(*r.ctx, FGP_BTN_LSHOULDER, nullptr) == "lb");
    }
}

TEST_CASE("bindings: generation changes on preset, layer and tunable reloads") {
    Rig r;
    r.tick();
    const uint32_t g0 = bd::generation(*r.ctx);
    CHECK(g0 > 0);
    r.tick();
    CHECK(bd::generation(*r.ctx) == g0); /* nothing changed: no reload */
    REQUIRE(bd::set_preset(*r.ctx, "southpaw") == FGP_OK);
    const uint32_t g1 = bd::generation(*r.ctx);
    CHECK(g1 != g0);
    const char doc[] = R"({"bindings":{"contexts":{"world":{"inputs":{"lb":"camera.center"}}}}})";
    REQUIRE(fgp_load_data(r.ctx, doc, sizeof doc - 1, "layer") == FGP_OK);
    r.tick();
    const uint32_t g2 = bd::generation(*r.ctx);
    CHECK(g2 != g1);
    REQUIRE(fgp_tunable_set(r.ctx, "hold.radial_mode", 1) == FGP_OK);
    r.tick();
    CHECK(bd::generation(*r.ctx) != g2);
}

namespace {

/* modules.<mod>.<key> of the state JSON as text ("" when absent) */
std::string module_value(fgp_ctx *ctx, const char *mod, const char *key) {
    char *json = nullptr;
    REQUIRE(fgp_debug_state_json(ctx, &json) == FGP_OK);
    cJSON *root = cJSON_Parse(json);
    fgp_free(json);
    REQUIRE(root);
    const cJSON *v =
        cJSON_GetObjectItem(cJSON_GetObjectItem(cJSON_GetObjectItem(root, "modules"), mod), key);
    std::string out = cJSON_IsString(v)   ? v->valuestring
                      : cJSON_IsNumber(v) ? std::to_string(v->valueint)
                      : cJSON_IsBool(v)   ? (cJSON_IsTrue(v) ? "true" : "false")
                                          : "";
    cJSON_Delete(root);
    return out;
}

} // namespace

TEST_CASE("bindings: in someone else's turn nothing queued runs, then or on the next turn (F1)") {
    Rig r;
    r.fh.state.player_tile = 120;
    r.fh.state.cursor_mode = FGP_CURSOR_MOVE;
    r.set_conditions({"combat", "player_turn"});
    r.run(50);
    /* the engine ticks the library while the others act: combat without player_turn */
    r.set_conditions({"combat"});
    r.run(50);
    CHECK(r.top() == "combat.wait");

    SUBCASE("tap Menu: host:options is queued, dropped at the wait safe point") {
        r.click(FGP_BTN_START);
        r.run(50);
        CHECK(contains(r.take_actions(), "host:options/tap"));
        CHECK(bd::queued_commands(*r.ctx) == 1);
        fgp_safe_point(r.ctx, FGP_PHASE_COMBAT_WAIT);
        CHECK(r.fh.performs.empty());
        CHECK(bd::queued_commands(*r.ctx) == 0);
        CHECK(module_value(r.ctx, "bindings", "wait_dropped") == "1");
        r.tick();
        CHECK(module_value(r.ctx, "hud", "toast") == "Enemy turn");
        /* the player's turn: nothing carried over */
        r.set_conditions({"combat", "player_turn"});
        r.run(50);
        fgp_safe_point(r.ctx, FGP_PHASE_COMBAT_TURN);
        CHECK(r.fh.performs.empty());
    }
    SUBCASE("a hold Y begun on the player's turn and confirming in the enemy turn ends nothing") {
        r.set_conditions({"combat", "player_turn"});
        r.run(50);
        r.down(FGP_BTN_NORTH);
        r.run(100);
        r.set_conditions({"combat"}); /* the turn ended (AP spent) under the held Y */
        r.run(500);
        fgp_safe_point(r.ctx, FGP_PHASE_COMBAT_WAIT);
        r.up(FGP_BTN_NORTH);
        r.run(50);
        fgp_safe_point(r.ctx, FGP_PHASE_COMBAT_WAIT);
        r.set_conditions({"combat", "player_turn"});
        r.run(50);
        fgp_safe_point(r.ctx, FGP_PHASE_COMBAT_TURN);
        CHECK(r.fh.performs.empty());
    }
}
