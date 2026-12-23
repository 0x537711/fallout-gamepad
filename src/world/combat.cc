/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Combat targeting acts. See combat.h. */

#include "world/combat.h"

#include "cJSON.h"
#include "context/context.h"
#include "input/bindings.h"
#include "overlay/drawlist.h"
#include "tuning/tunables.h"
#include "world/candidates.h"
#include "world/dest.h"
#include "world/focus.h"
#include "world/geometry.h"

#include <algorithm>
#include <cinttypes>
#include <cstdio>
#include <cstring>
#include <new>
#include <string>

namespace fgp {
namespace world {
namespace combat {
namespace {

struct Last {
    int32_t type = 0;
    fgp_handle target = FGP_HANDLE_NONE;
    bool aimed = false, confirm = false;
    int32_t tile = -1;
};

/* What the reach queries were asked for (combat.h: re-queried only when this changes). */
struct ReachKey {
    fgp_handle target = FGP_HANDLE_NONE;
    int32_t target_tile = -1, player_tile = -1, ap = -1;
    uint32_t map_generation = 0;
    bool operator==(const ReachKey &o) const {
        return target == o.target && target_tile == o.target_tile && player_tile == o.player_tile &&
               ap == o.ap && map_generation == o.map_generation;
    }
};

struct State {
    bool active = false;       /* the chain descends from combat.turn */
    uint32_t turn_gen = 0;     /* context::turn_generation() at the last tick (B3) */
    bool tile_legal = false;   /* combat.tile_attack_legal, asked at turn start */
    int can_end = -1;          /* combat.can_end at the last Y hold (-1 unknown) */
    int32_t act_end_turn = -1; /* resolve_action ids */
    int32_t act_end_combat = -1;
    int32_t act_use_item = -1;
    bool resolved = false;

    fgp_handle prev_focus = FGP_HANDLE_NONE;
    uint64_t replaced_us = 0; /* when the focus was last replaced automatically */
    bool replaced = false;

    fgp_handle panel_target = FGP_HANDLE_NONE;
    std::string panel;
    Reach reach;        /* the panel target's, when the panel shows one */
    ReachKey reach_key; /* what reach's path figures were queried for */
    bool reach_cached = false;
    int drawn_cmds = 0, drawn_items = 0;
    Last last;
    uint64_t attacks = 0, aimed = 0, selects = 0, dropped = 0, end_turns = 0, end_combats = 0,
             ground_attacks = 0, not_critter = 0, item_uses = 0, approaches = 0;
};

State *st(Ctx &ctx) {
    return module_state<State>(ctx, fgp_module_combat);
}

bool chain_has(Ctx &ctx, const char *id) {
    const int want = context::find(ctx, id);
    if (want < 0)
        return false;
    for (int c = context::base(ctx); c >= 0;) {
        if (c == want)
            return true;
        const context::Def *d = context::def(ctx, c);
        c = d ? d->parent_index : -1;
    }
    return false;
}

std::string handle_text(fgp_handle h) {
    if (h == FGP_HANDLE_NONE)
        return "";
    char buf[24];
    std::snprintf(buf, sizeof buf, "0x%" PRIx64, static_cast<uint64_t>(h));
    return buf;
}

void event(Ctx &ctx, const char *what, fgp_handle target) {
    char buf[128];
    std::snprintf(buf, sizeof buf, "{\"event\":\"combat\",\"what\":\"%s\",\"target\":\"%s\"}", what,
                  handle_text(target).c_str());
    emit_event(ctx, buf);
}

void bump(Ctx &ctx, const char *why) {
    char buf[96];
    std::snprintf(buf, sizeof buf, "{\"event\":\"bump\",\"module\":\"combat\",\"why\":\"%s\"}",
                  why);
    emit_event(ctx, buf);
}

fgp_command make(Ctx &ctx, int32_t type, fgp_handle target, int32_t arg, int32_t arg2,
                 uint32_t phases = FGP_PHASE_COMBAT_TURN) {
    fgp_command c;
    std::memset(&c, 0, sizeof c);
    c.struct_size = sizeof c;
    c.type = type;
    c.target = target;
    c.arg = arg;
    c.arg2 = arg2;
    c.phases = phases;
    c.map_generation = ctx.host_state.map_generation;
    return c;
}

int query_int(Ctx &ctx, const char *name, int fallback) {
    int32_t v = 0;
    if (ctx.host.query_int && ctx.host.query_int(ctx.host.user, name, 0, &v) == 1)
        return int(v);
    return fallback;
}

fgp_handle last_target(Ctx &ctx) {
    fgp_handle h = FGP_HANDLE_NONE;
    if (ctx.host.query_handle &&
        ctx.host.query_handle(ctx.host.user, "combat.last_target", &h) == 1)
        return h;
    return FGP_HANDLE_NONE;
}

int query_int_arg(Ctx &ctx, const char *name, int32_t arg, int fallback) {
    int32_t v = 0;
    if (ctx.host.query_int && ctx.host.query_int(ctx.host.user, name, arg, &v) == 1)
        return int(v);
    return fallback;
}

bool still_target(Ctx &ctx, fgp_handle h) {
    fgp_object o;
    std::memset(&o, 0, sizeof o);
    return revalidate(ctx, h, &o) && target_group(o) >= 0;
}

void resolve(Ctx &ctx, State &s) {
    if (s.resolved)
        return;
    s.resolved = true;
    if (!ctx.host.resolve_action)
        return;
    s.act_end_turn = ctx.host.resolve_action(ctx.host.user, "end_turn");
    s.act_end_combat = ctx.host.resolve_action(ctx.host.user, "end_combat");
    s.act_use_item = ctx.host.resolve_action(ctx.host.user, "use_active_item");
}

/* The objects RT may attack in combat: a living critter, nothing else (no door, container,
   scenery, item or corpse; owner feedback 2026-12-21). The engine's crosshair click would also
   take a door (game_mouse.cc _gmouse_handle_event); the library never sends one. */
bool attackable(const fgp_object &o) {
    return o.kind == FGP_OBJ_CRITTER && !(o.flags & FGP_OF_DEAD);
}

/* Exploration RT (see combat.h): never an attack. Tap = the native item button, hold = nothing. */
void explore_rt(Ctx &ctx, State &s, bool aimed) {
    const focus::Info fi = focus::info(ctx);
    if (fi.browsing)
        return; /* RT is ignored while the right stick browses */
    if (aimed) {
        bump(ctx, "nothing"); /* plain exploration: hold RT does nothing */
        return;
    }
    resolve(ctx, s);
    if (s.act_use_item < 0) {
        bump(ctx, "unresolved");
        return;
    }
    bindings::enqueue(
        ctx, make(ctx, FGP_CMD_HOST_ACTION, FGP_HANDLE_NONE, s.act_use_item, 0, FGP_PHASE_WORLD));
    ++s.item_uses;
    event(ctx, "use_item", FGP_HANDLE_NONE);
}

void attack(Ctx &ctx, State &s, bool aimed) {
    const focus::Info fi = focus::info(ctx);
    if (fi.browsing)
        return; /* RT is ignored while the right stick browses */
    fgp_handle t = focus::press_target(ctx);
    if (t == FGP_HANDLE_NONE) {
        /* no target: the first press only selects (UX §2.3 RT) */
        const fgp_handle h = first_target(candidates(ctx, Set::Targets), last_target(ctx));
        if (h != FGP_HANDLE_NONE) {
            focus::choose(ctx, h, focus::Source::Auto);
            ++s.selects;
            event(ctx, "select", h);
        } else {
            bump(ctx, "nothing");
        }
        return;
    }
    const double guard = tunables::get(ctx, "combat.retarget_guard_ms", 0);
    if (s.replaced && double(ctx.now_us - s.replaced_us) < guard * double(kUsPerMs)) {
        /* the target the player saw died or left: never silently replaced */
        ++s.dropped;
        bump(ctx, "retarget");
        return;
    }
    if (t == kGroundHandle) {
        /* only offered while the host reports tile attacks legal (fallout2-ce never does) */
        fgp_object g;
        if (!ground(ctx, &g)) {
            ++s.dropped;
            bump(ctx, "gone");
            return;
        }
        bindings::enqueue(ctx, make(ctx, FGP_CMD_ATTACK_TILE, FGP_HANDLE_NONE, g.tile, 0));
        ++s.ground_attacks;
        s.last = Last{FGP_CMD_ATTACK_TILE, FGP_HANDLE_NONE, false, false, g.tile};
        event(ctx, "ground", FGP_HANDLE_NONE);
        return;
    }
    fgp_object o;
    std::memset(&o, 0, sizeof o);
    if (!revalidate(ctx, t, &o)) {
        ++s.dropped;
        bump(ctx, "gone");
        return;
    }
    if (!attackable(o)) {
        /* a door, container, scenery, item or corpse: RT does nothing (not the item button,
           which with a weapon arms the engine's crosshair, interface.cc _intface_use_item) */
        ++s.not_critter;
        bump(ctx, "not_critter");
        return;
    }
    const bool confirm =
        !(o.flags & FGP_OF_HOSTILE) && tunables::get(ctx, "combat.confirm_nonhostile", 1) != 0;
    bindings::enqueue(ctx, make(ctx, FGP_CMD_ATTACK, t, aimed ? 1 : 0, confirm ? 1 : 0));
    ++(aimed ? s.aimed : s.attacks);
    s.last = Last{FGP_CMD_ATTACK, t, aimed, confirm, o.tile};
    event(ctx, aimed ? "aimed" : "attack", t);
}

/* combat.approach (combat.h): the host's own Approach verb on the focused living critter, the
   command the action wheel's down-right wedge sends. Never followed by an attack. */
void approach(Ctx &ctx, State &s) {
    const focus::Info fi = focus::info(ctx);
    if (fi.browsing)
        return; /* ignored while the right stick browses, as RT */
    const fgp_handle t = focus::press_target(ctx);
    if (t == FGP_HANDLE_NONE || t == kGroundHandle) {
        bump(ctx, "nothing");
        return;
    }
    const double guard = tunables::get(ctx, "combat.retarget_guard_ms", 0);
    if (s.replaced && double(ctx.now_us - s.replaced_us) < guard * double(kUsPerMs)) {
        ++s.dropped;
        bump(ctx, "retarget");
        return;
    }
    fgp_object o;
    std::memset(&o, 0, sizeof o);
    if (!revalidate(ctx, t, &o)) {
        ++s.dropped;
        bump(ctx, "gone");
        return;
    }
    if (!attackable(o)) {
        ++s.not_critter;
        bump(ctx, "not_critter");
        return;
    }
    constexpr int kMaxItems = 16;
    fgp_radial_item items[kMaxItems];
    std::memset(items, 0, sizeof items);
    int n = ctx.host.query_object_actions
                ? ctx.host.query_object_actions(ctx.host.user, t, items, kMaxItems)
                : 0;
    n = std::min(n, kMaxItems);
    const fgp_radial_item *it = nullptr;
    for (int k = 0; k < n && !it; ++k)
        if (items[k].slot == FGP_RADIAL_APPROACH && items[k].enabled && items[k].command >= 0)
            it = &items[k];
    if (!it) {
        bump(ctx, "no_approach");
        return;
    }
    bindings::enqueue(ctx, make(ctx, FGP_CMD_RADIAL_PICK, t, it->command, it->arg));
    ++s.approaches;
    event(ctx, "approach", t);
}

void end_turn(Ctx &ctx, State &s) {
    resolve(ctx, s);
    s.can_end = query_int(ctx, "combat.can_end", -1);
    const bool end_combat = s.can_end == 1 && s.act_end_combat >= 0;
    const int32_t id = end_combat ? s.act_end_combat : s.act_end_turn;
    if (id < 0) {
        bump(ctx, "unresolved");
        return;
    }
    fgp_command c = make(ctx, FGP_CMD_HOST_ACTION, FGP_HANDLE_NONE, id, 0);
    bindings::enqueue(ctx, c);
    ++(end_combat ? s.end_combats : s.end_turns);
    event(ctx, end_combat ? "end_combat" : "end_turn", FGP_HANDLE_NONE);
}

/* The reach for the panel target (combat.h "Reach"): the path figures are asked only when the
   key changes; the melee flag every tick (the mode can change without a move). */
void update_reach(Ctx &ctx, State &s, fgp_handle h, const fgp_target_info &ti) {
    fgp_object o;
    std::memset(&o, 0, sizeof o);
    if (ti.in_range != 0 || tunables::get(ctx, "combat.approach_panel", 1) == 0 ||
        !ctx.host.query_int || !revalidate(ctx, h, &o) || !attackable(o)) {
        s.reach = Reach();
        s.reach_cached = false;
        return;
    }
    ReachKey k;
    k.target = h;
    k.target_tile = o.tile;
    k.player_tile = ctx.host_state.player_tile;
    k.ap = ctx.host_state.ap;
    k.map_generation = ctx.host_state.map_generation;
    if (!s.reach_cached || !(k == s.reach_key)) {
        s.reach.steps = query_int_arg(ctx, "combat.approach.steps", o.tile, -1);
        s.reach.ap = query_int_arg(ctx, "combat.approach.ap", o.tile, -1);
        s.reach.landing_steps = query_int_arg(ctx, "combat.approach.landing_steps", o.tile, -1);
        s.reach_key = k;
        s.reach_cached = true;
    }
    s.reach.melee = query_int(ctx, "combat.melee_mode", 0) == 1;
}

void update_panel(Ctx &ctx, State &s) {
    s.panel.clear();
    s.panel_target = FGP_HANDLE_NONE;
    s.reach.melee = false;
    if (!s.active || tunables::get(ctx, "combat.panel", 1) == 0)
        return;
    const focus::Info fi = focus::info(ctx);
    /* not while the right stick browses: browsing draws only the label and its badge (arch §3.7) */
    if (fi.browsing || fi.shown == FGP_HANDLE_NONE || fi.shown == kGroundHandle ||
        !ctx.host.query_target)
        return;
    fgp_target_info ti;
    std::memset(&ti, 0, sizeof ti);
    if (ctx.host.query_target(ctx.host.user, fi.shown, &ti) != 1)
        return;
    s.panel_target = fi.shown;
    update_reach(ctx, s, fi.shown, ti);
    s.panel = panel_text(ti, s.reach);
}

void draw_panel(Ctx &ctx, State &s) {
    s.drawn_cmds = s.drawn_items = 0;
    if (s.panel.empty() || ctx.host_state.overlay_suppressed)
        return;
    fgp_rect lr;
    if (!focus::label_rect(ctx, &lr))
        return;
    overlay::OverlayState *ov = overlay::state(ctx);
    if (!ov)
        return;
    const uint32_t fg = uint32_t(tunables::get(ctx, "overlay.focus_color", 0));
    const uint32_t bg = uint32_t(tunables::get(ctx, "overlay.focus_rim_color", 0));
    const int before = ov->list.pending_count();
    const int w = int(s.panel.size()) * overlay::kFontCellW;
    int x = lr.x + lr.w / 2 - w / 2;
    const int y = lr.y + lr.h + 1;
    x = std::max(1, std::min(x, ctx.host_state.screen_w - w - 1));
    ov->list.rect_fill(FGP_SPACE_LOGICAL, {x - 1, y - 1, w + 2, overlay::kFontCellH + 2}, bg);
    ov->list.text(FGP_SPACE_LOGICAL, x, y, s.panel.c_str(), fg);
    s.drawn_cmds = ov->list.pending_count() - before;
    s.drawn_items = 1;
}

bool c_init(Ctx &, void **out) {
    State *s = new (std::nothrow) State();
    if (!s)
        return false;
    *out = s;
    return true;
}

void c_tick(Ctx &ctx, void *p, uint64_t) {
    State &s = *static_cast<State *>(p);
    const bool on_map = ctx.host_state.player_tile >= 0 && ctx.host_state.screen_tag == nullptr;
    const bool active = on_map && chain_has(ctx, "combat.turn");
    /* exploration: world.walk (combat.turn and combat.wait are matched before it) */
    const bool explore = on_map && !active && chain_has(ctx, "world.walk");
    if (const uint32_t tg = context::turn_generation(ctx); tg != s.turn_gen) {
        s.turn_gen = tg; /* B3: the player's turn ended since the last tick */
        s.active = false;
    }
    if (active && !s.active) { /* turn start: others have moved, so paths may differ */
        s.tile_legal = query_int(ctx, "combat.tile_attack_legal", 0) == 1;
        s.reach_cached = false;
    }
    s.active = active;

    /* an automatic replacement of a focus the player saw (combat.h: never silently replaced) */
    const focus::Info fi = focus::info(ctx);
    if (fi.handle != s.prev_focus) {
        /* replaced = the old target is gone (dead, picked up, off screen); a turn-start pick
           over a thing that is still there is not a replacement */
        if (s.prev_focus != FGP_HANDLE_NONE && fi.source == focus::Source::Auto &&
            !still_target(ctx, s.prev_focus)) {
            s.replaced = true;
            s.replaced_us = ctx.now_us;
        } else {
            s.replaced = false;
        }
        s.prev_focus = fi.handle;
    }

    if (active) {
        for (const bindings::ActionEvent &e : bindings::actions(ctx)) {
            if (!e.action)
                continue;
            const std::string &n = e.action->name;
            const bindings::Phase ph = e.phase;
            if (n == "attack.fire" && (ph == bindings::Phase::Tap || ph == bindings::Phase::Press))
                attack(ctx, s, false);
            else if (n == "attack.aimed" &&
                     (ph == bindings::Phase::Hold || ph == bindings::Phase::Press))
                attack(ctx, s, true);
            else if (n == "combat.end" &&
                     (ph == bindings::Phase::Confirm || ph == bindings::Phase::Hold ||
                      ph == bindings::Phase::Press))
                end_turn(ctx, s);
            else if (n == "combat.approach" &&
                     (ph == bindings::Phase::Press || ph == bindings::Phase::Tap ||
                      ph == bindings::Phase::Hold))
                approach(ctx, s);
        }
    } else if (explore) {
        for (const bindings::ActionEvent &e : bindings::actions(ctx)) {
            if (!e.action)
                continue;
            const std::string &n = e.action->name;
            const bindings::Phase ph = e.phase;
            if (n == "attack.fire" && (ph == bindings::Phase::Tap || ph == bindings::Phase::Press))
                explore_rt(ctx, s, false);
            else if (n == "attack.aimed" &&
                     (ph == bindings::Phase::Hold || ph == bindings::Phase::Press))
                explore_rt(ctx, s, true);
        }
    }
    update_panel(ctx, s);
    draw_panel(ctx, s);
}

void c_reset(Ctx &, void *p, ResetReason why) {
    State &s = *static_cast<State *>(p);
    if (why == ResetReason::MapChange) {
        s.reach_cached = false;
        s.prev_focus = FGP_HANDLE_NONE;
        s.replaced = false;
        s.tile_legal = false;
    }
}

void c_dump(Ctx &ctx, void *p, cJSON *obj) {
    State &s = *static_cast<State *>(p);
    cJSON_AddBoolToObject(obj, "active", s.active);
    cJSON_AddStringToObject(obj, "target", handle_text(focus::info(ctx).handle).c_str());
    cJSON_AddStringToObject(obj, "panel", s.panel.c_str());
    cJSON_AddNumberToObject(obj, "can_end", s.can_end);
    cJSON_AddBoolToObject(obj, "tile_attack_legal", s.tile_legal);
    fgp_object g;
    cJSON_AddBoolToObject(obj, "ground", ground(ctx, &g));
    cJSON *l = cJSON_AddObjectToObject(obj, "last");
    cJSON_AddNumberToObject(l, "type", s.last.type);
    cJSON_AddStringToObject(l, "target", handle_text(s.last.target).c_str());
    cJSON_AddBoolToObject(l, "aimed", s.last.aimed);
    cJSON_AddBoolToObject(l, "confirm", s.last.confirm);
    cJSON_AddNumberToObject(l, "tile", s.last.tile);
    cJSON *r = cJSON_AddObjectToObject(obj, "reach");
    cJSON_AddNumberToObject(r, "steps", s.reach.steps);
    cJSON_AddNumberToObject(r, "ap", s.reach.ap);
    cJSON_AddNumberToObject(r, "landing_steps", s.reach.landing_steps);
    cJSON_AddBoolToObject(r, "melee", s.reach.melee);
    cJSON *n = cJSON_AddObjectToObject(obj, "counts");
    cJSON_AddNumberToObject(n, "attacks", double(s.attacks));
    cJSON_AddNumberToObject(n, "aimed", double(s.aimed));
    cJSON_AddNumberToObject(n, "selects", double(s.selects));
    cJSON_AddNumberToObject(n, "dropped", double(s.dropped));
    cJSON_AddNumberToObject(n, "end_turns", double(s.end_turns));
    cJSON_AddNumberToObject(n, "end_combats", double(s.end_combats));
    cJSON_AddNumberToObject(n, "ground_attacks", double(s.ground_attacks));
    cJSON_AddNumberToObject(n, "not_critter", double(s.not_critter));
    cJSON_AddNumberToObject(n, "item_uses", double(s.item_uses));
    cJSON_AddNumberToObject(n, "approaches", double(s.approaches));
}

void c_shutdown(Ctx &, void *p) {
    delete static_cast<State *>(p);
}

} // namespace

fgp_handle first_target(const std::vector<fgp_object> &set, fgp_handle last) {
    if (last != FGP_HANDLE_NONE)
        for (const fgp_object &o : set)
            if (o.handle == last && o.kind == FGP_OBJ_CRITTER && !(o.flags & FGP_OF_DEAD))
                return o.handle;
    const fgp_object *best = nullptr, *best_los = nullptr;
    auto nearer = [](const fgp_object *a, const fgp_object &b) {
        return !a || b.hex_distance < a->hex_distance ||
               (b.hex_distance == a->hex_distance && b.handle < a->handle);
    };
    for (const fgp_object &o : set) {
        if (o.handle == kGroundHandle || target_group(o) != 0)
            continue;
        if (nearer(best, o))
            best = &o;
        if ((o.flags & FGP_OF_IN_LOS) && nearer(best_los, o))
            best_los = &o;
    }
    if (best_los)
        return best_los->handle;
    return best ? best->handle : FGP_HANDLE_NONE;
}

bool ground(Ctx &ctx, fgp_object *out) {
    State *s = st(ctx);
    if (!s || !s->active || !s->tile_legal || tunables::get(ctx, "combat.ground_target", 0) == 0)
        return false;
    const dest::Info d = dest::info(ctx);
    if (!d.shown || d.tile < 0)
        return false;
    if (out) {
        std::memset(out, 0, sizeof *out);
        out->handle = kGroundHandle;
        out->kind = 0;
        out->flags = FGP_OF_ON_SCREEN;
        out->hot_x = d.x;
        out->hot_y = d.y;
        out->sprite_rect = {d.x - 16, d.y - 8, 32, 16};
        out->tile = d.tile;
        out->hex_distance = d.path_len;
        std::snprintf(out->name, sizeof out->name, "Ground");
    }
    return true;
}

int drawn_cmds(Ctx &ctx) {
    State *s = st(ctx);
    return s ? s->drawn_cmds : 0;
}

int drawn_items(Ctx &ctx) {
    State *s = st(ctx);
    return s ? s->drawn_items : 0;
}

std::string panel_text(const fgp_target_info &ti) {
    std::string t;
    if (ti.hit_chance >= 0 && ti.hit_chance <= 100) /* percent; anything else is unknown */
        t = std::to_string(ti.hit_chance) + "%";
    if (ti.ap_cost >= 0)
        t += (t.empty() ? "" : "  ") + std::to_string(ti.ap_cost) + " AP";
    if (ti.blocked)
        t += (t.empty() ? "" : "  ") + std::string("blocked");
    else if (!ti.in_range)
        t += (t.empty() ? "" : "  ") + std::string("out of range");
    return t;
}

std::string panel_text(const fgp_target_info &ti, const Reach &r) {
    if (!r.melee || r.steps <= 0 || r.ap < 0 || ti.ap_cost < 0)
        return panel_text(ti);
    const int total = r.ap + ti.ap_cost;
    std::string t = "Reach " + std::to_string(r.ap) + " + attack " + std::to_string(ti.ap_cost) +
                    " = " + std::to_string(total) + " AP";
    /* the attack must fit in the AP left: free move pays only for walking
       (dudeMoveGetReservedStepLimit's rule) */
    if (ti.ap_have >= 0 && total > ti.ap_have)
        t += "  " + std::to_string(total - ti.ap_have) + " AP short";
    if (ti.blocked)
        t += "  blocked";
    return t;
}

} // namespace combat
} // namespace world
} // namespace fgp

extern const fgp::Module fgp_module_combat = {"combat",
                                              fgp::world::combat::c_init,
                                              nullptr,
                                              fgp::world::combat::c_tick,
                                              nullptr,
                                              nullptr,
                                              fgp::world::combat::c_reset,
                                              fgp::world::combat::c_dump,
                                              fgp::world::combat::c_shutdown};
