/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* S-barter: the shipped barter and loot graphs on their live snapshots
 * (snapshots/<profile>/{barter,loot}-*.json), through the full pipeline. */

#include "doctest.h"

#include "bind_rig.h"
#include "fake_host/snapshot.h"
#include "focus/runtime.h"

#include <initializer_list>
#include <map>
#include <string>

using bindtest::Rig;
namespace focus = fgp::focus;

namespace {

/* The shared rig loads the Fallout 2 profile; the Fallout 1 in 2 graphs are covered by the
 * validator (coverage on their snapshots) and the live walks. */
struct EngineRig {
    Rig r;
    EngineRig(const std::string &profile, const std::string &snapshot,
              std::initializer_list<const char *> conditions,
              const std::map<std::string, int32_t> &queries) {
        r.fh.int_queries = queries;
        r.fh.keys["1"] = 49; /* the quantity graph's X (minimum) types the digit 1 */
        std::string err;
        REQUIRE_MESSAGE(
            fgp_test::load_snapshot_file(
                r.fh, std::string(FGP_FIXTURE_DIR) + "/../../snapshots/" + profile + "/" + snapshot,
                &err),
            err);
        r.set_conditions(conditions); /* the snapshot's bit numbers are the engine's */
        r.tick();
        r.tick();
    }
    std::string focused() {
        focus::FocusInfo fi;
        if (!focus::current(*r.ctx, &fi) || !fi.screen || fi.node < 0)
            return "";
        return fi.screen->nodes[static_cast<size_t>(fi.node)].id;
    }
    std::string screen() {
        focus::FocusInfo fi;
        return focus::current(*r.ctx, &fi) && fi.screen ? fi.screen->id : "";
    }
    void press(int b) { r.click(b); }
};

} // namespace

TEST_CASE("focus: shipped loot graph (S-barter), Fallout 2: lists, Take All, Done") {
    EngineRig e("fo2", "loot-1.json", {"loot"}, {{"inv.rows.yours", 0}, {"inv.rows.theirs", 2}});
    REQUIRE(e.screen() == "loot");
    CHECK(e.focused() == "theirs");
    e.press(FGP_BTN_DPAD_LEFT); /* yours is empty: the edge holds the focus */
    CHECK(e.focused() == "theirs");
    e.press(FGP_BTN_DPAD_DOWN); /* two rows: the second, then off the list */
    CHECK(e.focused() == "theirs");
    e.press(FGP_BTN_DPAD_DOWN);
    CHECK(e.focused() == "take_all");
    e.press(FGP_BTN_DPAD_RIGHT);
    CHECK(e.focused() == "done");
    e.press(FGP_BTN_DPAD_UP);
    CHECK(e.focused() == "theirs");
}

TEST_CASE("focus: shipped barter graph (S-barter): tables, Offer, Talk") {
    EngineRig e("fo2", "barter-1.json", {"barter"},
                {{"inv.rows.yours", 0},
                 {"inv.rows.your_offer", 0},
                 {"inv.rows.their_offer", 0},
                 {"inv.rows.theirs", 3}});
    REQUIRE(e.screen() == "barter");
    CHECK(e.focused() == "their_inv");
    e.press(FGP_BTN_DPAD_LEFT); /* their offer is empty: Talk */
    CHECK(e.focused() == "talk");
    e.press(FGP_BTN_DPAD_LEFT);
    CHECK(e.focused() == "offer");
    e.press(FGP_BTN_DPAD_RIGHT);
    CHECK(e.focused() == "talk");
    e.press(FGP_BTN_DPAD_RIGHT); /* back to the list, where it was */
    CHECK(e.focused() == "their_inv");
}

/* The quantity prompt opened by moving a stack: the engine keeps the barter (or loot) game mode
 * under it and adds counter, and the prompt's window is modal, so the barter and loot graphs
 * (which sort before quantity) must not match it (regression: barter claimed the prompt's window
 * and drew its focus below the barter window). quantity-3 is live: the prompt over Maida's barter
 * screen (harness-scripts/fo2/barter-stack.fgps). */
TEST_CASE("focus: the quantity prompt over barter gets the quantity graph, not barter") {
    EngineRig e("fo2", "quantity-3.json", {"dialog", "barter", "counter"},
                {{"inv.rows.yours", 1},
                 {"inv.rows.your_offer", 0},
                 {"inv.rows.their_offer", 0},
                 {"inv.rows.theirs", 3}});
    REQUIRE(e.screen() == "quantity");
    CHECK(e.focused() == "value");
    e.press(FGP_BTN_DPAD_DOWN);
    CHECK(e.focused() == "all");
}

TEST_CASE("focus: the quantity prompt over loot gets the quantity graph, not loot") {
    EngineRig e("fo2", "quantity-1.json", {"loot", "counter"},
                {{"inv.rows.yours", 1}, {"inv.rows.theirs", 2}});
    REQUIRE(e.screen() == "quantity");
    CHECK(e.focused() == "value");
}
