/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* S-dialog: the shipped dialogue and dialogue-review graphs (embedded data, profile fo2) driven on
 * the live snapshots in snapshots/fo2. */

#include "doctest.h"

#include "bind_rig.h"
#include "fake_host/snapshot.h"
#include "focus/runtime.h"

#include <string>

using bindtest::Rig;
namespace focus = fgp::focus;

namespace {

void load(Rig &r, const char *snapshot, std::initializer_list<const char *> conditions) {
    std::string err;
    REQUIRE_MESSAGE(
        fgp_test::load_snapshot_file(
            r.fh, std::string(FGP_FIXTURE_DIR) + "/../../snapshots/fo2/" + snapshot, &err),
        err);
    r.set_conditions(conditions); /* the snapshot's bit numbers are the engine's, not the rig's */
}

std::string focused(Rig &r) {
    focus::FocusInfo fi;
    if (!focus::current(*r.ctx, &fi) || !fi.screen || fi.node < 0)
        return "";
    return fi.screen->nodes[static_cast<size_t>(fi.node)].id;
}

int focused_item(Rig &r) {
    focus::FocusInfo fi;
    return focus::current(*r.ctx, &fi) ? fi.item : -2;
}

std::string screen_id(Rig &r) {
    focus::FocusInfo fi;
    return focus::current(*r.ctx, &fi) && fi.screen ? fi.screen->id : "";
}

void press(Rig &r, int b) {
    r.click(b);
}

} // namespace

TEST_CASE("focus: shipped dialogue graph (S-dialog) on the Arroyo snapshot") {
    Rig r;
    r.fh.keys["b"] = 'b'; /* the engine resolves single characters itself */
    load(r, "dialog-1.json", {"dialog"});
    r.tick();
    REQUIRE(screen_id(r) == "dialog");
    CHECK(focused(r) == "replies");
    CHECK(focused_item(r) == 0);

    SUBCASE("replies wrap both ways") {
        press(r, FGP_BTN_DPAD_UP);
        CHECK(focused(r) == "replies");
        CHECK(focused_item(r) == 2);
        press(r, FGP_BTN_DPAD_DOWN);
        CHECK(focused_item(r) == 0);
        press(r, FGP_BTN_DPAD_DOWN);
        press(r, FGP_BTN_DPAD_DOWN);
        press(r, FGP_BTN_DPAD_DOWN);
        CHECK(focused_item(r) == 0);
    }
    SUBCASE("Barter is right of the replies, Review left, and both come back to the reply") {
        press(r, FGP_BTN_DPAD_DOWN);
        REQUIRE(focused_item(r) == 1);
        press(r, FGP_BTN_DPAD_RIGHT);
        CHECK(focused(r) == "barter");
        press(r, FGP_BTN_DPAD_UP);
        press(r, FGP_BTN_DPAD_DOWN);
        press(r, FGP_BTN_DPAD_RIGHT);
        CHECK(focused(r) == "barter");
        press(r, FGP_BTN_DPAD_LEFT);
        CHECK(focused(r) == "replies");
        CHECK(focused_item(r) == 1); /* replies@memory */
        press(r, FGP_BTN_DPAD_LEFT);
        CHECK(focused(r) == "review");
        press(r, FGP_BTN_DPAD_LEFT);
        press(r, FGP_BTN_DPAD_UP);
        press(r, FGP_BTN_DPAD_DOWN);
        CHECK(focused(r) == "review");
        press(r, FGP_BTN_DPAD_RIGHT);
        CHECK(focused(r) == "replies");
        CHECK(focused_item(r) == 1);
    }
    SUBCASE("B moves focus to the last reply and picks nothing") {
        press(r, FGP_BTN_DPAD_LEFT);
        REQUIRE(focused(r) == "review");
        press(r, FGP_BTN_EAST);
        CHECK(focused(r) == "replies");
        CHECK(focused_item(r) == 2);
        CHECK(screen_id(r) == "dialog");
    }
    SUBCASE("X is the Barter hotkey from every node") {
        press(r, FGP_BTN_WEST);
        CHECK(r.key_downs('b') == 1);
        press(r, FGP_BTN_DPAD_LEFT);
        press(r, FGP_BTN_WEST);
        CHECK(r.key_downs('b') == 2);
    }
}

TEST_CASE("focus: shipped review graph (S-dialog) on the Arroyo snapshot") {
    Rig r;
    load(r, "review-1.json", {"dialog", "dialog_review"});
    r.tick();
    REQUIRE(screen_id(r) == "review");
    CHECK(focused(r) == "done");

    SUBCASE("the text panel is left of Done; the rest are declared edges") {
        press(r, FGP_BTN_DPAD_LEFT);
        CHECK(focused(r) == "history");
        press(r, FGP_BTN_DPAD_LEFT);
        press(r, FGP_BTN_DPAD_UP);
        press(r, FGP_BTN_DPAD_DOWN);
        CHECK(focused(r) == "history");
        press(r, FGP_BTN_DPAD_RIGHT);
        CHECK(focused(r) == "done");
        press(r, FGP_BTN_DPAD_RIGHT);
        CHECK(focused(r) == "done");
    }
    SUBCASE("up and down scroll in place, and the pointer comes back from the arrow to Done") {
        press(r, FGP_BTN_DPAD_DOWN);
        r.run(500);
        press(r, FGP_BTN_DPAD_UP);
        r.run(500);
        CHECK(focused(r) == "done");
        fgp_pointer p{};
        p.struct_size = sizeof p;
        fgp_get_pointer(r.ctx, &p);
        CHECK(p.x >= 819);
        CHECK(p.x < 819 + 82);
        CHECK(p.y >= 518);
        CHECK(p.y < 518 + 46);
    }
}

namespace {

constexpr int32_t kArrowUp = 328, kArrowDown = 336; /* the engine's key codes */

/* the hotkeys the graphs name (the engine resolves single characters itself) */
void keys(Rig &r) {
    for (const char *k : {"b", "d", "w", "a"})
        r.fh.keys[k] = k[0];
}

void trigger(Rig &r, int axis) {
    r.pad.axes[axis] = 1.0f;
    r.tick();
    r.pad.axes[axis] = 0.0f;
    r.tick();
}

void right_stick(Rig &r, float y) {
    r.pad.axes[FGP_AXIS_RY] = y;
    r.tick();
    r.pad.axes[FGP_AXIS_RY] = 0.0f;
    r.tick();
}

} // namespace

TEST_CASE(
    "focus: the dialogue's speech pages on RS and LT/RT from every node (S-dialog text_scroll)") {
    Rig r;
    keys(r);
    load(r, "dialog-1.json", {"dialog"});
    r.tick();
    REQUIRE(screen_id(r) == "dialog");
    REQUIRE(focused(r) == "replies");
    const focus::Screen *s = nullptr;
    {
        focus::FocusInfo fi;
        REQUIRE(focus::current(*r.ctx, &fi));
        s = fi.screen;
    }
    REQUIRE(s->text_scroll.on);

    SUBCASE("RT / LT send the engine's arrow keys, focus and reply stay") {
        trigger(r, FGP_AXIS_RT);
        CHECK(r.key_downs(kArrowDown) == 1);
        trigger(r, FGP_AXIS_LT);
        CHECK(r.key_downs(kArrowUp) == 1);
        CHECK(focused(r) == "replies");
        CHECK(focused_item(r) == 0);
    }
    SUBCASE("RS down / up step the same way") {
        right_stick(r, 1.0f);
        CHECK(r.key_downs(kArrowDown) == 1);
        right_stick(r, -1.0f);
        CHECK(r.key_downs(kArrowUp) == 1);
        CHECK(focused(r) == "replies");
        CHECK(focused_item(r) == 0);
    }
    SUBCASE("from Review and Barter too") {
        press(r, FGP_BTN_DPAD_LEFT);
        REQUIRE(focused(r) == "review");
        trigger(r, FGP_AXIS_RT);
        CHECK(r.key_downs(kArrowDown) == 1);
        press(r, FGP_BTN_DPAD_RIGHT);
        press(r, FGP_BTN_DPAD_RIGHT);
        REQUIRE(focused(r) == "barter");
        right_stick(r, -1.0f);
        CHECK(r.key_downs(kArrowUp) == 1);
        CHECK(focused(r) == "barter");
    }
    SUBCASE("a small stick movement does nothing") {
        right_stick(r, 0.3f);
        CHECK(r.key_downs(kArrowDown) == 0);
        CHECK(r.key_downs(kArrowUp) == 0);
    }
}

TEST_CASE("focus: a list that scrolls itself keeps RS and LT/RT (review, no text_scroll)") {
    Rig r;
    keys(r);
    load(r, "review-1.json", {"dialog", "dialog_review"});
    r.tick();
    REQUIRE(screen_id(r) == "review");
    trigger(r, FGP_AXIS_RT);
    CHECK(r.key_downs(kArrowDown) == 0); /* review pages its own list (click on its arrow) */
}

TEST_CASE("focus: Combat Control in a party member's dialogue (S-dialog, Fallout 2 party)") {
    Rig r;
    keys(r);
    load(r, "dialog-3.json", {"dialog"});
    r.tick();
    REQUIRE(screen_id(r) == "dialog");
    REQUIRE(focused(r) == "replies");

    SUBCASE("chained under Barter/Trade; left goes back to the reply") {
        press(r, FGP_BTN_DPAD_DOWN);
        press(r, FGP_BTN_DPAD_RIGHT);
        REQUIRE(focused(r) == "barter");
        press(r, FGP_BTN_DPAD_DOWN);
        CHECK(focused(r) == "combat_control");
        press(r, FGP_BTN_DPAD_DOWN);
        press(r, FGP_BTN_DPAD_RIGHT);
        CHECK(focused(r) == "combat_control"); /* declared edges */
        press(r, FGP_BTN_DPAD_UP);
        CHECK(focused(r) == "barter");
        press(r, FGP_BTN_DPAD_DOWN);
        press(r, FGP_BTN_DPAD_LEFT);
        CHECK(focused(r) == "replies");
        CHECK(focused_item(r) == 1);
    }
    SUBCASE("A clicks the button (no event code: a region of the dialog window)") {
        press(r, FGP_BTN_DPAD_RIGHT);
        press(r, FGP_BTN_DPAD_DOWN);
        REQUIRE(focused(r) == "combat_control");
        press(r, FGP_BTN_SOUTH);
        r.run(300);
        fgp_pointer p{};
        p.struct_size = sizeof p;
        fgp_get_pointer(r.ctx, &p);
        CHECK(p.x >= 913);
        CHECK(p.x < 927);
        CHECK(p.y >= 476);
        CHECK(p.y < 490);
    }
}

TEST_CASE("focus: no Combat Control for other speakers: Barter's down stays on Barter") {
    Rig r;
    keys(r);
    load(r, "dialog-1.json", {"dialog"});
    r.tick();
    press(r, FGP_BTN_DPAD_RIGHT);
    REQUIRE(focused(r) == "barter");
    press(r, FGP_BTN_DPAD_DOWN);
    CHECK(focused(r) == "barter");
}

TEST_CASE(
    "focus: shipped Combat Control panel graph (S-dialog, partycontrol) on Sulik's snapshot") {
    Rig r;
    keys(r);
    load(r, "partycontrol-1.json", {"dialog"});
    r.tick();
    REQUIRE(screen_id(r) == "partycontrol");
    CHECK(focused(r) == "talk");

    SUBCASE("three columns") {
        press(r, FGP_BTN_DPAD_DOWN);
        CHECK(focused(r) == "trade");
        press(r, FGP_BTN_DPAD_LEFT);
        CHECK(focused(r) == "defensive");
        press(r, FGP_BTN_DPAD_UP);
        CHECK(focused(r) == "aggressive");
        press(r, FGP_BTN_DPAD_UP);
        CHECK(focused(r) == "berserk");
        press(r, FGP_BTN_DPAD_LEFT);
        CHECK(focused(r) == "best_weapon");
        press(r, FGP_BTN_DPAD_DOWN);
        CHECK(focused(r) == "best_armor");
        press(r, FGP_BTN_DPAD_RIGHT);
        CHECK(focused(r) == "aggressive");
        press(r, FGP_BTN_DPAD_RIGHT);
        CHECK(focused(r) == "talk");
    }
    SUBCASE("Coward is disabled for Sulik: down from Defensive lands on Custom; Trade's down too") {
        press(r, FGP_BTN_DPAD_DOWN);
        press(r, FGP_BTN_DPAD_LEFT);
        REQUIRE(focused(r) == "defensive");
        press(r, FGP_BTN_DPAD_DOWN);
        CHECK(focused(r) == "custom");
        press(r, FGP_BTN_DPAD_UP);
        CHECK(focused(r) == "defensive");
        press(r, FGP_BTN_DPAD_RIGHT);
        CHECK(focused(r) == "trade");
        press(r, FGP_BTN_DPAD_DOWN);
        CHECK(focused(r) == "custom");
    }
    SUBCASE("B is Talk (escape)") {
        press(r, FGP_BTN_DPAD_LEFT);
        press(r, FGP_BTN_EAST);
        r.run(300);
        fgp_pointer p{};
        p.struct_size = sizeof p;
        fgp_get_pointer(r.ctx, &p);
        CHECK(p.x >= 913); /* the pointer went to Talk to click it */
        CHECK(p.y < 420);
    }
}
