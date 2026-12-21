/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Shipped town-map graph (WM1, UX §4.17) on its live Fallout 2 snapshot (Arroyo: Village,
 * Bridge and Temple Entrance, plus Town/World): the computed ring, Town/World's memory edge,
 * X and B. */

#include "doctest.h"

#include "bind_rig.h"
#include "fake_host/snapshot.h"
#include "focus/runtime.h"

#include <set>
#include <string>

using bindtest::Rig;
namespace focus = fgp::focus;

namespace {

void load(Rig &r) {
    std::string err;
    REQUIRE_MESSAGE(
        fgp_test::load_snapshot_file(
            r.fh, std::string(FGP_FIXTURE_DIR) + "/../../snapshots/fo2/townmap-1.json", &err),
        err);
    r.fh.screen_tag = "townmap";
    r.set_conditions({"worldmap"});
    r.fh.keys["t"] = 't';
    r.fh.int_queries["townmap.area"] = 0;
}

/* "e<code - 49>" for an entrance, else the node id */
std::string where(Rig &r) {
    focus::FocusInfo fi;
    if (!focus::current(*r.ctx, &fi) || !fi.screen || fi.node < 0)
        return "";
    const std::string &id = fi.screen->nodes[static_cast<size_t>(fi.node)].id;
    return id == "entrances" ? "e" + std::to_string(fi.identity - 49) : id;
}

} // namespace

TEST_CASE("screens WM1 town map: entry, the ring reaches every entrance and Town/World") {
    Rig r;
    load(r);
    r.tick();
    r.tick();
    CHECK(r.top() == "townmap");
    REQUIRE(where(r) == "e0"); /* entrances[0]: code 49, Bridge (the lowest, rightmost) */
    std::set<std::string> seen{where(r)};
    for (int i = 0; i < 4; ++i) {
        r.click(FGP_BTN_DPAD_RIGHT);
        seen.insert(where(r));
    }
    CHECK(seen == std::set<std::string>{"e0", "e1", "e2", "townworld"});

    SUBCASE("Town/World up returns to the remembered entrance") {
        while (where(r) != "townworld")
            r.click(FGP_BTN_DPAD_RIGHT);
        r.click(FGP_BTN_DPAD_UP);
        CHECK(where(r).rfind("e", 0) == 0);
    }
    SUBCASE("X is Town/World (its hotkey), B is Escape") {
        const int t0 = r.key_downs('t'), e0 = r.key_downs(bindtest::kEscape);
        while (where(r) == "townworld")
            r.click(FGP_BTN_DPAD_RIGHT);
        r.click(FGP_BTN_WEST);
        CHECK(r.key_downs('t') == t0 + 1);
        r.click(FGP_BTN_EAST);
        CHECK(r.key_downs(bindtest::kEscape) == e0 + 1);
    }
}
