/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Shipped graphs of the Skilldex, the elevator panel and the world-map location list (S-skilldex)
 * on their live snapshots: entry nodes and the UX §4.12 / §4.16 / §4.18 neighbour rules. */

#include "doctest.h"

#include "bind_rig.h"
#include "fake_host/snapshot.h"
#include "focus/runtime.h"

#include <string>

using bindtest::Rig;
namespace focus = fgp::focus;

namespace {

void load(Rig &r, const char *profile, const char *snapshot) {
    std::string err;
    REQUIRE_MESSAGE(fgp_test::load_snapshot_file(r.fh,
                                                 std::string(FGP_FIXTURE_DIR) +
                                                     "/../../snapshots/" + profile + "/" + snapshot,
                                                 &err),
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

} // namespace

TEST_CASE("screens S-skilldex: Skilldex wraps over eight skills and Cancel, sides are edges") {
    Rig r;
    load(r, "fo2", "skilldex-1.json");
    r.set_conditions({"skilldex"});
    r.tick();
    r.tick();
    REQUIRE(focused(r) == "sneak");
    press(r, FGP_BTN_DPAD_UP);
    CHECK(focused(r) == "cancel");
    press(r, FGP_BTN_DPAD_UP);
    CHECK(focused(r) == "repair");
    press(r, FGP_BTN_DPAD_DOWN);
    press(r, FGP_BTN_DPAD_DOWN);
    CHECK(focused(r) == "sneak");
    press(r, FGP_BTN_DPAD_LEFT);
    CHECK(focused(r) == "sneak");
    press(r, FGP_BTN_DPAD_DOWN);
    CHECK(focused(r) == "lockpick");
}

TEST_CASE("screens S-skilldex: elevator enters on the first floor that is not the current one") {
    for (int current = 0; current < 2; ++current) {
        Rig r;
        load(r, "fo1in2", "elevator-1.json");
        r.fh.screen_tag = "elevator";
        r.fh.int_queries["elevator.current"] = current;
        r.tick();
        r.tick();
        CHECK(focused(r) == (current > 0 ? "f0" : "f1"));
    }
}

TEST_CASE("screens S-skilldex: elevator floors wrap over the three present buttons") {
    Rig r;
    load(r, "fo2", "elevator-1.json");
    r.fh.screen_tag = "elevator";
    r.fh.int_queries["elevator.current"] = 0;
    r.tick();
    r.tick();
    REQUIRE(focused(r) == "f1");
    press(r, FGP_BTN_DPAD_DOWN);
    CHECK(focused(r) == "f2");
    press(r, FGP_BTN_DPAD_DOWN);
    CHECK(focused(r) == "f0");
    press(r, FGP_BTN_DPAD_UP);
    CHECK(focused(r) == "f2");
}

TEST_CASE("screens S-skilldex: world-map list enters on the first row, the left side and the top "
          "are edges") {
    Rig r;
    load(r, "fo2", "worldmap-1.json");
    r.set_conditions({"worldmap"});
    r.tick();
    r.tick();
    REQUIRE(focused(r) == "towns");
    press(r, FGP_BTN_DPAD_UP);
    CHECK(focused(r) == "towns");
    press(r, FGP_BTN_DPAD_LEFT);
    CHECK(focused(r) == "towns");
    /* WM1: the worldmap context binds D-pad left/right to place stepping, so they are not
       nav moves here. Down steps the rows (all seven are enabled in this snapshot); past the
       last one, after a scroll that changes nothing, it goes to Town/World (UX 4.16). */
    for (int i = 0; i < 40 && focused(r) != "townworld"; ++i) {
        press(r, FGP_BTN_DPAD_DOWN);
        for (int k = 0; k < 30; ++k) /* let the scroll click land */
            r.tick();
    }
    CHECK(focused(r) == "townworld");
    press(r, FGP_BTN_DPAD_DOWN);
    CHECK(focused(r) == "townworld");
    press(r, FGP_BTN_DPAD_UP);
    CHECK(focused(r) == "towns");
}

TEST_CASE("screens S-skilldex + WM1: one known place: down from its row goes to Town/World without "
          "scrolling the place out of view") {
    Rig r;
    load(r, "fo2", "worldmap-1.json");
    /* rows with no place on them, as the adapter flags them */
    for (auto &w : r.fh.windows)
        for (auto &e : w.elements)
            if (e.code_up > 2000 && e.code_up <= 2006)
                e.flags |= FGP_EL_DISABLED;
    r.set_conditions({"worldmap"});
    r.tick();
    r.tick();
    REQUIRE(focused(r) == "towns");
    press(r, FGP_BTN_DPAD_DOWN); /* one press: no scroll attempt first */
    CHECK(focused(r) == "townworld");
    press(r, FGP_BTN_DPAD_UP);
    CHECK(focused(r) == "towns");
}
