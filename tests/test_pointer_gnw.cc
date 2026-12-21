/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Pointer clicks against the engine's button handling (GnwPointer, fake_host/gnw_pointer.h):
 * the shipped graphs on live snapshots, every tick followed by one engine poll. These cover the
 * clicks that used to get lost when the pointer had to leave the focused element first. */

#include "doctest.h"

#include "bind_rig.h"
#include "fake_host/gnw_pointer.h"
#include "fake_host/snapshot.h"
#include "focus/module.h"
#include "focus/runtime.h"
#include "pointer/driver.h"

#include <string>
#include <vector>

using bindtest::Rig;
namespace focus = fgp::focus;

namespace {

/* Element ids in the fo2 snapshots (snapshots/fo2). */
constexpr int32_t kDialogReview = 12; /* dialog-1: Review, window 'dialog' (no event codes) */
constexpr int32_t kQtyPlus = 6000, kQtyMinus = 7000, kQtyAll = 5000, kQtyDone = 500;

struct GnwRig {
    Rig r;
    fgp_test::GnwPointer gnw{r.fh};

    void load(const char *snapshot, std::initializer_list<const char *> conditions) {
        std::string err;
        REQUIRE_MESSAGE(
            fgp_test::load_snapshot_file(
                r.fh, std::string(FGP_FIXTURE_DIR) + "/../../snapshots/fo2/" + snapshot, &err),
            err);
        r.set_conditions(conditions);
    }
    void tick() {
        r.tick();
        gnw.poll(r.ctx);
    }
    void run(int ticks) {
        for (int i = 0; i < ticks; ++i)
            tick();
    }
    /* A pad tap, then enough polls for any click it queued to finish. */
    void press(int b) {
        r.down(b);
        tick();
        r.up(b);
        tick();
        run(12);
    }
    /* Pad mode with the cursor resting on the focused element, which the engine hovers: away
       and back with two D-pad steps. */
    void settle(int away, int back) {
        r.down(away);
        tick();
        r.up(away);
        run(12);
        r.down(back);
        tick();
        r.up(back);
        run(12);
        gnw.events.clear();
    }
    std::string focused() {
        focus::FocusInfo fi;
        if (!focus::current(*r.ctx, &fi) || !fi.screen || fi.node < 0)
            return "";
        return fi.screen->nodes[static_cast<size_t>(fi.node)].id;
    }
};

} // namespace

TEST_CASE("pointer/gnw: Y clicks Review from a reply (off-focus shortcut)") {
    GnwRig g;
    g.r.fh.keys["b"] = 'b';
    g.load("dialog-1.json", {"dialog"});
    g.tick();
    g.settle(FGP_BTN_DPAD_UP, FGP_BTN_DPAD_DOWN);
    REQUIRE(g.focused() == "replies");

    SUBCASE("default tunables: the click lands") {
        g.press(FGP_BTN_NORTH);
        INFO(g.gnw.describe());
        CHECK(g.gnw.clicks_on(kDialogReview) == 1);
        CHECK(g.gnw.lost_presses == 0);
    }
    SUBCASE("without the leave poll the engine drops it (the S-dialog bug)") {
        REQUIRE(fgp_tunable_set(g.r.ctx, "pointer.click_leave_polls", 0) == FGP_OK);
        g.press(FGP_BTN_NORTH);
        INFO(g.gnw.describe());
        CHECK(g.gnw.clicks_on(kDialogReview) == 0);
        CHECK(g.gnw.lost_presses == 1);
    }
    SUBCASE("from Barter, and twice in a row from the reply") {
        g.press(FGP_BTN_DPAD_RIGHT);
        REQUIRE(g.focused() == "barter");
        g.run(12);
        g.press(FGP_BTN_NORTH);
        g.press(FGP_BTN_DPAD_LEFT);
        REQUIRE(g.focused() == "replies");
        g.run(12);
        g.press(FGP_BTN_NORTH);
        INFO(g.gnw.describe());
        CHECK(g.gnw.clicks_on(kDialogReview) == 2);
        CHECK(g.gnw.lost_presses == 0);
    }
}

TEST_CASE("pointer/gnw: back-to-back clicks on two different elements") {
    GnwRig g;
    g.r.fh.keys["1"] = '1';
    g.load("quantity-1.json", {"counter"});
    g.tick();
    g.settle(FGP_BTN_DPAD_DOWN, FGP_BTN_DPAD_UP);
    REQUIRE(g.focused() == "value");

    SUBCASE("All then Done, queued in consecutive ticks") {
        /* Y is click:all, A on the value is click:done; the second press arrives while the first
           click is still in flight. */
        g.r.down(FGP_BTN_NORTH);
        g.tick();
        g.r.up(FGP_BTN_NORTH);
        g.r.down(FGP_BTN_SOUTH);
        g.tick();
        g.r.up(FGP_BTN_SOUTH);
        g.run(20);
        INFO(g.gnw.describe());
        CHECK(g.gnw.ups_with_code(kQtyAll) == 1);
        CHECK(g.gnw.ups_with_code(kQtyDone) == 1);
        CHECK(g.gnw.lost_presses == 0);
    }
    SUBCASE("driver level: two clicks queued at once, the pointer resting on a third button") {
        /* All's centre, then Done's, from the value region the cursor rests on. */
        REQUIRE(fgp::pointer::click(*g.r.ctx, 630 + 47, 309 + 16));
        REQUIRE(fgp::pointer::click(*g.r.ctx, 608 + 7, 357 + 8));
        g.run(20);
        INFO(g.gnw.describe());
        CHECK(g.gnw.ups_with_code(kQtyAll) == 1);
        CHECK(g.gnw.ups_with_code(kQtyDone) == 1);
        CHECK(g.gnw.lost_presses == 0);
    }
}

TEST_CASE("pointer/gnw: adjuster steps hit +/- every time, alternating directions") {
    GnwRig g;
    g.r.fh.keys["1"] = '1';
    g.load("quantity-1.json", {"counter"});
    g.tick();
    g.settle(FGP_BTN_DPAD_DOWN, FGP_BTN_DPAD_UP);
    REQUIRE(g.focused() == "value");

    /* Quick taps (one poll down, one up): the next step is queued while the last click is in
       flight, so the pointer's return to the value and the next click's move land in one poll
       and the pointer jumps from one of the +/- buttons straight to the other. */
    auto taps = [&g] {
        const int seq[] = {FGP_BTN_DPAD_RIGHT, FGP_BTN_DPAD_LEFT, FGP_BTN_DPAD_RIGHT,
                           FGP_BTN_DPAD_RIGHT, FGP_BTN_DPAD_LEFT};
        for (int b : seq) {
            g.r.down(b);
            g.tick();
            g.r.up(b);
            g.tick();
        }
        g.run(20);
    };
    SUBCASE("default tunables") {
        taps();
        INFO(g.gnw.describe());
        CHECK(g.gnw.downs_with_code(kQtyPlus) == 3);
        CHECK(g.gnw.downs_with_code(kQtyMinus) == 2);
        CHECK(g.gnw.lost_presses == 0);
        CHECK(g.focused() == "value");
    }
    SUBCASE("without the leave poll a jump between + and - loses the press") {
        REQUIRE(fgp_tunable_set(g.r.ctx, "pointer.click_leave_polls", 0) == FGP_OK);
        taps();
        INFO(g.gnw.describe());
        CHECK(g.gnw.lost_presses > 0);
    }
}

TEST_CASE("pointer/gnw: B clicks Cancel on Save/Load and Done on Options from the focused entry") {
    GnwRig g;
    g.r.fh.keys["enter"] = 13;
    for (int i = 0; i < 10; ++i)
        g.r.fh.keys["ls_slot_" + std::to_string(i)] = 2100 + i;

    SUBCASE("Save/Load: from a slot (the cursor rests on the slot list's button)") {
        g.load("saveload-1.json", {"load_game"});
        g.r.fh.int_queries["saveload.row"] = 3;
        g.run(2);
        g.settle(FGP_BTN_DPAD_UP, FGP_BTN_DPAD_DOWN);
        REQUIRE(g.focused() == "slot4");
        g.press(FGP_BTN_EAST);
        INFO(g.gnw.describe());
        CHECK(g.gnw.ups_with_code(501) == 1); /* Cancel */
        CHECK(g.gnw.ups_with_code(500) == 0);
        CHECK(g.gnw.lost_presses == 0);
        CHECK(g.r.key_downs(bindtest::kEscape) == 0);
    }
    SUBCASE("Options: from Save Game") {
        g.load("options-1.json", {"options"});
        g.run(2);
        g.settle(FGP_BTN_DPAD_DOWN, FGP_BTN_DPAD_UP);
        REQUIRE(g.focused() == "save");
        g.press(FGP_BTN_EAST);
        INFO(g.gnw.describe());
        CHECK(g.gnw.ups_with_code(504) == 1); /* Done */
        CHECK(g.gnw.lost_presses == 0);
        CHECK(g.r.key_downs(bindtest::kEscape) == 0);
    }
}

TEST_CASE("pointer/gnw: with its graph off, a known screen runs the fallback ladder") {
    GnwRig g;
    g.load("options-1.json", {"options"});
    g.run(2);
    focus::FocusInfo fi;
    REQUIRE(focus::current(*g.r.ctx, &fi));
    REQUIRE(fi.screen);
    CHECK_FALSE(fi.fallback);

    REQUIRE(fgp::focus::set_screen_enabled(*g.r.ctx, "options", false));
    CHECK(fgp::focus::disabled_screens(*g.r.ctx) == std::vector<std::string>{"options"});
    CHECK_FALSE(fgp::focus::set_screen_enabled(*g.r.ctx, "no_such_screen", false));
    g.settle(FGP_BTN_DPAD_DOWN, FGP_BTN_DPAD_UP);
    REQUIRE(focus::current(*g.r.ctx, &fi));
    CHECK(fi.fallback);
    CHECK(fi.screen == nullptr);

    REQUIRE(fgp::focus::set_screen_enabled(*g.r.ctx, "options", true));
    CHECK_FALSE(fgp::focus::set_screen_enabled(*g.r.ctx, "options", true));
    g.run(2);
    REQUIRE(focus::current(*g.r.ctx, &fi));
    CHECK_FALSE(fi.fallback);
    CHECK(g.focused() != "");
}
