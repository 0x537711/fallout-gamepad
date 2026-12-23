/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* The wheel widget (Q01, architecture §3.14, UX §2.4, §2.5): the action wheel on hold A / hold
 * RB, the shortcuts wheel on hold Menu. */

#include "doctest.h"

#include "bind_rig.h"
#include "widgets/wheel.h"
#include "world/act.h"
#include "world/focus.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using bindtest::Rig;
namespace bd = fgp::bindings;
namespace wh = fgp::wheel;
namespace wf = fgp::world::focus;

namespace {

/* slot indices (data/wheels/object.json, shortcuts.json) */
constexpr int kUp = 0, kUpRight = 1, kRight = 2, kDown = 4, kDownLeft = 5, kLeft = 6, kUpLeft = 7;

constexpr fgp_handle kDoor = 7, kPlayer = 99;
constexpr int32_t kVerbUse = 6, kVerbLook = 3, kVerbItem = 2, kVerbSkill = 8, kVerbRotate = 4;

fgp_radial_item item(int32_t slot, const char *label, int32_t command, int32_t icon = -1) {
    fgp_radial_item it;
    std::memset(&it, 0, sizeof it);
    it.slot = slot;
    std::snprintf(it.label, sizeof it.label, "%s", label);
    it.icon = icon;
    it.command = command;
    it.arg = 0;
    it.enabled = 1;
    return it;
}

struct WheelRig : Rig {
    WheelRig() {
        fh.state.player_tile = 5000;
        fh.state.player_x = 320;
        fh.state.player_y = 240;
        fh.state.screen_w = 640;
        fh.state.screen_h = 480;
        fh.state.map_generation = 1;
        const char *acts[] = {"skilldex", "character", "pipboy",
                              "automap",  "quicksave", "quickload_ask"};
        int id = 200;
        for (const char *a : acts)
            fh.actions[a] = id++;
        /* "rest" is unknown to this host: its wedge is dimmed */
        fh.handle_queries["player"] = kPlayer;
        REQUIRE(fgp_tunable_set(ctx, "ambient.enabled", 0) == FGP_OK);

        fgp_test::FakeObject door;
        door.obj.handle = kDoor;
        door.obj.kind = FGP_OBJ_DOOR;
        door.obj.flags = FGP_OF_ON_SCREEN | FGP_OF_HAS_DEFAULT_ACTION;
        door.obj.hot_x = 400;
        door.obj.hot_y = 200;
        door.obj.sprite_rect = {390, 170, 20, 40};
        door.obj.hex_distance = 3;
        std::snprintf(door.obj.name, sizeof door.obj.name, "Door");
        std::snprintf(door.target.name, sizeof door.target.name, "Door");
        std::snprintf(door.target.verb, sizeof door.target.verb, "Use");
        door.actions.push_back(item(FGP_RADIAL_DEFAULT, "Use", kVerbUse, 11));
        door.actions.push_back(item(FGP_RADIAL_LOOK, "Look", kVerbLook, 12));
        door.actions.push_back(item(FGP_RADIAL_USE_ITEM_ON, "Use item on", kVerbItem, 13));
        door.actions.push_back(item(FGP_RADIAL_USE_SKILL_ON, "Use skill on", kVerbSkill, 14));
        fh.objects.push_back(door);

        fgp_test::FakeObject me;
        me.obj.handle = kPlayer;
        me.obj.kind = FGP_OBJ_CRITTER;
        me.obj.hot_x = 320;
        me.obj.hot_y = 240;
        std::snprintf(me.obj.name, sizeof me.obj.name, "Chosen One");
        me.actions.push_back(item(FGP_RADIAL_ROTATE, "Rotate", kVerbRotate));
        me.actions.push_back(item(FGP_RADIAL_LOOK, "Look", kVerbLook));
        fh.objects.push_back(me);

        /* a 2x2 icon for the door's Use */
        fh.icons[11] = std::string(16, '\x7f');
        fh.icon_size[11] = {2, 2};
        tick();
    }
    void focus_door() {
        wf::choose(*ctx, kDoor, wf::Source::Step);
        tick();
    }
    void safe() { fgp_safe_point(ctx, FGP_PHASE_WORLD); }
    int performs_of(int32_t type) const {
        int n = 0;
        for (const fgp_test::PerformRecord &p : fh.performs)
            n += p.cmd.type == type;
        return n;
    }
    void stick(bool left, float x, float y) {
        pad.axes[left ? FGP_AXIS_LX : FGP_AXIS_RX] = x;
        pad.axes[left ? FGP_AXIS_LY : FGP_AXIS_RY] = y;
    }
    int events_named(const char *ev) const {
        int n = 0;
        std::string key = std::string("\"event\":\"") + ev + "\"";
        for (const std::string &e : events)
            n += e.find(key) != std::string::npos;
        return n;
    }
    bool has_event_text(const char *text) const {
        for (const std::string &e : events)
            if (e.find(text) != std::string::npos)
                return true;
        return false;
    }
};

std::string labels(const wh::View &v) {
    std::string s;
    for (const wh::SlotView &sl : v.slots)
        s += sl.label + (sl.enabled ? "+" : "-") + "|";
    return s;
}

} // namespace

TEST_CASE("wheel: hold A and hold RB open the same slots on the focus") {
    WheelRig r;
    r.focus_door();
    r.down(FGP_BTN_SOUTH);
    r.run(320);
    REQUIRE(wh::is_open(*r.ctx));
    wh::View a = wh::view(*r.ctx);
    CHECK(a.kind == wh::Kind::Object);
    CHECK(a.target == kDoor);
    CHECK(a.name == "Door");
    CHECK(a.held);
    CHECK(a.opener == FGP_BTN_SOUTH);
    r.up(FGP_BTN_SOUTH);
    r.tick();
    CHECK(!wh::is_open(*r.ctx));
    r.safe();
    CHECK(r.fh.performs.empty());

    r.down(FGP_BTN_RSHOULDER);
    r.run(400);
    REQUIRE(wh::is_open(*r.ctx));
    wh::View b = wh::view(*r.ctx);
    CHECK(b.target == kDoor);
    CHECK(b.opener == FGP_BTN_RSHOULDER);
    CHECK(labels(a) == labels(b));
    CHECK(a.slots[kUp].label == "Use");
    CHECK(a.slots[kUp].enabled);
    CHECK(a.slots[kLeft].label == "Look");
    CHECK(a.slots[kRight].label == "Use item on");
    CHECK(a.slots[kDown].label == "Use skill on");
    /* verbs the door does not offer are dimmed, not removed */
    CHECK(a.slots[kUpRight].label == "Push");
    CHECK(!a.slots[kUpRight].enabled);
    CHECK(a.slots[kUpLeft].label == "Rotate");
    CHECK(!a.slots[kUpLeft].enabled);
    /* the highlighted wedge wears the button that picks it: letting go of RB */
    r.stick(false, 0, -1.0f);
    r.run(50);
    CHECK(wh::view(*r.ctx).highlight == kUp);
    CHECK(wh::last_layout(*r.ctx).pick_glyph == "rb");
    r.stick(false, 0, 0);
    r.up(FGP_BTN_RSHOULDER);
    r.tick();
}

TEST_CASE("wheel: hold A, left stick up, release picks the default action") {
    WheelRig r;
    r.focus_door();
    r.down(FGP_BTN_SOUTH);
    r.run(320);
    r.stick(true, 0, -1.0f);
    r.run(50);
    CHECK(wh::view(*r.ctx).highlight == kUp);
    CHECK(fgp::world::act::hint_text(*r.ctx).empty()); /* no "A <verb>" under the wheel */
    CHECK(wh::last_layout(*r.ctx).pick_glyph == "a");  /* letting go of A picks it */
    r.up(FGP_BTN_SOUTH);
    r.tick();
    CHECK(!wh::is_open(*r.ctx));
    r.safe();
    REQUIRE(r.performs_of(FGP_CMD_RADIAL_PICK) == 1);
    const fgp_command &c = r.fh.performs.back().cmd;
    CHECK(c.target == kDoor);
    CHECK(c.arg == kVerbUse);
    CHECK(r.performs_of(FGP_CMD_INTERACT) == 0); /* the hold was not also a tap */
    CHECK(r.has_event_text("\"result\":\"picked\""));
    CHECK(r.has_event_text("\"steps\":1"));
    /* the left stick, still pushed, does not walk until it has been neutral */
    float wx = 0, wy = 0;
    r.tick();
    CHECK(bd::stick(*r.ctx, bd::Role::Walk, &wx, &wy));
    CHECK(wy == 0.0f);
    r.stick(true, 0, 0);
    r.tick();
    r.stick(true, 0, -1.0f);
    r.tick();
    CHECK(bd::stick(*r.ctx, bd::Role::Walk, &wx, &wy));
    CHECK(wy < -0.5f);
}

TEST_CASE(
    "wheel: hold RB, right stick left, release picks Look; stick and button let go together") {
    WheelRig r;
    r.focus_door();
    r.down(FGP_BTN_RSHOULDER);
    r.run(400);
    r.stick(false, -1.0f, 0);
    r.run(50);
    CHECK(wh::view(*r.ctx).highlight == kLeft);
    /* the left stick does not steer the RB wheel */
    r.stick(true, 1.0f, 0);
    r.run(50);
    CHECK(wh::view(*r.ctx).highlight == kLeft);
    r.stick(true, 0, 0);
    r.stick(false, 0, 0); /* same tick as the release: the latch keeps the wedge */
    r.up(FGP_BTN_RSHOULDER);
    r.tick();
    r.safe();
    REQUIRE(r.performs_of(FGP_CMD_RADIAL_PICK) == 1);
    CHECK(r.fh.performs.back().cmd.arg == kVerbLook);
}

TEST_CASE("wheel: hold RB, pick with the right stick still pushed: no browse until it centres") {
    WheelRig r;
    r.focus_door();
    r.down(FGP_BTN_RSHOULDER);
    r.run(400);
    r.stick(false, -1.0f, 0);
    r.run(50);
    CHECK(wh::view(*r.ctx).highlight == kLeft);
    r.up(FGP_BTN_RSHOULDER); /* the stick stays pushed past the pick */
    r.tick();
    CHECK(!wh::is_open(*r.ctx));
    r.safe();
    REQUIRE(r.performs_of(FGP_CMD_RADIAL_PICK) == 1);
    float x = 0, y = 0;
    for (int i = 0; i < 20; ++i) {
        r.tick();
        CHECK(!wf::info(*r.ctx).browsing);
        CHECK(bd::stick(*r.ctx, bd::Role::Select, &x, &y));
        CHECK(x == 0.0f);
    }
    /* centred, then pushed again: the stick browses as usual */
    r.stick(false, 0, 0);
    r.tick();
    r.stick(false, 0.7f, -0.7f); /* up-right, at the door */
    r.tick();
    r.tick();
    CHECK(wf::info(*r.ctx).browsing);
}

TEST_CASE("wheel: a centred release closes with nothing done") {
    WheelRig r;
    r.focus_door();
    for (int btn : {FGP_BTN_SOUTH, FGP_BTN_RSHOULDER}) {
        r.down(btn);
        r.run(400);
        REQUIRE(wh::is_open(*r.ctx));
        /* pointed, then centred for longer than the latch */
        r.stick(btn == FGP_BTN_SOUTH, 1.0f, 0);
        r.run(50);
        r.stick(btn == FGP_BTN_SOUTH, 0, 0);
        r.run(300);
        CHECK(wh::view(*r.ctx).highlight == -1);
        r.up(btn);
        r.tick();
        CHECK(!wh::is_open(*r.ctx));
        CHECK(r.top() == "world.walk");
        r.safe();
        CHECK(r.fh.performs.empty());
    }
}

TEST_CASE("wheel: B closes at any time and nothing falls through to the world") {
    WheelRig r;
    r.focus_door();
    r.fh.state.player_flags = FGP_PF_MOVING;
    r.down(FGP_BTN_RSHOULDER);
    r.run(400);
    r.stick(false, 0, -1.0f);
    r.run(50);
    r.click(FGP_BTN_EAST);
    CHECK(!wh::is_open(*r.ctx));
    CHECK(wf::info(*r.ctx).handle == kDoor); /* world.cancel did not drop the focus */
    r.stick(false, 0, 0);
    r.up(FGP_BTN_RSHOULDER);
    r.tick();
    r.safe();
    CHECK(r.fh.performs.empty()); /* no pick, no STOP_MOVE from world.cancel */
}

TEST_CASE("wheel: a dimmed wedge picks nothing") {
    WheelRig r;
    r.focus_door();
    r.down(FGP_BTN_SOUTH);
    r.run(320);
    r.stick(true, 0.7f, -0.7f); /* up-right: Push, which a door does not offer */
    r.run(50);
    CHECK(wh::view(*r.ctx).highlight == kUpRight);
    r.up(FGP_BTN_SOUTH);
    r.tick();
    CHECK(!wh::is_open(*r.ctx));
    r.safe();
    CHECK(r.fh.performs.empty());
    CHECK(r.has_event_text("\"result\":\"dimmed\""));
}

TEST_CASE("wheel: the shortcuts wheel stays open when released unaimed, then A picks") {
    WheelRig r;
    r.down(FGP_BTN_START);
    r.run(400);
    REQUIRE(wh::is_open(*r.ctx));
    wh::View v = wh::view(*r.ctx);
    CHECK(v.kind == wh::Kind::Shortcuts);
    CHECK(v.slots[kUp].label == "Inventory");
    CHECK(v.slots[kUp].enabled);
    CHECK(v.slots[kDown].label == "Rest");
    CHECK(!v.slots[kDown].enabled); /* unknown to this host */
    r.up(FGP_BTN_START);
    r.tick();
    REQUIRE(wh::is_open(*r.ctx));
    CHECK(!wh::view(*r.ctx).held);
    CHECK(r.top() == "radial.shortcuts");
    /* either stick steers now: the right stick to the left wedge, Quick save */
    r.stick(false, -1.0f, 0);
    r.run(50);
    CHECK(wh::view(*r.ctx).highlight == kLeft);
    CHECK(wh::last_layout(*r.ctx).pick_glyph == "a"); /* not held: A (radial.pick) picks */
    r.events.clear();
    r.click(FGP_BTN_SOUTH);
    CHECK(!wh::is_open(*r.ctx));
    r.safe();
    REQUIRE(r.performs_of(FGP_CMD_HOST_ACTION) == 1);
    CHECK(r.fh.performs.back().cmd.arg == r.fh.actions["quicksave"]);
    CHECK(r.has_event_text("\"text\":\"Quick saved\""));
    CHECK(r.has_event_text("\"steps\":2"));
    CHECK(r.performs_of(FGP_CMD_INTERACT) == 0);
    r.stick(false, 0, 0);
    r.tick();

    /* steered with the left stick while Menu is held: release picks Inventory */
    r.down(FGP_BTN_START);
    r.run(400);
    r.stick(true, 0, -1.0f);
    r.run(50);
    CHECK(wh::last_layout(*r.ctx).pick_glyph == "menu"); /* held: letting go of Menu picks */
    r.up(FGP_BTN_START);
    r.tick();
    r.safe();
    CHECK(r.fh.performs.back().cmd.type == FGP_CMD_HOST_ACTION);
    CHECK(r.fh.performs.back().cmd.arg == r.fh.actions["inventory"]);
    /* tap Menu is still Options */
    r.stick(true, 0, 0);
    r.tick();
    r.click(FGP_BTN_START);
    r.safe();
    CHECK(r.fh.performs.back().cmd.arg == r.fh.actions["options"]);
}

TEST_CASE("wheel: data icons fill wedges the host gives no art for") {
    WheelRig r;
    /* the host names its own art for a dimmed verb and for a shortcut (query icon.<name>) */
    r.fh.int_queries["icon.push"] = 21;
    r.fh.int_queries["icon.inventory"] = 22;
    r.fh.icons[21] = std::string(16, '\x7f');
    r.fh.icon_size[21] = {2, 2};
    r.fh.icons[22] = std::string(16, '\x7f');
    r.fh.icon_size[22] = {2, 2};
    r.focus_door();
    r.down(FGP_BTN_SOUTH);
    r.run(320);
    REQUIRE(wh::is_open(*r.ctx));
    wh::View v = wh::view(*r.ctx);
    CHECK(v.slots[kUp].icon == "host");      /* reported by the host with the verb */
    CHECK(!v.slots[kUpRight].enabled);       /* Push: the door does not offer it */
    CHECK(v.slots[kUpRight].icon == "host"); /* data game:push */
    CHECK(v.slots[kUpLeft].icon == "box");   /* game:rotate: this host has no such art */
    r.up(FGP_BTN_SOUTH);
    r.tick();

    r.down(FGP_BTN_START);
    r.run(400);
    REQUIRE(wh::is_open(*r.ctx));
    v = wh::view(*r.ctx);
    CHECK(v.kind == wh::Kind::Shortcuts);
    CHECK(v.slots[kUp].icon == "host");      /* Inventory: game:inventory */
    CHECK(v.slots[kLeft].icon == "lib");     /* Quick save: lib:wheel_quicksave */
    CHECK(v.slots[kDownLeft].icon == "lib"); /* Quick load */
    CHECK(v.slots[kRight].icon == "box");    /* Pip-Boy: no art from this host */
    r.up(FGP_BTN_START);
    r.tick();
}

TEST_CASE("wheel: shortcuts illegal in combat are dimmed") {
    WheelRig r;
    r.set_conditions({"combat", "player_turn"});
    r.tick();
    r.down(FGP_BTN_START);
    r.run(400);
    REQUIRE(wh::is_open(*r.ctx));
    wh::View v = wh::view(*r.ctx);
    CHECK(v.slots[kRight].label == "Pip-Boy");
    CHECK(!v.slots[kRight].enabled);
    CHECK(v.slots[kUpRight].enabled);  /* Skilldex */
    CHECK(v.slots[kDownLeft].enabled); /* Quick load (asks first) */
    r.up(FGP_BTN_START);
    r.tick();
    r.click(FGP_BTN_EAST);
    CHECK(!wh::is_open(*r.ctx));
}

TEST_CASE("wheel: with no focus the action wheel is on the player") {
    WheelRig r;
    r.down(FGP_BTN_SOUTH);
    r.run(320);
    REQUIRE(wh::is_open(*r.ctx));
    wh::View v = wh::view(*r.ctx);
    CHECK(v.target == kPlayer);
    CHECK(v.name == "Chosen One");
    CHECK(v.slots[kUpLeft].enabled); /* Rotate */
    CHECK(!v.slots[kUp].enabled);
    r.stick(true, -0.7f, -0.7f);
    r.run(50);
    r.up(FGP_BTN_SOUTH);
    r.tick();
    r.safe();
    REQUIRE(r.performs_of(FGP_CMD_RADIAL_PICK) == 1);
    CHECK(r.fh.performs.back().cmd.target == kPlayer);
    CHECK(r.fh.performs.back().cmd.arg == kVerbRotate);
}

TEST_CASE("wheel: toggle mode keeps it open after the hold; A picks") {
    WheelRig r;
    REQUIRE(fgp_tunable_set(r.ctx, "hold.radial_mode", 1) == FGP_OK); /* toggle */
    r.focus_door();
    r.down(FGP_BTN_RSHOULDER);
    r.run(400);
    r.up(FGP_BTN_RSHOULDER);
    r.tick();
    REQUIRE(wh::is_open(*r.ctx));
    CHECK(!wh::view(*r.ctx).held);
    r.stick(true, 0, 1.0f); /* either stick: down = Use skill on */
    r.run(50);
    CHECK(wh::view(*r.ctx).highlight == kDown);
    r.click(FGP_BTN_SOUTH);
    r.safe();
    REQUIRE(r.performs_of(FGP_CMD_RADIAL_PICK) == 1);
    CHECK(r.fh.performs.back().cmd.arg == kVerbSkill);
}

TEST_CASE("wheel: wheel.action_stay_open keeps the action wheel after a centred release") {
    WheelRig r;
    REQUIRE(fgp_tunable_set(r.ctx, "wheel.action_stay_open", 1) == FGP_OK);
    r.focus_door();
    r.down(FGP_BTN_SOUTH);
    r.run(320);
    r.up(FGP_BTN_SOUTH);
    r.tick();
    REQUIRE(wh::is_open(*r.ctx));
    r.stick(false, 1.0f, 0);
    r.run(50);
    r.click(FGP_BTN_SOUTH);
    r.safe();
    REQUIRE(r.performs_of(FGP_CMD_RADIAL_PICK) == 1);
    CHECK(r.fh.performs.back().cmd.arg == kVerbItem);
}

TEST_CASE("wheel: hysteresis keeps the wedge near its edge; a map change closes it") {
    WheelRig r;
    r.focus_door();
    r.down(FGP_BTN_RSHOULDER);
    r.run(400);
    r.stick(false, 0, -1.0f);
    r.run(30);
    CHECK(wh::view(*r.ctx).highlight == kUp);
    /* 27 degrees right of up: past the 22.5 edge, inside the 10 degree hysteresis */
    r.stick(false, 0.454f, -0.891f);
    r.run(30);
    CHECK(wh::view(*r.ctx).highlight == kUp);
    REQUIRE(fgp_tunable_set(r.ctx, "wheel.hysteresis_deg", 0) == FGP_OK);
    r.run(30);
    CHECK(wh::view(*r.ctx).highlight == kUpRight);
    r.fh.state.map_generation = 2;
    r.tick();
    r.tick();
    CHECK(!wh::is_open(*r.ctx));
    r.stick(false, 0, 0);
    r.up(FGP_BTN_RSHOULDER);
    r.tick();
    r.safe();
    CHECK(r.fh.performs.empty());
}

TEST_CASE("wheel: draws eight wedges with the host icon while open, nothing when closed") {
    WheelRig r;
    r.focus_door();
    auto images_of = [&](int id) {
        int n = 0;
        for (int i = 0; i < r.ctx->draw_list.cmd_count; ++i)
            n += r.ctx->draw_list.cmds[i].op == FGP_DRAW_IMAGE &&
                 r.ctx->draw_list.cmds[i].image_id == id;
        return n;
    };
    auto boxes = [&]() {
        int n = 0;
        for (int i = 0; i < r.ctx->draw_list.cmd_count; ++i)
            n += r.ctx->draw_list.cmds[i].op == FGP_DRAW_RECT_FILL;
        return n;
    };
    int before = boxes();
    r.down(FGP_BTN_SOUTH);
    r.run(320);
    CHECK(images_of(0x574800) == 1); /* the door's Use icon, the first cached */
    CHECK(boxes() >= before + 9);    /* eight wedges and the centre */
    CHECK(r.fh.live_buffers == 0);
    r.up(FGP_BTN_SOUTH);
    r.tick();
    CHECK(images_of(0x574800) == 0);
}

namespace {

bool apart(const fgp_rect &a, const fgp_rect &b) {
    return a.x + a.w <= b.x || b.x + b.w <= a.x || a.y + a.h <= b.y || b.y + b.h <= a.y;
}

/* Every icon and label rect of every present slot, plus the centre box. */
void check_disjoint(const wh::Layout &L) {
    std::vector<fgp_rect> rects;
    for (const wh::SlotRects &r : L.slots) {
        if (!r.present)
            continue;
        CHECK(r.icon.w > 0);
        CHECK(r.icon.h > 0);
        CHECK(apart(r.icon, r.label));
        rects.push_back(r.cell);
    }
    for (size_t i = 0; i < rects.size(); ++i) {
        CHECK(apart(rects[i], L.centre));
        for (size_t j = i + 1; j < rects.size(); ++j)
            CHECK(apart(rects[i], rects[j]));
    }
    /* the icon and label rects lie inside their own cell, so cells apart = all parts apart */
    for (const wh::SlotRects &r : L.slots) {
        if (!r.present)
            continue;
        CHECK(r.icon.x >= r.cell.x);
        CHECK(r.icon.x + r.icon.w <= r.cell.x + r.cell.w);
        CHECK(r.label.x >= r.cell.x);
        CHECK(r.label.x + r.label.w <= r.cell.x + r.cell.w);
        CHECK(r.label.y + r.label.h <= r.cell.y + r.cell.h);
    }
}

} // namespace

TEST_CASE("wheel: wedge icons and labels never overlap, for every set of 2 to 8 slots") {
    /* sizes like the fo2 action menu: 40x40 icons on some wedges, words up to "Use skill on" */
    const int label_w[wh::kSlots] = {18, 26, 62, 68, 22, 0, 38, 50};
    const int icon_w[wh::kSlots] = {40, 0, 40, 40, 40, 0, 0, 40};
    int layouts = 0;
    for (int base : {48, 72, 160}) {
        for (unsigned mask = 0; mask < (1u << wh::kSlots); ++mask) {
            int n = 0;
            wh::CellSize cells[wh::kSlots];
            for (int i = 0; i < wh::kSlots; ++i) {
                if (!(mask & (1u << i)))
                    continue;
                ++n;
                cells[i].present = true;
                cells[i].iw = cells[i].ih = icon_w[i];
                cells[i].lw = label_w[i] ? label_w[i] : 30;
                cells[i].lh = 10;
            }
            if (n < 2)
                continue;
            for (int centre : {0, 60}) {
                const wh::Layout L = wh::layout(cells, base, centre, centre / 2);
                CHECK(L.radius >= base);
                check_disjoint(L);
                ++layouts;
            }
        }
    }
    CHECK(layouts == 3 * 247 * 2);
    /* two opposite narrow wedges fit at the base radius: it only grows when it must */
    wh::CellSize two[wh::kSlots];
    two[0] = {true, 0, 0, 20, 10};
    two[4] = {true, 0, 0, 20, 10};
    CHECK(wh::layout(two, 72, 0, 0).radius == 72);
}

TEST_CASE("wheel: the drawn wheel keeps every wedge apart and boxes the ones without an icon") {
    WheelRig r;
    r.focus_door();
    r.down(FGP_BTN_SOUTH);
    r.run(320);
    REQUIRE(wh::is_open(*r.ctx));
    const wh::Layout L = wh::last_layout(*r.ctx);
    int present = 0;
    for (const wh::SlotRects &s : L.slots)
        present += s.present;
    CHECK(present == 7); /* the door's object wheel: every labelled verb, "extra" has none */
    CHECK(L.radius >= 72);
    check_disjoint(L);
    r.up(FGP_BTN_SOUTH);
    r.tick();
    CHECK(wh::last_layout(*r.ctx).radius == 0);
}

TEST_CASE("wheel: the Approach wedge picks the host's approach verb") {
    constexpr int kDownRight = 3;
    WheelRig r;
    fgp_test::FakeObject ant;
    ant.obj.handle = 8;
    ant.obj.kind = FGP_OBJ_CRITTER;
    ant.obj.flags = FGP_OF_ON_SCREEN | FGP_OF_HOSTILE | FGP_OF_IN_LOS | FGP_OF_HAS_DEFAULT_ACTION;
    ant.obj.hot_x = 250;
    ant.obj.hot_y = 200;
    ant.obj.sprite_rect = {240, 170, 20, 40};
    ant.obj.hex_distance = 4;
    std::snprintf(ant.obj.name, sizeof ant.obj.name, "Ant");
    ant.actions.push_back(item(FGP_RADIAL_LOOK, "Look", kVerbLook));
    ant.actions.push_back(item(FGP_RADIAL_APPROACH, "Approach", 101));
    r.fh.objects.push_back(ant);
    r.tick();

    /* without the verb (the door): dimmed with the data's reason, nothing performed */
    r.focus_door();
    r.down(FGP_BTN_SOUTH);
    r.run(320);
    r.stick(true, 0.7f, 0.7f);
    r.run(50);
    CHECK(wh::view(*r.ctx).highlight == kDownRight);
    CHECK(!wh::view(*r.ctx).slots[kDownRight].enabled);
    CHECK(wh::view(*r.ctx).slots[kDownRight].label == "Approach");
    CHECK(wh::view(*r.ctx).slots[kDownRight].reason ==
          "Only in combat, to a critter you are not next to");
    r.up(FGP_BTN_SOUTH);
    r.stick(true, 0, 0);
    r.tick();
    r.safe();
    CHECK(r.fh.performs.empty());
    CHECK(r.has_event_text("\"result\":\"dimmed\""));

    /* with it */
    r.run(100);
    wf::choose(*r.ctx, 8, wf::Source::Step);
    r.tick();
    r.down(FGP_BTN_SOUTH);
    r.run(320);
    r.stick(true, 0.7f, 0.7f);
    r.run(50);
    REQUIRE(wh::is_open(*r.ctx));
    CHECK(wh::view(*r.ctx).target == 8);
    CHECK(wh::view(*r.ctx).highlight == kDownRight);
    CHECK(wh::view(*r.ctx).slots[kDownRight].enabled);
    CHECK(wh::view(*r.ctx).slots[kDownRight].reason.empty());
    r.up(FGP_BTN_SOUTH);
    r.tick();
    r.safe();
    REQUIRE(r.performs_of(FGP_CMD_RADIAL_PICK) == 1);
    CHECK(r.fh.performs.back().cmd.target == 8);
    CHECK(r.fh.performs.back().cmd.arg == 101);
}
