/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Use-on targeting (U01): the legal sets, first selection, and the targeting.use context through
 * the full pipeline (FakeHost + pad): stepping and browsing over the legal set only, Self first,
 * A as one engine-mode click on the target's hot point, B as the host's cancel_use. */

#include "doctest.h"

#include "bind_rig.h"
#include "core/ctx_internal.h"
#include "input/bindings.h"
#include "overlay/hud.h"
#include "world/candidates.h"
#include "world/cycle.h"
#include "world/focus.h"
#include "world/geometry.h"
#include "world/use.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace w = fgp::world;
namespace use = fgp::world::use;
namespace wf = fgp::world::focus;

namespace {

constexpr uint32_t kAct = FGP_OF_HAS_DEFAULT_ACTION;
constexpr int kOx = 320, kOy = 200;
constexpr fgp_handle kSelf = 50;

fgp_object thing(fgp_handle h, double deg, double px, int hex, const char *name, uint32_t kind,
                 uint32_t flags = kAct) {
    fgp_object o;
    std::memset(&o, 0, sizeof o);
    o.handle = h;
    o.kind = kind;
    o.flags = flags | FGP_OF_ON_SCREEN;
    o.hex_distance = hex;
    const double r = w::deg_to_rad(deg);
    o.hot_x = int(std::lround(kOx + px * std::sin(r)));
    o.hot_y = int(std::lround(kOy - px * std::cos(r)));
    o.tile = int32_t(h) + 1000;
    o.sprite_rect = {o.hot_x - 8, o.hot_y - 20, 16, 24};
    std::snprintf(o.name, sizeof o.name, "%s", name);
    return o;
}

fgp_object self_obj() {
    fgp_object o = thing(kSelf, 0, 0, 0, "Narg", FGP_OBJ_PLAYER, 0);
    o.hot_y = kOy - 10; /* a body pixel above the hot point */
    return o;
}

std::vector<std::string> names(const std::vector<fgp_object> &set) {
    std::vector<std::string> out;
    for (const fgp_object &o : set)
        out.push_back(o.name);
    return out;
}

/* A scene with one of everything. */
std::vector<fgp_object> scene() {
    return {
        self_obj(),
        thing(1, 90, 80, 3, "Door", FGP_OBJ_DOOR, kAct | FGP_OF_LOCKED),
        thing(2, 180, 60, 2, "Locker", FGP_OBJ_CONTAINER, kAct | FGP_OF_HAS_LOOT),
        thing(3, 270, 100, 4, "Villager", FGP_OBJ_CRITTER, kAct | FGP_OF_CAN_TALK),
        thing(4, 45, 150, 6, "Corpse", FGP_OBJ_CRITTER, kAct | FGP_OF_DEAD),
        thing(5, 0, 120, 5, "Console", FGP_OBJ_SCENERY_USABLE),
        thing(6, 135, 40, 1, "Rock", FGP_OBJ_ITEM),
        thing(7, 225, 130, 5, "Well", FGP_OBJ_SCENERY_USABLE, FGP_OF_SCRIPTED),
        thing(8, 315, 200, 8, "Exit Grid", FGP_OBJ_EXIT_GRID),
    };
}

std::vector<std::string> legal_names(use::Mode m) {
    const std::vector<fgp_object> s = scene();
    return names(use::build(s.data(), int(s.size()), m));
}

using V = std::vector<std::string>;

/* ---- full-pipeline rig: the hex map with the engine's use cursor ---- */

struct URig : bindtest::Rig {
    std::vector<fgp_pointer> polls;

    explicit URig(const char *mode) {
        fh.actions["cancel_use"] = 200;
        fh.state.screen_w = 640;
        fh.state.screen_h = 480;
        fh.state.player_tile = 5000;
        fh.state.player_x = kOx;
        fh.state.player_y = kOy;
        fh.state.map_generation = 1;
        fh.tiles[5000] = {kOx, kOy, true, true, FGP_HANDLE_NONE};
        if (mode)
            fh.text_queries["use.mode"] = mode;
        for (const fgp_object &o : scene())
            add(o);
    }
    void add(const fgp_object &o) {
        fgp_test::FakeObject f;
        f.obj = o;
        std::snprintf(f.target.verb, sizeof f.target.verb, "Open");
        fh.objects.push_back(f);
    }
    void use_cursor(bool on) { fh.state.cursor_mode = on ? FGP_CURSOR_USE : FGP_CURSOR_MOVE; }
    void tick(uint64_t step = 16) {
        bindtest::Rig::tick(step);
        fgp_pointer p;
        std::memset(&p, 0, sizeof p);
        p.struct_size = sizeof p;
        fgp_get_pointer(ctx, &p);
        polls.push_back(p);
    }
    void run(uint64_t ms) {
        for (uint64_t t = 0; t < ms; t += 16)
            tick();
    }
    void press(int b) {
        down(b);
        tick();
        up(b);
        tick();
    }
    std::string focus_name() {
        const fgp_handle h = wf::info(*ctx).handle;
        for (const fgp_object &o : use::targets(*ctx))
            if (o.handle == h)
                return o.name;
        for (const fgp_test::FakeObject &f : fh.objects)
            if (f.obj.handle == h)
                return f.obj.name;
        return "";
    }
    /* left-button presses the engine saw (a down after an up) */
    int clicks() const {
        int n = 0;
        uint32_t prev = 0;
        for (const fgp_pointer &p : polls) {
            n += (p.buttons & 1u) && !(prev & 1u);
            prev = p.buttons;
        }
        return n;
    }
    /* run the safe point; the use commands the host performed */
    std::vector<fgp_command> uses() {
        fh.performs.clear();
        fgp_safe_point(ctx, FGP_PHASE_WORLD);
        std::vector<fgp_command> out;
        for (const fgp_test::PerformRecord &p : fh.performs)
            if (p.cmd.type == FGP_CMD_USE_SKILL_ON || p.cmd.type == FGP_CMD_USE_ITEM_ON)
                out.push_back(p.cmd);
        return out;
    }
    std::string state() {
        char *json = nullptr;
        REQUIRE(fgp_debug_state_json(ctx, &json) == FGP_OK);
        std::string s(json);
        fgp_free(json);
        return s;
    }
};

} // namespace

/* ---------------------------------------------------------------- legal sets (pure) */

TEST_CASE("use: legal sets follow the UX 4.5 table, Self first where listed") {
    CHECK(legal_names(use::Mode::FirstAid) == V{"Self", "Villager"});
    CHECK(legal_names(use::Mode::Doctor) == V{"Self", "Villager"});
    CHECK(legal_names(use::Mode::Lockpick) == V{"Locker", "Door"});
    /* steal: critters first, then containers */
    CHECK(legal_names(use::Mode::Steal) == V{"Villager", "Locker"});
    CHECK(legal_names(use::Mode::Traps) == V{"Rock", "Locker", "Door", "Console", "Well"});
    CHECK(legal_names(use::Mode::Science) == V{"Villager", "Console"});
    CHECK(legal_names(use::Mode::Repair) == V{"Villager", "Console"});
    /* any item: Self, then every candidate but the exit grid, scripted scenery included */
    CHECK(legal_names(use::Mode::Item) ==
          V{"Self", "Rock", "Locker", "Door", "Villager", "Console", "Well", "Corpse"});
}

TEST_CASE("use: mode names, labels and unknown modes") {
    CHECK(use::mode_from_name("lockpick") == use::Mode::Lockpick);
    CHECK(use::mode_from_name("first_aid") == use::Mode::FirstAid);
    CHECK(use::mode_from_name("bogus") == use::Mode::Item);
    CHECK(use::mode_from_name(nullptr) == use::Mode::Item);
    CHECK(std::string(use::mode_name(use::Mode::Repair)) == "repair");
    CHECK(std::string(use::default_label(use::Mode::FirstAid)) == "First Aid");
    CHECK(std::string(use::default_label(use::Mode::Item)) == "Use");
    CHECK(use::self_first(use::Mode::Item));
    CHECK_FALSE(use::self_first(use::Mode::Lockpick));
}

TEST_CASE("use: off-screen things and a second player entry are dropped") {
    std::vector<fgp_object> s = scene();
    s[1].flags &= ~FGP_OF_ON_SCREEN; /* the door */
    s.push_back(self_obj());
    const std::vector<fgp_object> set = use::build(s.data(), int(s.size()), use::Mode::Lockpick);
    CHECK(names(set) == V{"Locker"});
    const std::vector<fgp_object> item = use::build(s.data(), int(s.size()), use::Mode::Item);
    int selves = 0;
    for (const fgp_object &o : item)
        selves += o.kind == FGP_OBJ_PLAYER;
    CHECK(selves == 1);
}

TEST_CASE("use: first selection is the legal focus, else Self, else the nearest") {
    const std::vector<fgp_object> s = scene();
    const std::vector<fgp_object> aid = use::build(s.data(), int(s.size()), use::Mode::FirstAid);
    CHECK(use::first_selection(aid, 3) == 3);     /* the villager was focused */
    CHECK(use::first_selection(aid, 1) == kSelf); /* a door is not legal: Self */
    CHECK(use::first_selection(aid, FGP_HANDLE_NONE) == kSelf);
    const std::vector<fgp_object> lp = use::build(s.data(), int(s.size()), use::Mode::Lockpick);
    CHECK(use::first_selection(lp, 3) == 2); /* no Self: the nearest (Locker, 2 hexes) */
    CHECK(use::first_selection({}, 3) == FGP_HANDLE_NONE);
}

/* ---------------------------------------------------------------- the context (pipeline) */

TEST_CASE("targeting.use: First Aid starts on Self, steps over legal targets only, A clicks Self") {
    URig r("first_aid");
    r.tick();
    r.tick();
    REQUIRE(r.top() == "world.walk");
    r.use_cursor(true);
    r.tick();
    r.tick();
    REQUIRE(r.top() == "targeting.use");
    CHECK(use::active(*r.ctx));
    CHECK(wf::info(*r.ctx).handle == kSelf);
    CHECK(wf::info(*r.ctx).source == wf::Source::Use);
    CHECK(r.focus_name() == "Self");
    /* the native outline is on Self: the player is outlined like any target */
    CHECK(fgp::world::highlight_of(*r.ctx, kSelf) == FGP_HL_FOCUS);

    /* stepping: Self -> Villager -> Self (the door, locker, corpse are not legal) */
    r.press(FGP_BTN_DPAD_RIGHT);
    CHECK(r.focus_name() == "Villager");
    r.press(FGP_BTN_DPAD_RIGHT);
    CHECK(r.focus_name() == "Self");
    r.press(FGP_BTN_DPAD_LEFT);
    CHECK(r.focus_name() == "Villager");
    r.press(FGP_BTN_DPAD_LEFT);
    CHECK(r.focus_name() == "Self");

    /* the badge names the skill and the confirm button */
    r.run(50);
    CHECK(fgp::overlay::hud::world_badge(*r.ctx).find("First Aid") != std::string::npos);

    /* A: one FGP_CMD_USE_SKILL_ON on Self, arg -1 (the engine's pending skill), no click */
    r.uses();
    r.polls.clear();
    r.press(FGP_BTN_SOUTH);
    r.run(150);
    const std::vector<fgp_command> c = r.uses();
    REQUIRE(c.size() == 1);
    CHECK(c[0].type == FGP_CMD_USE_SKILL_ON);
    CHECK(c[0].target == kSelf);
    CHECK(c[0].arg == -1);
    CHECK((c[0].phases & FGP_PHASE_COMBAT_TURN) != 0);
    CHECK(r.clicks() == 0);
    const std::string s = r.state();
    CHECK(s.find("\"confirms\":1") != std::string::npos);
    CHECK(s.find("\"set\":\"use\"") != std::string::npos);

    /* the engine leaves its use mode: back to exploration, Self is no focus there */
    r.use_cursor(false);
    r.tick();
    r.tick();
    CHECK(r.top() == "world.walk");
    CHECK_FALSE(use::active(*r.ctx));
    CHECK(wf::info(*r.ctx).handle != kSelf);
}

TEST_CASE("targeting.use: Lockpick keeps a focused door and A clicks the door") {
    URig r("lockpick");
    r.tick();
    r.tick();
    /* focus the door in exploration first (stepping: Rock 1, Locker 2, Door 3) */
    while (r.focus_name() != "Door") {
        r.press(FGP_BTN_DPAD_RIGHT);
        REQUIRE(r.t_ms < 5000);
    }
    r.use_cursor(true);
    r.tick();
    r.tick();
    REQUIRE(r.top() == "targeting.use");
    CHECK(r.focus_name() == "Door"); /* the exploration focus was legal */
    /* stepping: the set is the locker and the door only */
    r.press(FGP_BTN_DPAD_RIGHT);
    CHECK(r.focus_name() == "Locker");
    r.press(FGP_BTN_DPAD_RIGHT);
    CHECK(r.focus_name() == "Door");
    r.press(FGP_BTN_SOUTH);
    r.run(150);
    const std::vector<fgp_command> c = r.uses();
    REQUIRE(c.size() == 1);
    CHECK(c[0].type == FGP_CMD_USE_SKILL_ON);
    CHECK(c[0].target == 1);
}

TEST_CASE("world focus: cycle.empty_loot is ignored in targeting.use") {
    URig r("lockpick");
    r.add(thing(9, 300, 70, 2, "Empty box", FGP_OBJ_CONTAINER));      /* no FGP_OF_HAS_LOOT */
    REQUIRE(fgp_tunable_set(r.ctx, "cycle.empty_loot", 2) == FGP_OK); /* skip */
    r.tick();
    r.tick();
    /* exploration: skip leaves the box out of stepping */
    {
        const std::vector<fgp_handle> st = wf::step_set(*r.ctx, fgp::world::cyc::Filter::All);
        CHECK(std::find(st.begin(), st.end(), fgp_handle(9)) == st.end());
        CHECK(std::find(st.begin(), st.end(), fgp_handle(2)) != st.end());
    }
    r.use_cursor(true);
    r.tick();
    r.tick();
    REQUIRE(r.top() == "targeting.use");
    /* use set: the locker, the door and the empty box, all in the round */
    const std::vector<fgp_handle> st = wf::step_set(*r.ctx, fgp::world::cyc::Filter::All);
    CHECK(std::find(st.begin(), st.end(), fgp_handle(9)) != st.end());
    std::vector<std::string> seen;
    for (int i = 0; i < 3; ++i) {
        r.press(FGP_BTN_DPAD_RIGHT);
        seen.push_back(r.focus_name());
    }
    CHECK(std::find(seen.begin(), seen.end(), "Empty box") != seen.end());
    CHECK(std::find(seen.begin(), seen.end(), "Locker") != seen.end());
    CHECK(std::find(seen.begin(), seen.end(), "Door") != seen.end());
}

TEST_CASE("targeting.use: an item may go on scripted scenery, reached by browsing") {
    URig r("item");
    r.tick();
    r.use_cursor(true);
    r.tick();
    r.tick();
    REQUIRE(r.top() == "targeting.use");
    /* the automatic exploration focus (the Rock, nearest) is a legal item target: kept */
    CHECK(r.focus_name() == "Rock");
    CHECK(wf::info(*r.ctx).source == wf::Source::Use);
    /* point the right stick at the Well (225 degrees), let it centre: the Well is chosen */
    float x = float(std::sin(w::deg_to_rad(225))), y = float(-std::cos(w::deg_to_rad(225)));
    r.pad.axes[FGP_AXIS_RX] = x;
    r.pad.axes[FGP_AXIS_RY] = y;
    r.run(100);
    CHECK(wf::info(*r.ctx).browsing);
    r.pad.axes[FGP_AXIS_RX] = 0;
    r.pad.axes[FGP_AXIS_RY] = 0;
    r.run(50);
    CHECK(r.focus_name() == "Well");
    CHECK(wf::info(*r.ctx).source == wf::Source::Browse);
    r.press(FGP_BTN_SOUTH);
    r.run(150);
    const std::vector<fgp_command> c = r.uses();
    REQUIRE(c.size() == 1);
    CHECK(c[0].type == FGP_CMD_USE_ITEM_ON); /* item mode */
    CHECK(c[0].target == 7);
    CHECK(c[0].arg == -1);
}

TEST_CASE("targeting.use: browsing never offers Self, stepping does") {
    URig r("first_aid");
    r.tick();
    r.use_cursor(true);
    r.tick();
    r.tick();
    REQUIRE(r.focus_name() == "Self");
    r.down(FGP_BTN_LSHOULDER);
    r.tick();
    /* point left, at the villager: the only pointable thing (Self is not on any page) */
    r.pad.axes[FGP_AXIS_RX] = -1.0f;
    r.run(100);
    CHECK(wf::info(*r.ctx).browse_highlight == 3);
    for (const fgp::world::sel::Page &pg : wf::browse_pages(*r.ctx))
        for (const fgp::world::sel::Slot &sl : pg)
            CHECK(sl.handle != kSelf);
    r.up(FGP_BTN_LSHOULDER);
    r.pad.axes[FGP_AXIS_RX] = 0;
    r.run(50);
    CHECK(r.focus_name() == "Villager");
    /* stepping still reaches Self */
    r.press(FGP_BTN_DPAD_RIGHT);
    CHECK(r.focus_name() == "Self");
}

TEST_CASE("targeting.use: B asks the host to cancel, A with nothing legal does nothing") {
    URig r("lockpick");
    /* no door or container on screen */
    r.fh.objects.erase(r.fh.objects.begin() + 1, r.fh.objects.begin() + 3);
    r.tick();
    r.use_cursor(true);
    r.tick();
    r.tick();
    REQUIRE(r.top() == "targeting.use");
    CHECK(wf::info(*r.ctx).handle == FGP_HANDLE_NONE);
    r.press(FGP_BTN_SOUTH);
    r.run(100);
    CHECK(r.uses().empty());
    CHECK(r.state().find("\"refused\":1") != std::string::npos);
    /* B: FGP_CMD_HOST_ACTION cancel_use at the next safe point */
    r.press(FGP_BTN_EAST);
    fgp_safe_point(r.ctx, FGP_PHASE_WORLD);
    bool cancelled = false;
    for (const fgp_test::PerformRecord &p : r.fh.performs)
        cancelled |= p.cmd.type == FGP_CMD_HOST_ACTION && p.cmd.arg == 200;
    CHECK(cancelled);
    CHECK(r.state().find("\"cancels\":1") != std::string::npos);
}

TEST_CASE("targeting.use: without use.mode the item rules apply (Self first), use.label names it") {
    URig r(nullptr);
    r.tick();
    r.use_cursor(true);
    r.tick();
    r.tick();
    REQUIRE(r.top() == "targeting.use");
    REQUIRE(!use::targets(*r.ctx).empty());
    CHECK(std::string(use::targets(*r.ctx)[0].name) == "Self");
    CHECK(use::verb(*r.ctx) == "Use");
    r.fh.text_queries["use.label"] = "Stimpak";
    r.use_cursor(false);
    r.tick();
    r.use_cursor(true);
    r.tick();
    r.tick();
    CHECK(use::verb(*r.ctx) == "Stimpak");
}
