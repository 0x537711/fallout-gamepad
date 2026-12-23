/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Combat targeting (X01): first selection of a turn (last target, else the nearest hostile in
 * line of sight), RT attack and hold-RT aimed on the focus, the non-hostile confirm flag, the
 * retarget guard, hold Y end turn / end combat, the action wheel on the target (never the
 * destination hex), tap A on a hostile, the "Others" step, the panel and the Ground
 * pseudo-candidate gated by combat.tile_attack_legal. FakeHost (HexWorld) in combat. */

#include "doctest.h"

#include "cJSON.h"

#include "bind_rig.h"
#include "core/ctx_internal.h"
#include "fake_host/hex_world.h"
#include "fallout_gamepad/fallout_gamepad.h"
#include "widgets/wheel.h"
#include "world/candidates.h"
#include "world/combat.h"
#include "world/dest.h"
#include "world/focus.h"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

using fgp_test::HexWorld;
namespace cb = fgp::world::combat;
namespace wf = fgp::world::focus;

namespace {

fgp_object obj(fgp_handle h, uint32_t kind, uint32_t flags, int dist, const char *name) {
    fgp_object o;
    std::memset(&o, 0, sizeof o);
    o.handle = h;
    o.kind = kind;
    o.flags = flags | FGP_OF_ON_SCREEN;
    o.hex_distance = dist;
    o.hot_x = 200 + 20 * int(h);
    o.hot_y = 200;
    o.sprite_rect = {o.hot_x - 10, 170, 20, 40};
    o.tile = 100 + int(h);
    std::snprintf(o.name, sizeof o.name, "%s", name);
    return o;
}

struct CombatRig {
    HexWorld w{40, 40};
    fgp_ctx *ctx = nullptr;
    fgp_device_state pad{};
    uint64_t t_ms = 0;
    std::vector<std::string> events;
    uint64_t combat_bit = 0, turn_bit = 0;
    int32_t phase = FGP_PHASE_COMBAT_TURN; /* the safe point the rig runs */

    explicit CombatRig(const std::vector<std::string> &docs = {}) {
        w.place(w.tile(20, 20));
        w.combat_ap = true;
        w.state.ap = 10;
        w.state.ap_max = 10;
        const char *acts[] = {"swap_hands",    "attack_mode",    "sneak",   "reload",
                              "combat_button", "inventory",      "options", "end_turn",
                              "end_combat",    "use_active_item"};
        int id = 100;
        for (const char *a : acts)
            w.actions[a] = id++;
        /* a hostile rat (in line of sight), a farther hostile out of sight, a neutral, a door */
        add(obj(1, FGP_OBJ_CRITTER, FGP_OF_HOSTILE | FGP_OF_IN_LOS, 3, "Rat"), 75, 4);
        add(obj(2, FGP_OBJ_CRITTER, FGP_OF_HOSTILE, 2, "Hidden rat"), 40, 4, true);
        add(obj(3, FGP_OBJ_CRITTER, FGP_OF_NEUTRAL | FGP_OF_IN_LOS, 1, "Villager"), 90, 4);
        add(obj(4, FGP_OBJ_DOOR, FGP_OF_HAS_DEFAULT_ACTION, 4, "Door"), -1, -1);
        fgp_host h = w.host();
        fgp_init init;
        fgp_init_defaults(&init);
        init.profile = "fo2";
        ctx = fgp_create(&h, &init);
        REQUIRE(ctx);
        int bit = 0;
        for (const std::string &n : bindtest::condition_names()) {
            REQUIRE(fgp_register_condition(ctx, n.c_str(), uint64_t(1) << bit) == FGP_OK);
            if (n == "combat")
                combat_bit = uint64_t(1) << bit;
            if (n == "player_turn")
                turn_bit = uint64_t(1) << bit;
            ++bit;
        }
        for (size_t i = 0; i < docs.size(); ++i)
            REQUIRE(fgp_load_data(ctx, docs[i].data(), docs[i].size(),
                                  ("test-doc-" + std::to_string(i)).c_str()) == FGP_OK);
        fgp_set_event_sink(
            ctx, [](void *u, const char *j) { static_cast<CombatRig *>(u)->events.push_back(j); },
            this);
        pad.struct_size = sizeof pad;
        pad.connected = 1;
        w.state.conditions = 0;
        run(100);
    }
    ~CombatRig() { fgp_destroy(ctx); }

    void add(const fgp_object &o, int hit, int ap, bool blocked = false) {
        fgp_test::FakeObject f;
        f.obj = o;
        std::snprintf(f.target.name, sizeof f.target.name, "%s", o.name);
        f.target.hit_chance = hit;
        f.target.ap_cost = ap;
        f.target.in_range = 1;
        f.target.blocked = blocked ? 1 : 0;
        fgp_radial_item look;
        std::memset(&look, 0, sizeof look);
        look.slot = FGP_RADIAL_LOOK;
        std::snprintf(look.label, sizeof look.label, "Look");
        look.icon = -1;
        look.enabled = 1;
        f.actions.push_back(look);
        w.objects.push_back(f);
    }
    void remove(fgp_handle h) {
        for (size_t i = 0; i < w.objects.size(); ++i)
            if (w.objects[i].obj.handle == h) {
                w.objects.erase(w.objects.begin() + std::ptrdiff_t(i));
                return;
            }
    }
    void set_turn(bool combat, bool mine) {
        w.state.conditions = (combat ? combat_bit : 0) | (combat && mine ? turn_bit : 0);
    }
    void tick(uint64_t step = 16) {
        t_ms += step;
        w.now_ms = double(t_ms);
        fgp_feed_device(ctx, 0, &pad);
        fgp_tick(ctx, t_ms * 1000);
        fgp_safe_point(ctx, phase);
        w.advance(double(step));
    }
    void run(uint64_t ms) {
        const uint64_t end = t_ms + ms;
        while (t_ms < end)
            tick(end - t_ms < 16 ? end - t_ms : 16);
    }
    void hold(int button, uint64_t ms) {
        pad.buttons |= 1u << button;
        run(ms);
        pad.buttons &= ~(1u << button);
        run(64);
    }
    void tap(int button) { hold(button, 48); }
    void rt(uint64_t ms) {
        pad.axes[FGP_AXIS_RT] = 1;
        run(ms);
        pad.axes[FGP_AXIS_RT] = 0;
        run(64);
    }
    void set(const char *key, double v) { REQUIRE(fgp_tunable_set(ctx, key, v) == FGP_OK); }
    fgp_handle focus() { return wf::info(*ctx).handle; }
    std::vector<fgp_command> cmds(int32_t type) const {
        std::vector<fgp_command> v;
        for (const auto &p : w.performs)
            if (p.cmd.type == type)
                v.push_back(p.cmd);
        return v;
    }
    int count(const char *needle) const {
        int n = 0;
        for (const std::string &e : events)
            n += e.find(needle) != std::string::npos;
        return n;
    }
    void start_turn() {
        set_turn(true, true);
        run(150);
    }
    std::string json() {
        char *j = nullptr;
        REQUIRE(fgp_debug_state_json(ctx, &j) == FGP_OK);
        REQUIRE(j);
        const std::string s(j);
        fgp_free(j);
        return s;
    }
    fgp_test::FakeObject &fobj(fgp_handle h) {
        for (fgp_test::FakeObject &f : w.objects)
            if (f.obj.handle == h)
                return f;
        FAIL("no object");
        return w.objects.front();
    }
    /* the rat (handle 1, tile 101) out of reach of a melee mode: 3 hexes, 3 AP */
    void rat_out_of_reach(int ap_have = 9) {
        fgp_test::FakeObject &f = fobj(1);
        f.target.in_range = 0;
        f.target.hit_chance = -1;
        f.target.ap_cost = 3;
        f.target.ap_have = ap_have;
        const int32_t tile = f.obj.tile;
        w.int_queries_arg[{"combat.approach.steps", tile}] = 3;
        w.int_queries_arg[{"combat.approach.ap", tile}] = 3;
        w.int_queries_arg[{"combat.approach.landing_steps", tile}] = 3;
        w.int_queries["combat.melee_mode"] = 1;
    }
    void give_approach(fgp_handle h) {
        fgp_radial_item ap;
        std::memset(&ap, 0, sizeof ap);
        ap.slot = FGP_RADIAL_APPROACH;
        std::snprintf(ap.label, sizeof ap.label, "Approach");
        ap.icon = -1;
        ap.command = 101;
        ap.enabled = 1;
        fobj(h).actions.push_back(ap);
    }
};

/* a test layer binding combat.approach (unbound by default) to LB in combat.turn */
const char kApproachOnLb[] =
    R"({"bindings":{"contexts":{"combat.turn":{"inputs":{"lb":"combat.approach"}}}}})";

} // namespace

TEST_CASE("combat: first_target prefers the last target, then hostiles in line of sight") {
    std::vector<fgp_object> set = {
        obj(1, FGP_OBJ_CRITTER, FGP_OF_HOSTILE | FGP_OF_IN_LOS, 5, "A"),
        obj(2, FGP_OBJ_CRITTER, FGP_OF_HOSTILE, 2, "B"),
        obj(3, FGP_OBJ_CRITTER, FGP_OF_NEUTRAL | FGP_OF_IN_LOS, 1, "C"),
        obj(5, FGP_OBJ_CRITTER, FGP_OF_HOSTILE | FGP_OF_IN_LOS, 4, "D"),
    };
    CHECK(cb::first_target(set, 3) == 3);  /* the last target, even a neutral */
    CHECK(cb::first_target(set, 99) == 5); /* gone: the nearest hostile in sight */
    CHECK(cb::first_target(set, FGP_HANDLE_NONE) == 5);
    set[0].flags &= ~FGP_OF_IN_LOS;
    set[3].flags &= ~FGP_OF_IN_LOS;
    CHECK(cb::first_target(set, FGP_HANDLE_NONE) == 2); /* none in sight: the nearest hostile */
    set.erase(set.begin(), set.begin() + 2);
    set.pop_back();
    CHECK(cb::first_target(set, FGP_HANDLE_NONE) == FGP_HANDLE_NONE); /* no hostile: none */
}

TEST_CASE("combat: panel text") {
    fgp_target_info ti;
    std::memset(&ti, 0, sizeof ti);
    ti.hit_chance = 75;
    ti.ap_cost = 4;
    ti.in_range = 1;
    CHECK(cb::panel_text(ti) == "75%  4 AP");
    ti.blocked = 1;
    CHECK(cb::panel_text(ti) == "75%  4 AP  blocked");
    ti.blocked = 0;
    ti.in_range = 0;
    CHECK(cb::panel_text(ti) == "75%  4 AP  out of range");
    ti.hit_chance = -1;
    ti.ap_cost = -1;
    ti.in_range = 1;
    CHECK(cb::panel_text(ti).empty());
}

TEST_CASE("combat: the turn starts on the last target, else the nearest hostile in sight") {
    CombatRig r;
    r.start_turn();
    CHECK(r.focus() == 1); /* Rat: in sight; the hidden rat is nearer but not in sight */
    CHECK(r.w.highlights.back().handle == 1);

    /* someone else's turn, then ours again with a last target */
    r.set_turn(true, false);
    r.run(100);
    r.w.handle_queries["combat.last_target"] = 3;
    r.start_turn();
    CHECK(r.focus() == 3);

    /* a stepped choice survives into the next turn */
    r.tap(FGP_BTN_DPAD_RIGHT);
    const fgp_handle stepped = r.focus();
    CHECK(stepped != 3);
    r.set_turn(true, false);
    r.run(100);
    r.start_turn();
    CHECK(r.focus() == stepped);
}

TEST_CASE(
    "combat: a turn boundary the host reports re-picks the target with no tick between (B3)") {
    CombatRig r;
    r.start_turn();
    REQUIRE(r.focus() == 1);
    /* the engine never ticks the library during the other turns: only the notifications */
    r.w.handle_queries["combat.last_target"] = 3;
    fgp_notify(r.ctx, FGP_N_PLAYER_TURN_END, 0, nullptr);
    fgp_notify(r.ctx, FGP_N_PLAYER_TURN_BEGIN, 0, nullptr);
    r.run(150);
    CHECK(r.focus() == 3);

    /* without a notification the same ticks are one turn: no re-pick */
    r.w.handle_queries["combat.last_target"] = 1;
    r.run(150);
    CHECK(r.focus() == 3);
}

TEST_CASE("combat: RT attacks the focused target, hold RT aims") {
    CombatRig r;
    r.start_turn();
    REQUIRE(r.focus() == 1);
    r.rt(64);
    auto a = r.cmds(FGP_CMD_ATTACK);
    REQUIRE(a.size() == 1);
    CHECK(a[0].target == 1);
    CHECK(a[0].arg == 0);
    CHECK(a[0].arg2 == 0); /* hostile: no confirm */
    CHECK(a[0].phases == FGP_PHASE_COMBAT_TURN);

    r.rt(700); /* past hold.rt_ms */
    a = r.cmds(FGP_CMD_ATTACK);
    REQUIRE(a.size() == 2);
    CHECK(a[1].target == 1);
    CHECK(a[1].arg == 1);
    CHECK(r.count("\"what\":\"aimed\"") == 1);

    /* with the aimed hold off, RT fires on press */
    r.set("hold.aimed_shot_on_hold", 0);
    r.run(32);
    r.rt(700);
    a = r.cmds(FGP_CMD_ATTACK);
    REQUIRE(a.size() == 3);
    CHECK(a[2].arg == 0);
}

TEST_CASE("combat: RT on anything but a living critter does nothing") {
    CombatRig r;
    r.start_turn();
    /* the door */
    wf::choose(*r.ctx, 4, wf::Source::Step);
    r.run(32);
    REQUIRE(r.focus() == 4);
    r.rt(64);
    r.rt(700); /* aimed too */
    CHECK(r.cmds(FGP_CMD_ATTACK).empty());
    CHECK(r.cmds(FGP_CMD_HOST_ACTION).empty()); /* not the item button either */
    CHECK(r.count("\"why\":\"not_critter\"") == 2);
    /* back on the hostile rat: RT attacks */
    wf::choose(*r.ctx, 1, wf::Source::Step);
    r.run(32);
    REQUIRE(r.focus() == 1);
    r.rt(64);
    auto a = r.cmds(FGP_CMD_ATTACK);
    REQUIRE(a.size() == 1);
    CHECK(a[0].target == 1);
}

TEST_CASE("combat: a non-hostile target asks first; the setting turns the prompt off") {
    CombatRig r;
    r.w.handle_queries["combat.last_target"] = 3;
    r.start_turn();
    REQUIRE(r.focus() == 3);
    r.rt(64);
    auto a = r.cmds(FGP_CMD_ATTACK);
    REQUIRE(a.size() == 1);
    CHECK(a[0].target == 3);
    CHECK(a[0].arg2 == 1);
    r.set("combat.confirm_nonhostile", 0);
    r.rt(64);
    a = r.cmds(FGP_CMD_ATTACK);
    REQUIRE(a.size() == 2);
    CHECK(a[1].arg2 == 0);
}

TEST_CASE("combat: a target that died is not silently replaced") {
    CombatRig r;
    r.start_turn();
    REQUIRE(r.focus() == 1);
    for (fgp_test::FakeObject &f : r.w.objects)
        if (f.obj.handle == 1)
            f.obj.flags |= FGP_OF_DEAD; /* the rat died (a corpse stays) */
    r.pad.axes[FGP_AXIS_RT] = 1;
    r.run(32);
    r.pad.axes[FGP_AXIS_RT] = 0;
    r.run(32);
    CHECK(r.cmds(FGP_CMD_ATTACK).empty());
    const int drops = r.count("\"why\":\"retarget\"") + r.count("\"why\":\"gone\"");
    CHECK(drops >= 1);
    CHECK(r.focus() != FGP_HANDLE_NONE); /* the new selection is shown */
    r.run(400);                          /* past combat.retarget_guard_ms */
    r.rt(64);
    auto a = r.cmds(FGP_CMD_ATTACK);
    REQUIRE(a.size() == 1);
    CHECK(a[0].target == r.focus());
}

TEST_CASE("combat: with no hostile RT does nothing") {
    CombatRig r;
    r.remove(1);
    r.remove(2);
    r.start_turn();
    CHECK(r.focus() == FGP_HANDLE_NONE);
    r.rt(64);
    CHECK(r.cmds(FGP_CMD_ATTACK).empty());
    CHECK(r.count("\"module\":\"combat\",\"why\":\"nothing\"") == 1);
}

TEST_CASE("combat: hold Y ends the turn, or combat when the engine says it can end") {
    CombatRig r;
    r.start_turn();
    r.hold(FGP_BTN_NORTH, 600);
    auto h = r.cmds(FGP_CMD_HOST_ACTION);
    REQUIRE(h.size() == 1);
    CHECK(h[0].arg == r.w.actions["end_turn"]);
    r.w.int_queries["combat.can_end"] = 1;
    r.hold(FGP_BTN_NORTH, 600);
    h = r.cmds(FGP_CMD_HOST_ACTION);
    REQUIRE(h.size() == 2);
    CHECK(h[1].arg == r.w.actions["end_combat"]);
    /* released early: nothing */
    r.hold(FGP_BTN_NORTH, 150);
    CHECK(r.cmds(FGP_CMD_HOST_ACTION).size() == 2);
}

TEST_CASE("combat: tap A does nothing on a hostile; on a neutral it is the default action") {
    CombatRig r;
    r.start_turn();
    REQUIRE(r.focus() == 1);
    r.tap(FGP_BTN_SOUTH);
    CHECK(r.cmds(FGP_CMD_INTERACT).empty());
    wf::choose(*r.ctx, 4, wf::Source::Step);
    r.run(32);
    r.tap(FGP_BTN_SOUTH);
    CHECK(r.cmds(FGP_CMD_INTERACT).size() == 1);
}

TEST_CASE("combat: the action wheel opens on the target, not on the destination hex") {
    CombatRig r;
    r.start_turn();
    REQUIRE(r.focus() == 1);
    /* a destination two hexes east */
    r.pad.axes[FGP_AXIS_LX] = 1;
    r.run(48);
    r.pad.axes[FGP_AXIS_LX] = 0;
    r.run(48);
    REQUIRE(fgp::world::dest::info(*r.ctx).shown);
    r.pad.buttons |= 1u << FGP_BTN_RSHOULDER;
    r.run(400);
    REQUIRE(fgp::wheel::is_open(*r.ctx));
    CHECK(fgp::wheel::view(*r.ctx).target == 1);
    r.pad.buttons &= ~(1u << FGP_BTN_RSHOULDER);
    r.run(64);
    CHECK(r.cmds(FGP_CMD_MOVE_TO_TILE).empty());
}

TEST_CASE("combat: stepping from the last hostile into the others marks it") {
    CombatRig r;
    r.start_turn();
    /* hostiles first (nearest first), then the others */
    r.tap(FGP_BTN_DPAD_RIGHT);
    r.tap(FGP_BTN_DPAD_RIGHT);
    r.tap(FGP_BTN_DPAD_RIGHT);
    CHECK(r.count("\"why\":\"others\"") == 1);
}

TEST_CASE("combat: the panel shows hit chance and AP of the target") {
    CombatRig r;
    r.pad.buttons |= 1u << FGP_BTN_GUIDE; /* pad mode */
    r.run(32);
    r.pad.buttons &= ~(1u << FGP_BTN_GUIDE);
    r.start_turn();
    REQUIRE(r.focus() == 1);
    char *j = nullptr;
    REQUIRE(fgp_debug_state_json(r.ctx, &j) == FGP_OK);
    REQUIRE(j);
    const std::string s(j);
    fgp_free(j);
    CHECK(s.find("\"panel\":\"75%  4 AP\"") != std::string::npos);
    CHECK(cb::drawn_items(*r.ctx) == 1);
    r.set("combat.panel", 0);
    r.run(32);
    CHECK(cb::drawn_items(*r.ctx) == 0);
}

TEST_CASE("combat: Ground joins the targets only while the host reports tile attacks legal") {
    CombatRig r;
    r.start_turn();
    r.pad.axes[FGP_AXIS_LX] = 1; /* a destination */
    r.run(48);
    r.pad.axes[FGP_AXIS_LX] = 0;
    r.run(48);
    REQUIRE(fgp::world::dest::info(*r.ctx).shown);
    CHECK(!cb::ground(*r.ctx, nullptr));
    for (const fgp_object &o : fgp::world::candidates(*r.ctx, fgp::world::Set::Targets))
        CHECK(o.handle != cb::kGroundHandle);

    /* next turn the host says yes */
    r.w.int_queries["combat.tile_attack_legal"] = 1;
    r.set_turn(true, false);
    r.run(100);
    r.start_turn();
    r.pad.axes[FGP_AXIS_LX] = 1;
    r.run(48);
    r.pad.axes[FGP_AXIS_LX] = 0;
    r.run(48);
    const fgp::world::dest::Info d = fgp::world::dest::info(*r.ctx);
    REQUIRE(d.shown);
    const auto t = fgp::world::candidates(*r.ctx, fgp::world::Set::Targets);
    REQUIRE(!t.empty());
    CHECK(t.back().handle == cb::kGroundHandle); /* last in the list */
    wf::choose(*r.ctx, cb::kGroundHandle, wf::Source::Step);
    r.run(32);
    r.rt(64);
    auto g = r.cmds(FGP_CMD_ATTACK_TILE);
    REQUIRE(g.size() == 1);
    CHECK(g[0].arg == d.tile);
    for (const fgp_test::HighlightRecord &hl : r.w.highlights)
        CHECK(hl.handle != cb::kGroundHandle); /* no outline for Ground */
    /* the tunable switches it off */
    r.set("combat.ground_target", 0);
    r.run(32);
    CHECK(!cb::ground(*r.ctx, nullptr));
}

/* Exploration: critters can be talked to, so they are in the interactable set. */
void talkable(CombatRig &r) {
    for (fgp_test::FakeObject &f : r.w.objects)
        if (f.obj.kind == FGP_OBJ_CRITTER)
            f.obj.flags |= FGP_OF_HAS_DEFAULT_ACTION | FGP_OF_CAN_TALK;
}

TEST_CASE("combat: in exploration RT never attacks: tap is the item button, hold nothing") {
    CombatRig r;
    r.phase = FGP_PHASE_WORLD;
    talkable(r);
    r.w.int_queries["player.attack_ready"] = 1; /* a weapon ready changes nothing */
    r.run(100);
    /* a hostile, a neutral, a door: the item button every time, never FGP_CMD_ATTACK */
    const fgp_handle focus_on[] = {1, 3, 4};
    size_t n = 0;
    for (fgp_handle h : focus_on) {
        wf::choose(*r.ctx, h, wf::Source::Step);
        r.run(32);
        REQUIRE(r.focus() == h);
        r.rt(64);
        auto u = r.cmds(FGP_CMD_HOST_ACTION);
        REQUIRE(u.size() == ++n);
        CHECK(u.back().arg == r.w.actions["use_active_item"]);
        CHECK(u.back().phases == FGP_PHASE_WORLD);
        r.rt(700); /* hold RT: nothing */
        CHECK(r.cmds(FGP_CMD_HOST_ACTION).size() == n);
    }
    CHECK(r.cmds(FGP_CMD_ATTACK).empty());
    CHECK(r.count("\"why\":\"nothing\"") == 3);
}

TEST_CASE("combat: in exploration without an attack ready RT is the item button too") {
    CombatRig r;
    r.phase = FGP_PHASE_WORLD;
    talkable(r);
    r.run(100);
    wf::choose(*r.ctx, 1, wf::Source::Step);
    r.run(32);
    r.rt(64); /* no player.attack_ready answer: the item button */
    auto h = r.cmds(FGP_CMD_HOST_ACTION);
    REQUIRE(h.size() == 1);
    CHECK(h[0].arg == r.w.actions["use_active_item"]);
    CHECK(h[0].phases == FGP_PHASE_WORLD);
    r.rt(700); /* hold RT: nothing */
    CHECK(r.cmds(FGP_CMD_HOST_ACTION).size() == 1);
    CHECK(r.cmds(FGP_CMD_ATTACK).empty());

    /* an attack ready but the focus is a corpse: the item button too */
    r.w.int_queries["player.attack_ready"] = 1;
    for (fgp_test::FakeObject &f : r.w.objects)
        if (f.obj.handle == 1)
            f.obj.flags |= FGP_OF_DEAD;
    r.run(32);
    wf::choose(*r.ctx, 1, wf::Source::Step);
    r.run(32);
    CHECK(r.focus() == 1);
    r.rt(64);
    CHECK(r.cmds(FGP_CMD_HOST_ACTION).size() == 2);
    CHECK(r.cmds(FGP_CMD_ATTACK).empty());
}

TEST_CASE("world focus: combat demote keeps hostiles first and Ground last") {
    for (int mode : {0, 1, 2}) { /* cycle.empty_loot off, demote, skip */
        CAPTURE(mode);
        CombatRig r;
        /* the box straight above the character, clear of the row of the others, so browsing
           reaches it and skip may drop it */
        fgp_object box = obj(5, FGP_OBJ_CONTAINER, FGP_OF_HAS_DEFAULT_ACTION, 1, "Empty box");
        int32_t px = 0, py = 0;
        r.w.centre(r.w.tile(20, 20), &px, &py); /* the character stands there, still */
        box.hot_x = px;
        box.hot_y = py - 100;
        box.sprite_rect = {box.hot_x - 10, box.hot_y - 30, 20, 40};
        r.add(box, -1, -1);
        r.add(obj(6, FGP_OBJ_CONTAINER, FGP_OF_HAS_DEFAULT_ACTION | FGP_OF_HAS_LOOT, 5, "Chest"),
              -1, -1);
        r.w.int_queries["combat.tile_attack_legal"] = 1;
        r.set("cycle.empty_loot", mode);
        r.start_turn();
        r.pad.axes[FGP_AXIS_LX] = 1; /* a destination: Ground joins the targets */
        r.run(48);
        r.pad.axes[FGP_AXIS_LX] = 0;
        r.run(48);
        REQUIRE(fgp::world::dest::info(*r.ctx).shown);
        r.tap(FGP_BTN_DPAD_RIGHT);
        char *j = nullptr;
        REQUIRE(fgp_debug_state_json(r.ctx, &j) == FGP_OK);
        cJSON *root = cJSON_Parse(j);
        fgp_free(j);
        REQUIRE(root);
        const cJSON *ord = cJSON_GetObjectItem(
            cJSON_GetObjectItem(
                cJSON_GetObjectItem(cJSON_GetObjectItem(root, "modules"), "world_focus"), "step"),
            "order");
        REQUIRE(cJSON_IsArray(ord));
        std::vector<fgp_handle> got;
        const cJSON *e = nullptr;
        cJSON_ArrayForEach(e, ord)
            got.push_back(fgp_handle(std::strtoull(e->valuestring, nullptr, 16)));
        cJSON_Delete(root);
        /* hostiles (hidden rat 2, rat 1), the villager, the objects by distance, Ground */
        const std::vector<fgp_handle> want[] = {
            {2, 1, 3, 5, 4, 6, cb::kGroundHandle}, /* off: the empty box is the nearest object */
            {2, 1, 3, 4, 6, 5, cb::kGroundHandle}, /* demote: last of the objects, before Ground */
            {2, 1, 3, 4, 6, cb::kGroundHandle},    /* skip */
        };
        CHECK(got == want[mode]);
    }
}

TEST_CASE("combat: panel text with a reach") {
    fgp_target_info ti;
    std::memset(&ti, 0, sizeof ti);
    ti.hit_chance = -1;
    ti.ap_cost = 3;
    ti.ap_have = 9;
    ti.in_range = 0;
    cb::Reach r;
    r.steps = 3;
    r.ap = 3;
    r.landing_steps = 3;
    r.melee = true;
    CHECK(cb::panel_text(ti, r) == "Reach 3 + attack 3 = 6 AP");
    ti.ap_have = 5;
    CHECK(cb::panel_text(ti, r) == "Reach 3 + attack 3 = 6 AP  1 AP short");
    ti.blocked = 1;
    CHECK(cb::panel_text(ti, r) == "Reach 3 + attack 3 = 6 AP  1 AP short  blocked");
    ti.blocked = 0;
    ti.ap_have = 9;
    /* free move can make the walk cost 0 AP: still a reach */
    r.ap = 0;
    CHECK(cb::panel_text(ti, r) == "Reach 0 + attack 3 = 3 AP");
    r.ap = 3;
    r.melee = false;
    CHECK(cb::panel_text(ti, r) == cb::panel_text(ti));
    r.melee = true;
    r.steps = 0;
    CHECK(cb::panel_text(ti, r) == cb::panel_text(ti));
    r.steps = -1;
    CHECK(cb::panel_text(ti, r) == "3 AP  out of range");
    CHECK(cb::panel_text(ti, cb::Reach()) == cb::panel_text(ti));
}

TEST_CASE("combat: an out-of-range melee target shows reach + attack") {
    CombatRig r;
    r.rat_out_of_reach();
    r.start_turn();
    REQUIRE(r.focus() == 1);
    std::string j = r.json();
    CHECK(j.find("\"panel\":\"Reach 3 + attack 3 = 6 AP\"") != std::string::npos);
    CHECK(j.find("\"reach\":{\"steps\":3,\"ap\":3,\"landing_steps\":3,\"melee\":true}") !=
          std::string::npos);
    /* a ranged mode: the old text */
    r.w.int_queries["combat.melee_mode"] = 0;
    r.run(32);
    CHECK(r.json().find("\"panel\":\"3 AP  out of range\"") != std::string::npos);
    /* in range: no reach */
    r.w.int_queries["combat.melee_mode"] = 1;
    r.fobj(1).target.in_range = 1;
    r.fobj(1).target.hit_chance = 80;
    r.run(32);
    j = r.json();
    CHECK(j.find("\"panel\":\"80%  3 AP\"") != std::string::npos);
    CHECK(j.find("\"reach\":{\"steps\":-1") != std::string::npos);
    /* no melee_mode answer: not melee */
    r.fobj(1).target.in_range = 0;
    r.w.int_queries.erase("combat.melee_mode");
    r.run(32);
    CHECK(r.json().find("\"panel\":\"80%  3 AP  out of range\"") != std::string::npos);
}

TEST_CASE("combat: combat.approach_panel off keeps today's panel") {
    CombatRig r;
    r.rat_out_of_reach();
    r.set("combat.approach_panel", 0);
    r.start_turn();
    REQUIRE(r.focus() == 1);
    CHECK(r.json().find("\"panel\":\"3 AP  out of range\"") != std::string::npos);
    CHECK(r.w.int_query_calls["combat.approach.steps"] == 0);
}

TEST_CASE("combat: the reach is queried once per player tile, target tile and AP") {
    CombatRig r;
    r.rat_out_of_reach();
    r.start_turn();
    REQUIRE(r.focus() == 1);
    r.w.clear_recordings();
    r.run(160);                                               /* 10 ticks */
    CHECK(r.w.int_query_calls["combat.approach.steps"] == 0); /* asked at turn start, cached */
    r.w.state.ap = 9;
    r.run(160);
    CHECK(r.w.int_query_calls["combat.approach.steps"] == 1);
    CHECK(r.w.int_query_calls["combat.approach.ap"] == 1);
    r.fobj(1).obj.tile += 1; /* the target moved (its query answers -1 there) */
    r.run(160);
    CHECK(r.w.int_query_calls["combat.approach.steps"] == 2);
    CHECK(r.json().find("\"panel\":\"3 AP  out of range\"") != std::string::npos);
}

TEST_CASE("combat: the reach is asked once over ten ticks") {
    CombatRig r;
    r.rat_out_of_reach();
    r.start_turn();
    r.set_turn(true, false); /* someone else's turn: no panel, no query */
    r.run(100);
    r.w.clear_recordings();
    r.start_turn();
    REQUIRE(r.focus() == 1);
    r.run(160);
    CHECK(r.w.int_query_calls["combat.approach.steps"] == 1);
    r.w.state.ap = 8;
    r.run(160);
    CHECK(r.w.int_query_calls["combat.approach.steps"] == 2);
}

TEST_CASE("combat: combat.approach sends the host's Approach verb") {
    CombatRig r({kApproachOnLb});
    r.rat_out_of_reach();
    r.give_approach(1);
    r.start_turn();
    REQUIRE(r.focus() == 1);
    r.tap(FGP_BTN_LSHOULDER);
    auto p = r.cmds(FGP_CMD_RADIAL_PICK);
    REQUIRE(p.size() == 1);
    CHECK(p[0].target == 1);
    CHECK(p[0].arg == 101);
    CHECK(p[0].phases == FGP_PHASE_COMBAT_TURN);
    CHECK(r.json().find("\"approaches\":1") != std::string::npos);
    CHECK(r.count("\"what\":\"approach\"") == 1);
    r.run(500);
    CHECK(r.cmds(FGP_CMD_ATTACK).empty()); /* no chaining */
    CHECK(r.cmds(FGP_CMD_RADIAL_PICK).size() == 1);
}

TEST_CASE("combat: combat.approach without the verb bumps and sends nothing") {
    CombatRig r({kApproachOnLb});
    r.give_approach(4); /* even a door that offered it is not approached */
    r.start_turn();
    REQUIRE(r.focus() == 1);
    r.tap(FGP_BTN_LSHOULDER); /* the rat offers no Approach (adjacent, or no AP) */
    CHECK(r.count("\"why\":\"no_approach\"") == 1);
    /* the door */
    wf::choose(*r.ctx, 4, wf::Source::Step);
    r.run(32);
    REQUIRE(r.focus() == 4);
    r.tap(FGP_BTN_LSHOULDER);
    CHECK(r.count("\"why\":\"not_critter\"") == 1);
    /* a dead critter, even one whose host still lists the verb */
    r.give_approach(3);
    r.fobj(3).obj.flags |= FGP_OF_DEAD;
    wf::choose(*r.ctx, 3, wf::Source::Step);
    r.run(400);
    const size_t before = r.events.size();
    r.tap(FGP_BTN_LSHOULDER);
    CHECK(r.events.size() > before); /* a bump: not_critter, or nothing when it is no target */
    CHECK(r.count("\"what\":\"approach\"") == 0);
    CHECK(r.cmds(FGP_CMD_RADIAL_PICK).empty());
    CHECK(r.cmds(FGP_CMD_ATTACK).empty());
    CHECK(r.json().find("\"approaches\":0") != std::string::npos);
}
