/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Contexts (L06): resolution of every UX §2.8 row from FakeHost state, overlays, data errors. */

#include "bind_rig.h"

#include "cJSON.h"

#include <cstdlib>

using bindtest::Rig;
namespace cx = fgp::context;

TEST_CASE("context: the default data loads without errors") {
    Rig r;
    r.tick();
    for (const fgp::Issue &is : cx::issues(*r.ctx))
        CHECK_MESSAGE(!is.error, is.code << " " << is.where << " " << is.message);
    CHECK(cx::count(*r.ctx) >= 40);
}

TEST_CASE("context: every UX 2.8 row resolves to the right chain (table)") {
    struct Row {
        const char *screen; /* "" = none */
        std::vector<const char *> conditions;
        int32_t player_tile;
        const char *var; /* "" = none */
        int32_t cursor;
        const char *chain;
    };
    const std::vector<Row> rows = {
        /* world */
        {"", {}, 120, "", FGP_CURSOR_MOVE, "world.walk>world>global"},
        {"", {"combat", "player_turn"}, 120, "", FGP_CURSOR_MOVE, "combat.turn>world>global"},
        {"", {"combat"}, 120, "", FGP_CURSOR_MOVE, "combat.wait>global"},
        {"", {}, 120, "targeting.attack", FGP_CURSOR_CROSSHAIR, "targeting.attack>world>global"},
        {"", {"use_on"}, 120, "", FGP_CURSOR_USE, "targeting.use>world>global"},
        {"", {}, 120, "", FGP_CURSOR_USE, "targeting.use>world>global"},
        /* screens by tag */
        {"mainmenu", {}, -1, "", FGP_CURSOR_ARROW, "mainmenu>ui>global"},
        {"charselect", {}, -1, "", FGP_CURSOR_ARROW, "charselect>ui>global"},
        {"elevator", {}, 120, "", FGP_CURSOR_ARROW, "elevator>ui>global"},
        {"dialogbox", {}, 120, "", FGP_CURSOR_ARROW, "dbox>ui>global"},
        {"dialogbox", {"inventory"}, 120, "", FGP_CURSOR_ARROW, "dbox>ui>global"},
        /* screens by condition (GameMode) */
        {"", {"editor"}, 120, "", FGP_CURSOR_ARROW, "editor>ui>global"},
        {"", {"perk", "editor"}, 120, "", FGP_CURSOR_ARROW, "perk>ui>global"},
        {"", {"options"}, 120, "", FGP_CURSOR_ARROW, "options>ui>global"},
        {"", {"preferences", "options"}, 120, "", FGP_CURSOR_ARROW, "prefs>ui>global"},
        {"", {"save_game"}, 120, "", FGP_CURSOR_ARROW, "saveload>ui>global"},
        {"", {"load_game"}, -1, "", FGP_CURSOR_ARROW, "saveload>ui>global"},
        {"", {"dialog"}, 120, "", FGP_CURSOR_ARROW, "dialog>ui>global"},
        {"", {"dialog_review", "dialog"}, 120, "", FGP_CURSOR_ARROW, "review>ui>global"},
        {"", {"barter", "dialog"}, 120, "", FGP_CURSOR_ARROW, "barter>ui>global"},
        {"", {"inventory"}, 120, "", FGP_CURSOR_ARROW, "inventory>ui>global"},
        {"",
         {"inventory", "combat", "player_turn"},
         120,
         "",
         FGP_CURSOR_ARROW,
         "inventory>ui>global"},
        {"", {"loot"}, 120, "", FGP_CURSOR_ARROW, "loot>ui>global"},
        {"", {"counter", "barter"}, 120, "", FGP_CURSOR_ARROW, "counter>ui>global"},
        {"", {"itempicker", "inventory"}, 120, "", FGP_CURSOR_ARROW, "itempicker>ui>global"},
        {"", {"skilldex"}, 120, "", FGP_CURSOR_ARROW, "skilldex>ui>global"},
        {"",
         {"calledshot", "combat", "player_turn"},
         120,
         "",
         FGP_CURSOR_ARROW,
         "calledshot>ui>global"},
        {"", {"pipboy"}, 120, "", FGP_CURSOR_ARROW, "pipboy>ui>global"},
        {"", {"automap"}, 120, "", FGP_CURSOR_ARROW, "automap>ui>global"},
        {"", {"worldmap"}, -1, "", FGP_CURSOR_ARROW, "worldmap>ui>global"},
        {"", {"townmap", "worldmap"}, -1, "", FGP_CURSOR_ARROW, "townmap>ui>global"},
        /* sequences */
        {"movie", {}, -1, "", FGP_CURSOR_ARROW, "movie>global"},
        {"", {"movie", "dialog"}, 120, "", FGP_CURSOR_ARROW, "movie>global"},
        {"endgame", {}, -1, "", FGP_CURSOR_ARROW, "slides>global"},
        {"", {"death"}, -1, "", FGP_CURSOR_ARROW, "death>global"},
        {"credits", {}, -1, "", FGP_CURSOR_ARROW, "credits>global"},
        /* unmapped */
        {"some_mod_screen", {}, 120, "", FGP_CURSOR_ARROW, "fallback>ui>global"},
        {"", {}, 120, "ui.unmapped", FGP_CURSOR_ARROW, "fallback>ui>global"},
        {"", {}, -1, "", FGP_CURSOR_ARROW, "fallback>ui>global"},
    };
    for (const Row &row : rows) {
        Rig r;
        r.fh.screen_tag = row.screen;
        r.fh.state.player_tile = row.player_tile;
        r.fh.state.cursor_mode = row.cursor;
        r.fh.state.conditions = 0;
        r.tick();
        for (const char *c : row.conditions)
            r.fh.state.conditions |= r.cond(c);
        if (*row.var)
            cx::set_var(*r.ctx, row.var, 1);
        r.tick();
        CHECK_MESSAGE(r.chain() == row.chain, "screen '" << row.screen << "' var '" << row.var
                                                         << "' conditions "
                                                         << row.conditions.size());
    }
}

TEST_CASE("context: overlays (world.look, world.select, wheels) stack on the base") {
    Rig r;
    r.fh.state.player_tile = 120;
    r.tick();
    REQUIRE(r.chain() == "world.walk>world>global");
    const int look = cx::find(*r.ctx, "world.look");
    const int wheel = cx::find(*r.ctx, "radial.object");
    REQUIRE(look >= 0);
    REQUIRE(wheel >= 0);
    uint32_t g = cx::generation(*r.ctx);
    CHECK(cx::push(*r.ctx, look));
    CHECK(r.chain() == "world.look>world.walk>world>global");
    CHECK(cx::generation(*r.ctx) != g);
    CHECK(cx::push(*r.ctx, wheel)); /* a parented overlay replaces what is below it */
    CHECK(r.chain() == "radial.object>global");
    CHECK(cx::pop(*r.ctx, wheel));
    CHECK(r.chain() == "world.look>world.walk>world>global");
    CHECK(cx::pop(*r.ctx, look));
    CHECK(cx::push(*r.ctx, look));
    CHECK(r.chain() == "world.look>world.walk>world>global");
    /* overlays are not a context change: no release-all; a base change drops them */
    r.fh.screen_tag = "dialogbox";
    r.tick();
    CHECK(r.chain() == "dbox>ui>global");
    CHECK(cx::overlays(*r.ctx).empty());
}

TEST_CASE("context: a base change emits a context event and runs release-all") {
    Rig r;
    r.fh.screen_tag = "mainmenu";
    r.tick();
    r.events.clear();
    r.fh.screen_tag = "credits";
    r.tick();
    bool ev = false;
    for (const std::string &e : r.events)
        ev = ev || (e.find("\"event\":\"context\"") != std::string::npos &&
                    e.find("\"context\":\"credits\"") != std::string::npos);
    CHECK(ev);
    CHECK(cx::base_since(*r.ctx) == r.t_ms * 1000);
    bool reset = false;
    for (const auto &l : r.fh.logs)
        reset = reset || l.second.find("release-all: context_change") != std::string::npos;
    CHECK(reset);

    char *json = nullptr;
    REQUIRE(fgp_debug_state_json(r.ctx, &json) == FGP_OK);
    cJSON *o = cJSON_Parse(json);
    fgp_free(json);
    cJSON *c = cJSON_GetObjectItem(cJSON_GetObjectItem(o, "modules"), "context");
    REQUIRE(c);
    CHECK(std::string(cJSON_GetObjectItem(c, "active")->valuestring) == "credits");
    cJSON_Delete(o);
}

namespace {
double entered_count(Rig &r, const char *id) {
    char *json = nullptr;
    REQUIRE(fgp_debug_state_json(r.ctx, &json) == FGP_OK);
    cJSON *o = cJSON_Parse(json);
    fgp_free(json);
    REQUIRE(o);
    const cJSON *e = cJSON_GetObjectItem(
        cJSON_GetObjectItem(cJSON_GetObjectItem(o, "modules"), "context"), "entered");
    REQUIRE(cJSON_IsObject(e));
    const cJSON *n = cJSON_GetObjectItemCaseSensitive(e, id);
    const double v = cJSON_IsNumber(n) ? n->valuedouble : 0;
    cJSON_Delete(o);
    return v;
}
} // namespace

TEST_CASE("context: entered counts every base context entry (T1.5)") {
    Rig r;
    r.fh.state.player_tile = 120;
    r.fh.state.cursor_mode = FGP_CURSOR_MOVE;
    const uint64_t turn = r.cond("combat") | r.cond("player_turn");
    const uint64_t wait = r.cond("combat");
    /* the first resolution counts once */
    r.fh.state.conditions = turn;
    r.tick();
    r.tick();
    CHECK(entered_count(r, "combat.turn") == 1);
    CHECK(entered_count(r, "combat.wait") == 0);
    /* three enemy turns and three player turns */
    for (int i = 0; i < 3; ++i) {
        r.fh.state.conditions = wait;
        r.tick();
        r.tick();
        r.fh.state.conditions = turn;
        r.tick();
    }
    CHECK(entered_count(r, "combat.wait") == 3);
    CHECK(entered_count(r, "combat.turn") == 4);
    /* combat ends: the world context is counted too */
    r.fh.state.conditions = 0;
    r.tick();
    CHECK(entered_count(r, "world.walk") == 1);
    CHECK(entered_count(r, "combat.turn") == 4);
}

TEST_CASE("context: player turn notifications bump turn_generation and change no context (B3)") {
    Rig r;
    r.fh.state.player_tile = 120;
    r.fh.state.cursor_mode = FGP_CURSOR_MOVE;
    r.fh.state.conditions = r.cond("combat") | r.cond("player_turn");
    r.tick();
    const int turn = cx::base(*r.ctx);
    const uint32_t g0 = cx::turn_generation(*r.ctx);
    CHECK(g0 == 0);
    /* the engine's turn loop: END after the player's turn, BEGIN before the next; no tick */
    fgp_notify(r.ctx, FGP_N_PLAYER_TURN_END, 0, nullptr);
    CHECK(cx::turn_generation(*r.ctx) == g0 + 1);
    fgp_notify(r.ctx, FGP_N_PLAYER_TURN_BEGIN, 0, nullptr);
    CHECK(cx::turn_generation(*r.ctx) == g0 + 2);
    r.tick();
    /* only a counter: the base context, its entries and the overlays are as before */
    CHECK(cx::base(*r.ctx) == turn);
    CHECK(entered_count(r, "combat.turn") == 1);
    CHECK(entered_count(r, "combat.wait") == 0);
    char *json = nullptr;
    REQUIRE(fgp_debug_state_json(r.ctx, &json) == FGP_OK);
    cJSON *o = cJSON_Parse(json);
    fgp_free(json);
    const cJSON *tn = cJSON_GetObjectItem(
        cJSON_GetObjectItem(cJSON_GetObjectItem(o, "modules"), "context"), "turn_notify");
    REQUIRE(tn);
    CHECK(cJSON_GetObjectItem(tn, "begin")->valuedouble == 1);
    CHECK(cJSON_GetObjectItem(tn, "end")->valuedouble == 1);
    cJSON_Delete(o);
    /* an unknown kind beyond the new ones is still rejected */
    fgp_notify(r.ctx, FGP_N_PLAYER_TURN_END + 1, 0, nullptr);
    CHECK(cx::turn_generation(*r.ctx) == g0 + 2);
}

TEST_CASE("context: unregistered conditions warn and never match") {
    Rig r({}, false);
    r.fh.state.player_tile = 120;
    r.fh.state.conditions = ~uint64_t(0);
    r.tick();
    CHECK(r.top() == "world.walk");
    bool warned = false;
    for (const fgp::Issue &is : cx::issues(*r.ctx)) {
        CHECK(!is.error);
        warned = warned || is.code == "ctx.unknown_condition";
    }
    CHECK(warned);
}

TEST_CASE("context: window-tag rules, mod rules first, and data errors with paths") {
    std::string mod = R"({
      "contexts": [ { "id": "modscreen", "parent": "ui" },
                    { "id": "broken", "parent": "nowhere" } ],
      "rules": [ { "context": "modscreen", "when": { "window": "modwin" } },
                 { "context": "nosuch", "when": { "always": true } },
                 { "context": "ui", "when": { "bogus": 1 } } ]
    })";
    Rig r({mod});
    r.fh.state.player_tile = 120;
    fgp_test::FakeWindow &w = r.fh.add_window(7, {0, 0, 100, 100}, "modwin");
    w.z = 0;
    r.tick();
    CHECK(r.chain() == "modscreen>ui>global");
    r.fh.windows.clear();
    r.tick();
    CHECK(r.top() == "world.walk");
    int parent = 0, unknown = 0, bad = 0;
    for (const fgp::Issue &is : cx::issues(*r.ctx)) {
        parent += is.code == "ctx.unknown_parent";
        unknown += is.code == "ctx.unknown_context" &&
                   is.where.find("test-doc-0: $.rules[1].context") != std::string::npos;
        bad += is.code == "ctx.bad_rule" &&
               is.where.find("$.rules[2].when.bogus") != std::string::npos;
    }
    CHECK(parent == 1);
    CHECK(unknown == 1);
    CHECK(bad == 1);
}

namespace {
double turn_notify(Rig &r, const char *key) {
    char *json = nullptr;
    REQUIRE(fgp_debug_state_json(r.ctx, &json) == FGP_OK);
    cJSON *o = cJSON_Parse(json);
    fgp_free(json);
    const cJSON *tn = cJSON_GetObjectItem(
        cJSON_GetObjectItem(cJSON_GetObjectItem(o, "modules"), "context"), "turn_notify");
    const cJSON *v = cJSON_GetObjectItem(tn, key);
    const double out = cJSON_IsNumber(v) ? v->valuedouble : -1;
    cJSON_Delete(o);
    return out;
}
} // namespace

TEST_CASE("context: a turn change keeps what is held unless combat.release_on_turn_change (F1)") {
    Rig r;
    r.fh.state.player_tile = 120;
    r.fh.state.cursor_mode = FGP_CURSOR_MOVE;
    const uint64_t turn = r.cond("combat") | r.cond("player_turn");
    const uint64_t wait = r.cond("combat");
    r.fh.state.conditions = turn;
    r.run(50);
    /* hold LT: the world.look overlay (camera.look) */
    r.pad.axes[FGP_AXIS_LT] = 1.0f;
    r.run(400);
    REQUIRE(r.chain() == "world.look>combat.turn>world>global");

    SUBCASE("off (default): the overlay and the held LT survive the enemy turn") {
        r.fh.state.conditions = wait; /* ticks during the other turns (F1) */
        r.run(100);
        CHECK(r.chain() == "world.look>combat.wait>global");
        r.fh.state.conditions = turn;
        r.run(100);
        CHECK(r.chain() == "world.look>combat.turn>world>global");
        CHECK(turn_notify(r, "changes") == 2);
        CHECK(turn_notify(r, "resets") == 0);
        CHECK(entered_count(r, "combat.wait") == 1);
        /* combat ends: an ordinary context change still releases */
        r.fh.state.conditions = 0;
        r.run(100);
        CHECK(r.chain() == "world.walk>world>global");
    }
    SUBCASE("on: both changes release; the overlay comes back only with a new LT press") {
        REQUIRE(fgp_tunable_set(r.ctx, "combat.release_on_turn_change", 1) == FGP_OK);
        r.fh.state.conditions = wait;
        r.run(100);
        CHECK(r.chain() == "combat.wait>global");
        r.fh.state.conditions = turn;
        r.run(100);
        CHECK(r.chain() == "combat.turn>world>global");
        CHECK(turn_notify(r, "changes") == 2);
        CHECK(turn_notify(r, "resets") == 2);
    }
    SUBCASE("on, a boundary only the host reported (no tick in the other turns): one release") {
        REQUIRE(fgp_tunable_set(r.ctx, "combat.release_on_turn_change", 1) == FGP_OK);
        fgp_notify(r.ctx, FGP_N_PLAYER_TURN_END, 0, nullptr);
        fgp_notify(r.ctx, FGP_N_PLAYER_TURN_BEGIN, 0, nullptr);
        r.tick();
        CHECK(r.chain() == "combat.turn>world>global");
        r.run(100);
        CHECK(turn_notify(r, "changes") == 0);
        CHECK(turn_notify(r, "resets") == 1);
    }
    SUBCASE("on, with ticks in the other turns and the host's reports: no double release") {
        REQUIRE(fgp_tunable_set(r.ctx, "combat.release_on_turn_change", 1) == FGP_OK);
        fgp_notify(r.ctx, FGP_N_PLAYER_TURN_END, 0, nullptr);
        r.fh.state.conditions = wait;
        r.run(100);
        fgp_notify(r.ctx, FGP_N_PLAYER_TURN_BEGIN, 0, nullptr);
        r.fh.state.conditions = turn;
        r.run(100);
        CHECK(turn_notify(r, "resets") == 2);
    }
}
