/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Shipped Pip-Boy and automap graphs (S-pipboy) on their live snapshots: entry nodes, the button
 * column, the row region lists that follow the engine's row-count queries, and the automap row. */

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

} // namespace

TEST_CASE("screens S-pipboy: the button column, then the status rows once the engine counts them") {
    Rig r;
    load(r, "pipboy-1.json");
    r.set_conditions({"pipboy"});
    r.fh.int_queries["pipboy.qloc_rows"] = 1;
    r.fh.int_queries["pipboy.nav_rows"] = 1;
    r.tick();
    r.tick();
    REQUIRE(focused(r) == "status");
    r.click(FGP_BTN_DPAD_UP);
    CHECK(focused(r) == "alarm");
    r.click(FGP_BTN_DPAD_UP);
    CHECK(focused(r) == "alarm"); /* declared edge */
    r.click(FGP_BTN_DPAD_RIGHT);
    CHECK(focused(r) == "qloc");
    r.click(FGP_BTN_DPAD_LEFT);
    CHECK(focused(r) == "alarm");
    r.click(FGP_BTN_DPAD_DOWN);
    r.click(FGP_BTN_DPAD_DOWN);
    r.click(FGP_BTN_DPAD_DOWN);
    r.click(FGP_BTN_DPAD_DOWN);
    CHECK(focused(r) == "close");
    r.click(FGP_BTN_DPAD_DOWN);
    CHECK(focused(r) == "close");
}

TEST_CASE("screens S-pipboy: opened with Rest it enters on the rest list") {
    Rig r;
    load(r, "pipboy-5.json");
    r.set_conditions({"pipboy"});
    r.fh.int_queries["pipboy.rows5"] = 13;
    r.tick();
    r.tick();
    CHECK(focused(r) == "rest");
}

TEST_CASE("screens S-pipboy: automap row Scanner, Cancel, detail switch; entry Cancel") {
    Rig r;
    load(r, "automap-1.json");
    r.set_conditions({"automap"});
    r.tick();
    r.tick();
    REQUIRE(focused(r) == "cancel");
    r.click(FGP_BTN_DPAD_LEFT);
    CHECK(focused(r) == "scanner");
    r.click(FGP_BTN_DPAD_LEFT);
    CHECK(focused(r) == "scanner");
    r.click(FGP_BTN_DPAD_RIGHT);
    r.click(FGP_BTN_DPAD_RIGHT);
    CHECK(focused(r) == "detail");
    r.click(FGP_BTN_DPAD_UP);
    CHECK(focused(r) == "detail");
}
