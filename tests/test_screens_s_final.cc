/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Shipped called-shot graph (S-final) on its live snapshots, both profiles' data: entry on Torso,
 * the two columns, Cancel and its return to the last part. */

#include "doctest.h"

#include "bind_rig.h"
#include "fake_host/snapshot.h"
#include "focus/runtime.h"

#include <string>

using bindtest::Rig;
namespace focus = fgp::focus;

namespace {

std::string focused(Rig &r) {
    focus::FocusInfo fi;
    if (!focus::current(*r.ctx, &fi) || !fi.screen || fi.node < 0)
        return "";
    return fi.screen->nodes[static_cast<size_t>(fi.node)].id;
}

void run_calledshot(const char *profile) {
    Rig r;
    std::string err;
    REQUIRE_MESSAGE(fgp_test::load_snapshot_file(r.fh,
                                                 std::string(FGP_FIXTURE_DIR) +
                                                     "/../../snapshots/" + profile +
                                                     "/calledshot-1.json",
                                                 &err),
                    err);
    r.fh.screen_tag = "calledshot";
    r.tick();
    r.tick();
    REQUIRE(focused(r) == "torso"); /* no part chosen yet */
    r.click(FGP_BTN_DPAD_RIGHT);
    CHECK(focused(r) == "torso"); /* declared edge */
    r.click(FGP_BTN_DPAD_LEFT);
    CHECK(focused(r) == "head"); /* same row of the left column */
    r.click(FGP_BTN_DPAD_UP);
    CHECK(focused(r) == "head");
    r.click(FGP_BTN_DPAD_DOWN);
    r.click(FGP_BTN_DPAD_DOWN);
    r.click(FGP_BTN_DPAD_DOWN);
    CHECK(focused(r) == "rleg");
    r.click(FGP_BTN_DPAD_DOWN);
    CHECK(focused(r) == "cancel");
    r.click(FGP_BTN_DPAD_LEFT);
    r.click(FGP_BTN_DPAD_DOWN);
    CHECK(focused(r) == "cancel");
    r.click(FGP_BTN_DPAD_UP);
    CHECK(focused(r) == "rleg"); /* region memory */
    r.click(FGP_BTN_DPAD_RIGHT);
    CHECK(focused(r) == "lleg");
}

} // namespace

TEST_CASE("screens S-final: called shot, fo2 data") {
    run_calledshot("fo2");
}
TEST_CASE("screens S-final: called shot, fo1in2 data") {
    run_calledshot("fo1in2");
}
