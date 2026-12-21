/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#include "world/act.h"

#include "cJSON.h"
#include "context/context.h"
#include "input/bindings.h"
#include "overlay/drawlist.h"
#include "widgets/wheel.h"
#include "world/candidates.h"
#include "world/combat.h"
#include "world/dest.h"
#include "world/focus.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <string>

namespace fgp {
namespace world {
namespace act {
namespace {

struct ActState {
    fgp_handle target = FGP_HANDLE_NONE; /* the focus A acts on */
    std::string verb, name;
    std::string hint;
    int interacts = 0, looks = 0, cancels = 0;
    /* R03 drill: while intercepting, INTERACT and LOOK are not issued (no perform at all) */
    bool intercept = false;
    int intercepted = 0;
    PressRecord last_press;
};

ActState *state(Ctx &ctx) {
    return module_state<ActState>(ctx, fgp_module_world_act);
}

bool on_map(const Ctx &ctx) {
    return ctx.host_state.player_tile >= 0 && ctx.host_state.screen_tag == nullptr;
}

bool in_combat_turn(Ctx &ctx) {
    const int want = context::find(ctx, "combat.turn");
    for (int c = context::base(ctx); want >= 0 && c >= 0;) {
        if (c == want)
            return true;
        const context::Def *d = context::def(ctx, c);
        c = d ? d->parent_index : -1;
    }
    return false;
}

bool is_hostile(Ctx &ctx, fgp_handle h) {
    fgp_object o;
    return h != FGP_HANDLE_NONE && revalidate(ctx, h, &o) && o.kind == FGP_OBJ_CRITTER &&
           (o.flags & FGP_OF_HOSTILE) && !(o.flags & (FGP_OF_DEAD | FGP_OF_KNOCKED_OUT));
}

fgp_command make(Ctx &ctx, int32_t type, fgp_handle target) {
    fgp_command c;
    std::memset(&c, 0, sizeof c);
    c.struct_size = sizeof c;
    c.type = type;
    c.target = target;
    c.phases = FGP_PHASE_WORLD | FGP_PHASE_COMBAT_TURN;
    c.map_generation = ctx.host_state.map_generation;
    return c;
}

void issue(Ctx &ctx, int32_t type, fgp_handle target) {
    if (target != FGP_HANDLE_NONE && revalidate(ctx, target, nullptr))
        bindings::enqueue(ctx, make(ctx, type, target));
}

bool a_init(Ctx &, void **st) {
    ActState *s = new (std::nothrow) ActState();
    if (!s)
        return false;
    *st = s;
    return true;
}

void a_tick(Ctx &ctx, void *p, uint64_t) {
    ActState &s = *static_cast<ActState *>(p);
    for (const bindings::ActionEvent &e : bindings::actions(ctx)) {
        if (e.phase != bindings::Phase::Tap && e.phase != bindings::Phase::Press)
            continue;
        const std::string &n = e.action->name;
        if (n == "world.interact") {
            if (dest::claimed(ctx, "world.interact"))
                continue; /* the combat destination walked (dest.h) */
            ++s.interacts;
            fgp_handle t = focus::press_target(ctx); /* press guard applied */
            if (t == combat::kGroundHandle || (in_combat_turn(ctx) && is_hostile(ctx, t)))
                t = FGP_HANDLE_NONE; /* combat: tap A does nothing on a hostile (UX §2.3) */
            ++s.last_press.count;
            s.last_press.target = t;
            s.last_press.t_us = ctx.now_us;
            if (s.intercept)
                ++s.intercepted;
            else
                issue(ctx, FGP_CMD_INTERACT, t);
        } else if (n == "world.look") {
            ++s.looks;
            const fgp_handle t = focus::press_target(ctx);
            if (s.intercept)
                ++s.intercepted;
            else
                issue(ctx, FGP_CMD_LOOK, t);
        } else if (n == "world.cancel") {
            ++s.cancels;
            if (ctx.host_state.player_flags & FGP_PF_MOVING)
                bindings::enqueue(ctx, make(ctx, FGP_CMD_STOP_MOVE, FGP_HANDLE_NONE));
        }
    }
    s.hint.clear();
    s.verb.clear();
    s.name.clear();
    /* While LB browses, A is ignored (architecture §3.7 Browse): no "A <verb>" then. */
    const focus::Info fi = focus::info(ctx);
    s.target = on_map(ctx) && !fi.browsing && !wheel::is_open(ctx) ? fi.shown : FGP_HANDLE_NONE;
    if (s.target == combat::kGroundHandle ||
        (s.target != FGP_HANDLE_NONE && in_combat_turn(ctx) && is_hostile(ctx, s.target)))
        s.target = FGP_HANDLE_NONE; /* nothing for A there (the hud then shows no A badge) */
    if (s.target != FGP_HANDLE_NONE && revalidate(ctx, s.target, nullptr)) {
        fgp_target_info ti;
        std::memset(&ti, 0, sizeof ti);
        if (ctx.host.query_target && ctx.host.query_target(ctx.host.user, s.target, &ti)) {
            s.verb.assign(ti.verb, strnlen(ti.verb, sizeof ti.verb));
            s.name.assign(ti.name, strnlen(ti.name, sizeof ti.name));
            if (!s.verb.empty())
                s.hint = "A " + s.verb;
        }
    }
}

void a_dump(Ctx &, void *p, cJSON *obj) {
    ActState &s = *static_cast<ActState *>(p);
    char buf[24];
    std::snprintf(buf, sizeof buf, "0x%llx", static_cast<unsigned long long>(s.target));
    cJSON_AddStringToObject(obj, "target", buf);
    cJSON_AddStringToObject(obj, "name", s.name.c_str());
    cJSON_AddStringToObject(obj, "verb", s.verb.c_str());
    cJSON_AddStringToObject(obj, "hint", s.hint.c_str());
    cJSON_AddNumberToObject(obj, "interacts", s.interacts);
    cJSON_AddNumberToObject(obj, "looks", s.looks);
    cJSON_AddNumberToObject(obj, "cancels", s.cancels);
    cJSON_AddBoolToObject(obj, "intercept", s.intercept);
    cJSON_AddNumberToObject(obj, "intercepted", s.intercepted);
}

void a_shutdown(Ctx &, void *p) {
    delete static_cast<ActState *>(p);
}

} // namespace

std::string hint_text(Ctx &ctx) {
    ActState *s = state(ctx);
    return s ? s->hint : std::string();
}

std::string verb(Ctx &ctx) {
    ActState *s = state(ctx);
    return s ? s->verb : std::string();
}

void set_intercept(Ctx &ctx, bool on) {
    if (ActState *s = state(ctx))
        s->intercept = on;
}

bool intercepting(Ctx &ctx) {
    ActState *s = state(ctx);
    return s && s->intercept;
}

PressRecord last_press(Ctx &ctx) {
    ActState *s = state(ctx);
    return s ? s->last_press : PressRecord();
}

} // namespace act
} // namespace world
} // namespace fgp

extern const fgp::Module fgp_module_world_act = {"world_act",
                                                 fgp::world::act::a_init,
                                                 nullptr,
                                                 fgp::world::act::a_tick,
                                                 nullptr,
                                                 nullptr,
                                                 nullptr,
                                                 fgp::world::act::a_dump,
                                                 fgp::world::act::a_shutdown};
