/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* V01: inventory verbs through the engine's own UI. Holding A holds the pointer down on the item
 * (the engine's press-and-hold menu), up/down move the held pointer, the release picks; X / Y
 * drag a list item onto the hand slots and X drags a slot's item back to the list. Shipped fo2
 * inventory graph on its live snapshot (snapshots/fo2/inventory-1.json), full pipeline. */

#include "doctest.h"

#include "bind_rig.h"
#include "fake_host/snapshot.h"
#include "focus/runtime.h"
#include "overlay/hud.h"

#include <cstring>
#include <string>
#include <vector>

using bindtest::Rig;
namespace focus = fgp::focus;
namespace hud = fgp::overlay::hud;

namespace {

/* One published pointer state per tick. */
struct Sample {
    uint32_t buttons;
    int32_t x, y;
};

/* Pointer edges: "L+x,y" left down, "L-x,y" left up, "R+"/"R-" the right button, "M x,y" a move
   while the left button is held. */
struct V01Rig {
    Rig r;
    std::vector<Sample> samples;
    Sample base{0, -1, -1}; /* the pointer before samples[0] */
    explicit V01Rig(int32_t cursor = 0) {
        r.fh.int_queries["inv.cursor"] = cursor;
        std::string err;
        REQUIRE_MESSAGE(
            fgp_test::load_snapshot_file(
                r.fh, std::string(FGP_FIXTURE_DIR) + "/../../snapshots/fo2/inventory-1.json", &err),
            err);
        tick();
        tick();
    }
    void tick(uint64_t step = 16) {
        r.tick(step);
        fgp_pointer p;
        std::memset(&p, 0, sizeof p);
        p.struct_size = sizeof p;
        fgp_get_pointer(r.ctx, &p);
        samples.push_back(Sample{p.buttons, p.x, p.y});
    }
    void run(uint64_t ms) {
        for (uint64_t t = 0; t < ms; t += 16)
            tick();
    }
    void press(int b) {
        r.down(b);
        tick();
        r.up(b);
        tick();
    }
    std::string focused() {
        focus::FocusInfo fi;
        if (!focus::current(*r.ctx, &fi) || !fi.screen || fi.node < 0)
            return "";
        return fi.screen->nodes[static_cast<size_t>(fi.node)].id;
    }
    /* Take the pad over from the mouse (the first press only does that) and settle. */
    void take_over() {
        press(FGP_BTN_DPAD_DOWN);
        press(FGP_BTN_DPAD_UP);
        run(300);
        clear();
    }
    void clear() {
        if (!samples.empty())
            base = samples.back();
        samples.clear();
    }
    std::vector<std::string> edges() const {
        std::vector<std::string> out;
        uint32_t prev = base.buttons;
        int32_t px = base.x, py = base.y;
        for (const Sample &s : samples) {
            const std::string at = std::to_string(s.x) + "," + std::to_string(s.y);
            if ((s.buttons & FGP_PTR_LEFT) && (prev & FGP_PTR_LEFT) && (s.x != px || s.y != py))
                out.push_back("M " + at);
            if ((s.buttons ^ prev) & FGP_PTR_LEFT)
                out.push_back(std::string(s.buttons & FGP_PTR_LEFT ? "L+" : "L-") + at);
            if ((s.buttons ^ prev) & FGP_PTR_RIGHT)
                out.push_back(std::string(s.buttons & FGP_PTR_RIGHT ? "R+" : "R-") + at);
            prev = s.buttons;
            px = s.x;
            py = s.y;
        }
        return out;
    }
    bool left_held() const { return !samples.empty() && (samples.back().buttons & FGP_PTR_LEFT); }
};

std::string join(const std::vector<std::string> &v) {
    std::string s;
    for (const std::string &x : v)
        s += (s.empty() ? "" : " | ") + x;
    return s;
}

/* Centres of the snapshot's elements (logical px). */
constexpr int32_t kRow0X = 436 + 32, kRow0Y = 156 + 24;
constexpr int32_t kItem1X = 544 + 45, kItem1Y = 407 + 30;
constexpr int32_t kItem2X = 635 + 45, kItem2Y = 407 + 30;
constexpr int32_t kDropX = 436 + 32, kDropY = 396 + 24; /* list_drop: the last visible row */

} // namespace

TEST_CASE("V01: a tap of A on an item still examines (right click, click, right click)") {
    V01Rig e;
    e.take_over();
    REQUIRE(e.focused() == "items");
    e.press(FGP_BTN_SOUTH);
    e.run(400);
    const std::string at = std::to_string(kRow0X) + "," + std::to_string(kRow0Y);
    CHECK(join(e.edges()) ==
          join({"R+" + at, "R-" + at, "L+" + at, "L-" + at, "R+" + at, "R-" + at}));
}

TEST_CASE("V01: holding A holds the pointer on the item; up/down move it; the release picks") {
    V01Rig e; /* inv.cursor 0: the hand cursor, so prepare right-clicks to the arrow */
    e.take_over();
    REQUIRE(e.focused() == "items");
    e.r.down(FGP_BTN_SOUTH);
    e.run(900);
    CHECK(e.left_held());
    const std::string at = std::to_string(kRow0X) + "," + std::to_string(kRow0Y);
    CHECK(join(e.edges()) == join({"R+" + at, "R-" + at, "L+" + at}));
    focus::HoldMenuInfo hm;
    CHECK(focus::hold_menu(*e.r.ctx, &hm));

    /* D-pad and left stick step the held pointer pointer.menu_step_px (12) at a time; focus
       does not move */
    e.clear();
    e.press(FGP_BTN_DPAD_DOWN);
    e.run(100);
    e.press(FGP_BTN_DPAD_DOWN);
    e.run(100);
    e.press(FGP_BTN_DPAD_UP);
    e.run(100);
    CHECK(e.left_held());
    CHECK(e.focused() == "items");
    const std::string x = std::to_string(kRow0X) + ",";
    CHECK(join(e.edges()) ==
          join({"M " + x + std::to_string(kRow0Y + 12), "M " + x + std::to_string(kRow0Y + 24),
                "M " + x + std::to_string(kRow0Y + 12)}));

    /* the release lets go where the pointer is; the engine is back on the arrow cursor, so the
       restore right-clicks to the hand cursor */
    e.clear();
    e.r.fh.int_queries["inv.cursor"] = 1;
    e.r.up(FGP_BTN_SOUTH);
    e.run(400);
    CHECK_FALSE(focus::hold_menu(*e.r.ctx, &hm));
    const std::vector<std::string> ed = e.edges();
    REQUIRE(ed.size() >= 1);
    CHECK(ed[0] == "L-" + x + std::to_string(kRow0Y + 12));
    CHECK(join(ed) == join({"L-" + x + std::to_string(kRow0Y + 12), "R+" + at, "R-" + at}));
}

TEST_CASE("V01: no prepare / restore when the engine is already on the arrow cursor") {
    V01Rig e(1);
    e.take_over();
    e.r.down(FGP_BTN_SOUTH);
    e.run(900);
    e.r.up(FGP_BTN_SOUTH);
    e.run(400);
    const std::string at = std::to_string(kRow0X) + "," + std::to_string(kRow0Y);
    CHECK(join(e.edges()) == join({"L+" + at, "L-" + at}));
}

TEST_CASE("V01: the held menu's highlighted icon wears the A badge (from the host's rect)") {
    V01Rig e;
    e.take_over();
    const int before = hud::badge_count(*e.r.ctx);
    CHECK(before >= 1);
    e.r.fh.int_queries["actmenu.count"] = 4;
    e.r.fh.int_queries["actmenu.x"] = 500;
    e.r.fh.int_queries["actmenu.y"] = 170;
    e.r.fh.int_queries["actmenu.w"] = 40;
    e.r.fh.int_queries["actmenu.h"] = 40;
    e.r.down(FGP_BTN_SOUTH);
    e.run(900);
    /* the focused item's A / X / Y step aside for the one menu badge; the "always" shortcut
       badges (B on Leave bag / Done) stay */
    CHECK(hud::badge_count(*e.r.ctx) == before - 2);
    bool right_of_icon = false;
    for (int i = 0; i < e.r.ctx->draw_list.cmd_count; ++i) {
        const fgp_draw_cmd &c = e.r.ctx->draw_list.cmds[i];
        if (c.op == FGP_DRAW_GLYPH && c.rect.x >= 540 && c.rect.y < 210 &&
            c.rect.y + c.rect.h > 170)
            right_of_icon = true;
    }
    CHECK(right_of_icon);
    e.r.up(FGP_BTN_SOUTH);
    e.run(400);
    CHECK(hud::badge_count(*e.r.ctx) == before);
}

TEST_CASE("V01: X / Y drag a list item onto Item 1 / Item 2; X on a slot drags it to the list") {
    V01Rig e;
    e.take_over();
    REQUIRE(e.focused() == "items");
    const std::string row0 = std::to_string(kRow0X) + "," + std::to_string(kRow0Y);
    e.press(FGP_BTN_WEST);
    e.run(400);
    const std::string i1 = std::to_string(kItem1X) + "," + std::to_string(kItem1Y);
    CHECK(join(e.edges()) == join({"L+" + row0, "M " + i1, "L-" + i1}));

    e.clear();
    e.press(FGP_BTN_NORTH);
    e.run(400);
    const std::string i2 = std::to_string(kItem2X) + "," + std::to_string(kItem2Y);
    CHECK(join(e.edges()) == join({"L+" + row0, "M " + i2, "L-" + i2}));

    /* Item 1 slot: X puts its item back on the last visible list row */
    e.press(FGP_BTN_DPAD_RIGHT);
    e.press(FGP_BTN_DPAD_RIGHT);
    REQUIRE(e.focused() == "item1");
    e.run(300);
    e.clear();
    e.press(FGP_BTN_WEST);
    e.run(400);
    const std::string drop = std::to_string(kDropX) + "," + std::to_string(kDropY);
    CHECK(join(e.edges()) == join({"L+" + i1, "M " + drop, "L-" + drop}));
}

TEST_CASE("V01: holding A on a node without hold_menu is a plain A") {
    V01Rig e;
    e.take_over();
    e.press(FGP_BTN_DPAD_RIGHT);
    e.press(FGP_BTN_DPAD_UP); /* the portrait button: leaves a bag */
    REQUIRE(e.focused() == "bag_exit");
    e.run(300);
    e.clear();
    e.r.down(FGP_BTN_SOUTH);
    e.run(900);
    e.r.up(FGP_BTN_SOUTH);
    e.run(300);
    const std::string at = std::to_string(566 + 30) + "," + std::to_string(158 + 50);
    CHECK(join(e.edges()) == join({"L+" + at, "L-" + at}));
}

TEST_CASE("V01b: X on an armour item drags it onto the Armor slot; on other items onto Item 1") {
    V01Rig e;
    /* row 0 (code 1000) is pid 1, armour; row 1 (code 1001) pid 8, not armour (unanswered) */
    e.r.fh.int_queries_arg[{"inv.pid", 1000}] = 1;
    e.r.fh.int_queries_arg[{"inv.pid", 1001}] = 8;
    e.r.fh.int_queries_arg[{"inv.is_armor", 1}] = 1;
    e.take_over();
    REQUIRE(e.focused() == "items");
    const std::string row0 = std::to_string(kRow0X) + "," + std::to_string(kRow0Y);
    e.press(FGP_BTN_WEST);
    e.run(400);
    const std::string armor = std::to_string(544 + 45) + "," + std::to_string(304 + 30);
    CHECK(join(e.edges()) == join({"L+" + row0, "M " + armor, "L-" + armor}));

    e.press(FGP_BTN_DPAD_DOWN);
    e.run(300);
    e.clear();
    e.press(FGP_BTN_WEST);
    e.run(400);
    const std::string row1 = std::to_string(kRow0X) + "," + std::to_string(kRow0Y + 48);
    const std::string i1 = std::to_string(kItem1X) + "," + std::to_string(kItem1Y);
    CHECK(join(e.edges()) == join({"L+" + row1, "M " + i1, "L-" + i1}));

    /* Y stays Item 2 for armour too */
    e.press(FGP_BTN_DPAD_UP);
    e.run(300);
    e.clear();
    e.press(FGP_BTN_NORTH);
    e.run(400);
    const std::string i2 = std::to_string(kItem2X) + "," + std::to_string(kItem2Y);
    CHECK(join(e.edges()) == join({"L+" + row0, "M " + i2, "L-" + i2}));

    /* X on the Armor slot drags the armour back to the list */
    e.press(FGP_BTN_DPAD_RIGHT);
    REQUIRE(e.focused() == "armor");
    e.run(300);
    e.clear();
    e.press(FGP_BTN_WEST);
    e.run(400);
    const std::string drop = std::to_string(kDropX) + "," + std::to_string(kDropY);
    CHECK(join(e.edges()) == join({"L+" + armor, "M " + drop, "L-" + drop}));
}
