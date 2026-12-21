/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Shipped graphs of the Save/Load, description popup, Options, Preferences and message-box screens
 * (S-saveload) on their live snapshots: entry nodes and the UX §4.19 / §4.20 neighbour rules. */

#include "doctest.h"

#include "bind_rig.h"
#include "fake_host/snapshot.h"
#include "focus/runtime.h"

#include <string>

using bindtest::Rig;
namespace focus = fgp::focus;

namespace {

void load(Rig &r, const char *snapshot) {
    std::string err;
    REQUIRE_MESSAGE(
        fgp_test::load_snapshot_file(
            r.fh, std::string(FGP_FIXTURE_DIR) + "/../../snapshots/fo2/" + snapshot, &err),
        err);
}

std::string focused(Rig &r) {
    focus::FocusInfo fi;
    if (!focus::current(*r.ctx, &fi) || !fi.screen || fi.node < 0)
        return "";
    return fi.screen->nodes[static_cast<size_t>(fi.node)].id;
}

void press(Rig &r, int b) {
    r.click(b);
}

/* The keys the adapter adds (gamepad_screens.cc); the graph does not compile without them. */
void adapter_keys(Rig &r) {
    r.fh.keys["enter"] = 13;
    for (int i = 0; i < 10; ++i)
        r.fh.keys["ls_slot_" + std::to_string(i)] = 2100 + i;
    for (int i = 0; i < 20; ++i) {
        r.fh.keys["pref_dec_" + std::to_string(i)] = 2200 + 2 * i;
        r.fh.keys["pref_inc_" + std::to_string(i)] = 2201 + 2 * i;
        r.fh.keys["pref_cycle_" + std::to_string(i)] = 2240 + i;
    }
}

} // namespace

TEST_CASE("screens S-saveload: Save/Load entry mirrors the engine cursor, A is Enter, slots end in "
          "edges") {
    Rig r;
    adapter_keys(r);
    load(r, "saveload-1.json");
    r.set_conditions({"load_game"});
    r.fh.int_queries["saveload.row"] = 3;
    r.tick();
    r.tick();
    REQUIRE(focused(r) == "slot4");
    press(r, FGP_BTN_DPAD_UP);
    CHECK(focused(r) == "slot3");
    press(r, FGP_BTN_DPAD_RIGHT);
    CHECK(focused(r) == "done");
    press(r, FGP_BTN_DPAD_RIGHT);
    CHECK(focused(r) == "cancel");
    press(r, FGP_BTN_DPAD_RIGHT);
    CHECK(focused(r) == "cancel"); /* edge */
    press(r, FGP_BTN_DPAD_LEFT);
    press(r, FGP_BTN_DPAD_LEFT);
    CHECK(focused(r) == "slot3"); /* slots @memory */
    for (int i = 0; i < 7; ++i)
        press(r, FGP_BTN_DPAD_DOWN);
    CHECK(focused(r) == "slot10");
    press(r, FGP_BTN_DPAD_DOWN);
    CHECK(focused(r) == "page_more"); /* the page row sits under the list */
    press(r, FGP_BTN_DPAD_UP);
    CHECK(focused(r) == "slot10");
}

TEST_CASE("screens S-saveload: Options wraps over six entries, entry Save Game") {
    Rig r;
    load(r, "options-1.json");
    r.tick();
    r.tick();
    REQUIRE(focused(r) == "save");
    press(r, FGP_BTN_DPAD_UP);
    CHECK(focused(r) == "done");
    press(r, FGP_BTN_DPAD_DOWN);
    CHECK(focused(r) == "save");
    for (int i = 0; i < 3; ++i)
        press(r, FGP_BTN_DPAD_DOWN);
    CHECK(focused(r) == "help");
    press(r, FGP_BTN_DPAD_LEFT);
    CHECK(focused(r) == "help"); /* edge */
}

TEST_CASE(
    "screens S-saveload: confirm box enters on the second button (No), one button falls back") {
    SUBCASE("two buttons") {
        Rig r;
        load(r, "dbox-1.json");
        r.tick();
        r.tick();
        REQUIRE(focused(r) == "second");
        press(r, FGP_BTN_DPAD_LEFT);
        CHECK(focused(r) == "first");
        press(r, FGP_BTN_DPAD_UP);
        CHECK(focused(r) == "first");
    }
    SUBCASE("one button") {
        Rig r;
        load(r, "dbox-3.json");
        r.tick();
        r.tick();
        CHECK(focused(r) == "first");
    }
}

TEST_CASE("screens S-saveload: Preferences columns are regions, adjusters ask prefs.value(N)") {
    Rig r;
    adapter_keys(r);
    load(r, "prefs-1.json");
    r.set_conditions({"preferences"});
    r.fh.int_queries_arg[{"prefs.value", 0}] = 1;
    r.tick();
    r.tick();
    REQUIRE(focused(r) == "game_difficulty");
    press(r, FGP_BTN_DPAD_DOWN);
    CHECK(focused(r) == "combat_difficulty");
    press(r, FGP_BTN_RSHOULDER);
    CHECK(focused(r) == "combat_messages");
    press(r, FGP_BTN_RSHOULDER);
    CHECK(focused(r) == "combat_speed");
    press(r, FGP_BTN_DPAD_DOWN);
    CHECK(focused(r) == "player_speed"); /* the box sits between Combat speed and Text delay */
    press(r, FGP_BTN_DPAD_DOWN);
    CHECK(focused(r) == "text_delay");
    press(r, FGP_BTN_RSHOULDER);
    CHECK(focused(r) == "default");
}
