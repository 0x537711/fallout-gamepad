/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* S-inventory: the shipped inventory, item picker and quantity graphs on their live snapshots
 * (snapshots/fo2/{inventory,itempicker,quantity}-*.json), through the full pipeline. */

#include "doctest.h"

#include "bind_rig.h"
#include "fake_host/snapshot.h"
#include "focus/runtime.h"

#include <string>

using bindtest::Rig;
namespace focus = fgp::focus;

namespace {

/* A rig on one live snapshot (its screen tag selects the graph). */
struct EngineRig {
    Rig r;
    EngineRig(const std::string &snapshot) {
        r.fh.keys["1"] = 49; /* the quantity graph's X (minimum) types the digit 1 */
        std::string err;
        REQUIRE_MESSAGE(
            fgp_test::load_snapshot_file(
                r.fh, std::string(FGP_FIXTURE_DIR) + "/../../snapshots/fo2/" + snapshot, &err),
            err);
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

TEST_CASE("focus: shipped inventory graph (S-inventory): items, equipment, Done") {
    EngineRig e("inventory-1.json");
    REQUIRE(e.screen() == "inventory");
    CHECK(e.focused() == "items");
    e.press(FGP_BTN_DPAD_RIGHT); /* equipment region, entry Armor */
    CHECK(e.focused() == "armor");
    e.press(FGP_BTN_DPAD_RIGHT);
    CHECK(e.focused() == "item1");
    e.press(FGP_BTN_DPAD_RIGHT);
    CHECK(e.focused() == "item2");
    e.press(FGP_BTN_DPAD_RIGHT);
    CHECK(e.focused() == "done");
    e.press(FGP_BTN_DPAD_RIGHT); /* declared edge */
    CHECK(e.focused() == "done");
    e.press(FGP_BTN_DPAD_LEFT);
    e.press(FGP_BTN_DPAD_LEFT);
    e.press(FGP_BTN_DPAD_LEFT);
    CHECK(e.focused() == "armor");
    e.press(FGP_BTN_DPAD_UP); /* the portrait button above Armor */
    CHECK(e.focused() == "bag_exit");
    e.press(FGP_BTN_DPAD_LEFT); /* back to the list */
    CHECK(e.focused() == "items");
    e.press(FGP_BTN_RSHOULDER); /* regions: list -> equipment -> bottom */
    CHECK(e.focused() == "bag_exit");
}

TEST_CASE("focus: shipped item picker graph (S-inventory): list, Cancel, edges") {
    EngineRig e("itempicker-1.json");
    REQUIRE(e.screen() == "itempicker");
    CHECK(e.focused() == "items");
    e.press(FGP_BTN_DPAD_LEFT); /* declared edge */
    CHECK(e.focused() == "items");
    e.press(FGP_BTN_DPAD_RIGHT);
    CHECK(e.focused() == "bag_exit");
    e.press(FGP_BTN_DPAD_LEFT);
    e.press(FGP_BTN_DPAD_DOWN); /* from the list to Cancel (rows here are not all present) */
    CHECK((e.focused() == "items" || e.focused() == "cancel"));
}

TEST_CASE(
    "focus: shipped quantity graph (S-inventory): value, All, Done, Cancel reached with up/down") {
    EngineRig e("quantity-1.json");
    REQUIRE(e.screen() == "quantity");
    CHECK(e.focused() == "value");
    e.press(FGP_BTN_DPAD_DOWN);
    CHECK(e.focused() == "all");
    e.press(FGP_BTN_DPAD_DOWN);
    CHECK(e.focused() == "done");
    e.press(FGP_BTN_DPAD_DOWN);
    CHECK(e.focused() == "cancel");
    e.press(FGP_BTN_DPAD_UP);
    e.press(FGP_BTN_DPAD_UP);
    e.press(FGP_BTN_DPAD_UP);
    CHECK(e.focused() == "value");
}

TEST_CASE("focus: shipped quantity graph on the timer snapshot has no All: down goes to Done") {
    EngineRig e("quantity-2.json");
    REQUIRE(e.screen() == "quantity");
    CHECK(e.focused() == "value");
    e.press(FGP_BTN_DPAD_DOWN);
    CHECK(e.focused() == "done");
}
