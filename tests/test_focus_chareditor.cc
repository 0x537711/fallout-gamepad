/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Shipped graphs of the character selector, the creation editor and the perk picker (S-chareditor)
 * on their committed snapshots: entry node and the neighbour table's main moves. The live walks
 * (harness-scripts/<profile>/{charselect,chareditor,chareditorplay,chareditorinfo}.fgps) cover
 * every node and edge in the game. */

#include "doctest.h"

#include "bind_rig.h"
#include "fake_host/snapshot.h"
#include "focus/runtime.h"

#include <string>

using bindtest::Rig;
namespace focus = fgp::focus;

namespace {

void load_snapshot(Rig &r, const std::string &name) {
    std::string err;
    REQUIRE_MESSAGE(fgp_test::load_snapshot_file(
                        r.fh, std::string(FGP_FIXTURE_DIR) + "/../../snapshots/" + name, &err),
                    err);
}

std::string focused(Rig &r) {
    focus::FocusInfo fi;
    if (!focus::current(*r.ctx, &fi) || !fi.screen || fi.node < 0)
        return "";
    return fi.screen->nodes[static_cast<size_t>(fi.node)].id;
}

int item(Rig &r) {
    focus::FocusInfo fi;
    return focus::current(*r.ctx, &fi) ? fi.item : -2;
}

void press(Rig &r, int b) {
    r.click(b);
}

/* The engine's own key names these graphs use (gamepad_queries.cc kKeys). */
void engine_keys(Rig &r) {
    r.fh.keys["editor_toggle"] = 18000;
    r.fh.keys["perk_select_only"] = 18001;
    r.fh.keys["editor_folder_prev"] = 18002;
    r.fh.keys["editor_folder_next"] = 18003;
}

} // namespace

TEST_CASE("focus: shipped character selector graph (S-chareditor)") {
    for (const char *profile : {"fo2", "fo1in2"}) {
        Rig r;
        load_snapshot(r, std::string(profile) + "/charselect-1.json");
        r.tick();
        CHECK(focused(r) == "take");
        press(r, FGP_BTN_DPAD_RIGHT);
        CHECK(focused(r) == "prev");
        press(r, FGP_BTN_DPAD_RIGHT);
        CHECK(focused(r) == "next");
        press(r, FGP_BTN_DPAD_DOWN);
        CHECK(focused(r) == "back");
        press(r, FGP_BTN_DPAD_LEFT);
        CHECK(focused(r) == "create");
        press(r, FGP_BTN_DPAD_UP);
        CHECK(focused(r) == "take");
    }
}

TEST_CASE("focus: shipped creation editor graph (S-chareditor)") {
    Rig r;
    engine_keys(r);
    load_snapshot(r, "fo2/chareditor-1.json");
    r.tick();
    REQUIRE(focused(r) == "special");
    CHECK(item(r) == 0);
    for (int i = 0; i < 6; ++i)
        press(r, FGP_BTN_DPAD_DOWN);
    CHECK(focused(r) == "special");
    CHECK(item(r) == 6);
    press(r, FGP_BTN_DPAD_DOWN); /* LK -> Traits left [1] */
    CHECK(focused(r) == "traits_l");
    CHECK(item(r) == 0);
    press(r, FGP_BTN_DPAD_RIGHT);
    CHECK(focused(r) == "traits_r");
    press(r, FGP_BTN_DPAD_RIGHT);
    CHECK(focused(r) == "options");
    press(r, FGP_BTN_DPAD_RIGHT);
    CHECK(focused(r) == "done");
    press(r, FGP_BTN_DPAD_RIGHT);
    CHECK(focused(r) == "cancel");
    press(r, FGP_BTN_DPAD_UP); /* Footer -> Skills [18] */
    CHECK(focused(r) == "skills");
    CHECK(item(r) == 17);
    press(r, FGP_BTN_LSHOULDER); /* back to the Status section */
    CHECK((focused(r) == "vitals" || focused(r) == "derived"));
}

TEST_CASE("focus: shipped perk picker graph (S-chareditor)") {
    Rig r;
    engine_keys(r);
    r.fh.int_queries["perk.rows"] = 5; /* the engine answers the visible row count */
    load_snapshot(r, "fo2/perk-1.json");
    r.tick();
    CHECK(focused(r) == "perks");
    press(r, FGP_BTN_DPAD_RIGHT);
    CHECK(focused(r) == "done");
    press(r, FGP_BTN_DPAD_RIGHT);
    CHECK(focused(r) == "cancel");
    press(r, FGP_BTN_DPAD_LEFT);
    press(r, FGP_BTN_DPAD_LEFT);
    CHECK(focused(r) == "perks");
}

TEST_CASE("focus: A on a perk row moves focus to Take (focus:<node> activation)") {
    for (const char *profile : {"fo2", "fo1in2"}) {
        CAPTURE(profile);
        Rig r;
        engine_keys(r);
        r.fh.int_queries["perk.rows"] = 5;
        load_snapshot(r, std::string(profile) + "/perk-1.json");
        r.tick();
        REQUIRE(focused(r) == "perks");
        press(r, FGP_BTN_DPAD_DOWN);
        press(r, FGP_BTN_DPAD_DOWN);
        REQUIRE(item(r) == 2);
        press(r, FGP_BTN_SOUTH); /* the row was selected on focus; A goes to Take */
        CHECK(focused(r) == "done");
        press(r, FGP_BTN_DPAD_LEFT); /* back to the same row */
        CHECK(focused(r) == "perks");
        CHECK(item(r) == 2);
    }
}
