/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Use-on targeting. See use.h. */

#include "world/use.h"

#include "context/context.h"
#include "input/bindings.h"
#include "tuning/tunables.h"
#include "world/candidates.h"
#include "world/focus.h"

#include "cJSON.h"

#include <algorithm>
#include <cinttypes>
#include <cstdio>
#include <cstring>
#include <new>
#include <string>
#include <vector>

namespace fgp {
namespace world {
namespace use {
namespace {

constexpr double kUsPerSecond = 1e6; /* unit conversion, not a feel value */

struct ModeName {
    Mode mode;
    const char *name, *label;
};
const ModeName kModes[] = {
    {Mode::Item, "item", "Use"},           {Mode::FirstAid, "first_aid", "First Aid"},
    {Mode::Doctor, "doctor", "Doctor"},    {Mode::Lockpick, "lockpick", "Lockpick"},
    {Mode::Steal, "steal", "Steal"},       {Mode::Traps, "traps", "Traps"},
    {Mode::Science, "science", "Science"}, {Mode::Repair, "repair", "Repair"},
};

struct Last {
    std::string phase, target, name, mode;
    int32_t x = 0, y = 0;
};

struct State {
    bool active = false;
    Mode mode = Mode::Item;
    std::string label;
    std::vector<fgp_object> set;
    std::vector<fgp_object> scratch;
    uint64_t last_enum_us = 0;
    int32_t cancel_action = -2; /* resolve_action("cancel_use"); -2 = not asked yet */
    uint64_t entries = 0, confirms = 0, cancels = 0, refused = 0, enums = 0;
    Last last;
};

State *st(Ctx &ctx) {
    return module_state<State>(ctx, fgp_module_world_use);
}

std::string handle_text(fgp_handle h) {
    if (h == FGP_HANDLE_NONE)
        return "";
    char buf[24];
    std::snprintf(buf, sizeof buf, "0x%" PRIx64, static_cast<uint64_t>(h));
    return buf;
}

std::string name_of(const fgp_object &o) {
    return std::string(o.name, strnlen(o.name, sizeof o.name));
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

bool living_critter(const fgp_object &o) {
    return o.kind == FGP_OBJ_CRITTER && !(o.flags & FGP_OF_DEAD);
}

bool usable_scenery(const fgp_object &o) {
    return o.kind == FGP_OBJ_SCENERY_USABLE && !(o.flags & FGP_OF_SCRIPTED);
}

void emit(Ctx &ctx, const char *phase, Mode m, const fgp_object *o) {
    cJSON *e = cJSON_CreateObject();
    cJSON_AddStringToObject(e, "event", "targeting_use");
    cJSON_AddStringToObject(e, "phase", phase);
    cJSON_AddStringToObject(e, "mode", mode_name(m));
    if (o) {
        cJSON_AddStringToObject(e, "target", handle_text(o->handle).c_str());
        cJSON_AddStringToObject(e, "name", name_of(*o).c_str());
        cJSON_AddNumberToObject(e, "x", o->hot_x);
        cJSON_AddNumberToObject(e, "y", o->hot_y);
    }
    char *j = cJSON_PrintUnformatted(e);
    cJSON_Delete(e);
    if (j) {
        emit_event(ctx, j);
        cJSON_free(j);
    }
}

void record(State &s, const char *phase, const fgp_object *o) {
    s.last = Last();
    s.last.phase = phase;
    s.last.mode = mode_name(s.mode);
    if (o) {
        s.last.target = handle_text(o->handle);
        s.last.name = name_of(*o);
        s.last.x = o->hot_x;
        s.last.y = o->hot_y;
    }
}

void read_mode(Ctx &ctx, State &s) {
    char buf[64] = {0};
    s.mode = Mode::Item;
    if (ctx.host.query_text && ctx.host.query_text(ctx.host.user, "use.mode", 0, buf, sizeof buf))
        s.mode = mode_from_name(buf);
    buf[0] = 0;
    s.label.clear();
    if (ctx.host.query_text &&
        ctx.host.query_text(ctx.host.user, "use.label", 0, buf, sizeof buf) && buf[0])
        s.label.assign(buf, strnlen(buf, sizeof buf));
    if (s.label.empty())
        s.label = default_label(s.mode);
}

bool enumerate(Ctx &ctx, State &s) {
    if (!ctx.host.enum_objects)
        return false;
    const uint32_t filter = FGP_Q_INTERACTABLE | FGP_Q_SELF | FGP_Q_SCRIPTED | FGP_Q_ONSCREEN_ONLY;
    if (s.scratch.empty())
        s.scratch.resize(64);
    int n = ctx.host.enum_objects(ctx.host.user, filter, s.scratch.data(),
                                  static_cast<int>(s.scratch.size()));
    if (n > static_cast<int>(s.scratch.size())) {
        s.scratch.resize(static_cast<size_t>(n));
        n = ctx.host.enum_objects(ctx.host.user, filter, s.scratch.data(), n);
        n = std::min(n, static_cast<int>(s.scratch.size()));
    }
    s.set = build(s.scratch.data(), std::max(n, 0), s.mode);
    s.last_enum_us = ctx.now_us;
    ++s.enums;
    return true;
}

uint64_t enum_period_us(Ctx &ctx) {
    double hz = tunables::get(ctx, "candidates.enum_hz", 1);
    if (hz < 1)
        hz = 1;
    return static_cast<uint64_t>(kUsPerSecond / hz);
}

fgp_command make(Ctx &ctx, int32_t type, fgp_handle target, int32_t arg) {
    fgp_command c;
    std::memset(&c, 0, sizeof c);
    c.struct_size = sizeof c;
    c.type = type;
    c.target = target;
    c.arg = arg;
    c.phases = FGP_PHASE_WORLD | FGP_PHASE_COMBAT_TURN;
    c.map_generation = ctx.host_state.map_generation;
    return c;
}

void confirm(Ctx &ctx, State &s) {
    const fgp_handle t = focus::press_target(ctx);
    fgp_object o;
    std::memset(&o, 0, sizeof o);
    if (t == FGP_HANDLE_NONE || !revalidate(ctx, t, &o)) {
        ++s.refused;
        record(s, "nothing", nullptr);
        emit(ctx, "refused", s.mode, nullptr);
        return;
    }
    if (o.kind == FGP_OBJ_PLAYER)
        std::snprintf(o.name, sizeof o.name, "%s", "Self");
    /* arg -1: whatever the engine is waiting with (the picked skill, the active hand's item) */
    const int32_t type = s.mode == Mode::Item ? FGP_CMD_USE_ITEM_ON : FGP_CMD_USE_SKILL_ON;
    if (!bindings::enqueue(ctx, make(ctx, type, o.handle, -1))) {
        ++s.refused;
        record(s, "queue", &o);
        emit(ctx, "refused", s.mode, &o);
        return;
    }
    ++s.confirms;
    record(s, "confirm", &o);
    emit(ctx, "confirm", s.mode, &o);
}

void cancel(Ctx &ctx, State &s) {
    if (s.cancel_action == -2)
        s.cancel_action = ctx.host.resolve_action(ctx.host.user, "cancel_use");
    ++s.cancels;
    record(s, "cancel", nullptr);
    emit(ctx, "cancel", s.mode, nullptr);
    if (s.cancel_action < 0) {
        logf(ctx, FGP_LOG_WARN, "targeting.use: the host has no \"cancel_use\" action");
        return;
    }
    bindings::enqueue(ctx, make(ctx, FGP_CMD_HOST_ACTION, FGP_HANDLE_NONE, s.cancel_action));
}

/* ---- module hooks ---- */

bool u_init(Ctx &, void **out) {
    State *s = new (std::nothrow) State();
    if (!s)
        return false;
    *out = s;
    return true;
}

void u_tick(Ctx &ctx, void *p, uint64_t now_us) {
    State &s = *static_cast<State *>(p);
    const fgp_host_state &hs = ctx.host_state;
    const bool on =
        hs.player_tile >= 0 && hs.screen_tag == nullptr && chain_has(ctx, "targeting.use");
    if (!on) {
        if (s.active) {
            s.active = false;
            s.set.clear();
            emit(ctx, "exit", s.mode, nullptr);
        }
        return;
    }
    if (!s.active) {
        s.active = true;
        ++s.entries;
        read_mode(ctx, s);
        enumerate(ctx, s);
        emit(ctx, "enter", s.mode, nullptr);
    } else if (now_us - s.last_enum_us >= enum_period_us(ctx)) {
        const Mode before = s.mode;
        read_mode(ctx, s);
        enumerate(ctx, s);
        if (s.mode != before)
            emit(ctx, "enter", s.mode, nullptr); /* the engine switched modes in place */
    }
    for (const bindings::ActionEvent &e : bindings::actions(ctx)) {
        if (!e.action || (e.phase != bindings::Phase::Press && e.phase != bindings::Phase::Tap))
            continue;
        const std::string &id = e.action->name;
        if (id == "targeting.confirm")
            confirm(ctx, s);
        else if (id == "targeting.cancel")
            cancel(ctx, s);
    }
}

void u_dump(Ctx &ctx, void *p, cJSON *obj) {
    State &s = *static_cast<State *>(p);
    cJSON_AddBoolToObject(obj, "active", s.active);
    cJSON_AddStringToObject(obj, "mode", s.active ? mode_name(s.mode) : "");
    cJSON_AddStringToObject(obj, "label", s.active ? s.label.c_str() : "");
    cJSON_AddNumberToObject(obj, "count", double(s.set.size()));
    cJSON *arr = cJSON_AddArrayToObject(obj, "targets");
    for (const fgp_object &o : s.set) {
        cJSON *t = cJSON_CreateObject();
        cJSON_AddStringToObject(t, "handle", handle_text(o.handle).c_str());
        cJSON_AddStringToObject(t, "name", name_of(o).c_str());
        cJSON_AddStringToObject(t, "kind", kind_name(o.kind));
        cJSON_AddNumberToObject(t, "hex", o.hex_distance);
        cJSON_AddNumberToObject(t, "tile", o.tile);
        cJSON_AddNumberToObject(t, "x", o.hot_x);
        cJSON_AddNumberToObject(t, "y", o.hot_y);
        cJSON_AddNumberToObject(t, "group", group(o, s.mode));
        cJSON_AddItemToArray(arr, t);
    }
    /* the focused target (the world focus over this set), with its tile for scripts */
    const fgp_handle fh = focus::info(ctx).handle;
    const fgp_object *fo = nullptr;
    for (const fgp_object &o : s.set)
        if (s.active && o.handle == fh)
            fo = &o;
    cJSON *f = cJSON_AddObjectToObject(obj, "focus");
    cJSON_AddStringToObject(f, "handle", fo ? handle_text(fo->handle).c_str() : "");
    cJSON_AddStringToObject(f, "name", fo ? name_of(*fo).c_str() : "");
    cJSON_AddNumberToObject(f, "tile", fo ? fo->tile : -1);
    cJSON_AddNumberToObject(obj, "entries", double(s.entries));
    cJSON_AddNumberToObject(obj, "confirms", double(s.confirms));
    cJSON_AddNumberToObject(obj, "cancels", double(s.cancels));
    cJSON_AddNumberToObject(obj, "refused", double(s.refused));
    cJSON_AddNumberToObject(obj, "enums", double(s.enums));
    cJSON *l = cJSON_AddObjectToObject(obj, "last");
    cJSON_AddStringToObject(l, "phase", s.last.phase.c_str());
    cJSON_AddStringToObject(l, "mode", s.last.mode.c_str());
    cJSON_AddStringToObject(l, "target", s.last.target.c_str());
    cJSON_AddStringToObject(l, "name", s.last.name.c_str());
    cJSON_AddNumberToObject(l, "x", s.last.x);
    cJSON_AddNumberToObject(l, "y", s.last.y);
}

void u_shutdown(Ctx &, void *p) {
    delete static_cast<State *>(p);
}

} // namespace

Mode mode_from_name(const char *name) {
    if (name)
        for (const ModeName &m : kModes)
            if (std::strcmp(m.name, name) == 0)
                return m.mode;
    return Mode::Item;
}

const char *mode_name(Mode m) {
    for (const ModeName &e : kModes)
        if (e.mode == m)
            return e.name;
    return "item";
}

const char *default_label(Mode m) {
    for (const ModeName &e : kModes)
        if (e.mode == m)
            return e.label;
    return "Use";
}

bool self_first(Mode m) {
    return m == Mode::FirstAid || m == Mode::Doctor || m == Mode::Item;
}

bool legal(const fgp_object &o, Mode m) {
    if (o.kind == FGP_OBJ_PLAYER)
        return self_first(m);
    const bool scripted = o.kind == FGP_OBJ_SCENERY_USABLE && (o.flags & FGP_OF_SCRIPTED);
    switch (m) {
    case Mode::FirstAid:
    case Mode::Doctor:
        return living_critter(o);
    case Mode::Lockpick:
        return o.kind == FGP_OBJ_DOOR || o.kind == FGP_OBJ_CONTAINER;
    case Mode::Steal:
        return living_critter(o) || o.kind == FGP_OBJ_CONTAINER;
    case Mode::Traps:
        return o.kind == FGP_OBJ_DOOR || o.kind == FGP_OBJ_CONTAINER ||
               o.kind == FGP_OBJ_SCENERY_USABLE || o.kind == FGP_OBJ_ITEM;
    case Mode::Science:
    case Mode::Repair:
        return usable_scenery(o) || living_critter(o);
    case Mode::Item:
        return o.kind != FGP_OBJ_EXIT_GRID &&
               (scripted || o.kind == FGP_OBJ_CRITTER || o.kind == FGP_OBJ_ITEM ||
                o.kind == FGP_OBJ_CONTAINER || o.kind == FGP_OBJ_DOOR ||
                o.kind == FGP_OBJ_SCENERY_USABLE);
    }
    return false;
}

int group(const fgp_object &o, Mode m) {
    if (o.kind == FGP_OBJ_PLAYER)
        return 0;
    if (m == Mode::Steal && o.kind == FGP_OBJ_CONTAINER)
        return 2;
    return 1;
}

std::vector<fgp_object> build(const fgp_object *objs, int n, Mode m) {
    std::vector<fgp_object> out;
    bool have_self = false;
    for (int i = 0; i < n; ++i) {
        fgp_object o = objs[i];
        if (o.handle == FGP_HANDLE_NONE || !(o.flags & FGP_OF_ON_SCREEN) || !legal(o, m))
            continue;
        if (o.kind == FGP_OBJ_PLAYER) {
            if (have_self)
                continue;
            have_self = true;
            o.hex_distance = 0;
            std::snprintf(o.name, sizeof o.name, "%s", "Self");
        }
        out.push_back(o);
    }
    std::stable_sort(out.begin(), out.end(), [m](const fgp_object &a, const fgp_object &b) {
        const int ga = group(a, m), gb = group(b, m);
        if (ga != gb)
            return ga < gb;
        if (a.hex_distance != b.hex_distance)
            return a.hex_distance < b.hex_distance;
        return a.handle < b.handle;
    });
    return out;
}

fgp_handle first_selection(const std::vector<fgp_object> &set, fgp_handle focus) {
    if (set.empty())
        return FGP_HANDLE_NONE;
    for (const fgp_object &o : set)
        if (focus != FGP_HANDLE_NONE && o.handle == focus)
            return focus;
    for (const fgp_object &o : set)
        if (o.kind == FGP_OBJ_PLAYER)
            return o.handle;
    const fgp_object *best = &set[0];
    for (const fgp_object &o : set)
        if (o.hex_distance < best->hex_distance ||
            (o.hex_distance == best->hex_distance && o.handle < best->handle))
            best = &o;
    return best->handle;
}

bool active(Ctx &ctx) {
    State *s = st(ctx);
    return s && s->active;
}

std::vector<fgp_object> targets(Ctx &ctx) {
    State *s = st(ctx);
    return s && s->active ? s->set : std::vector<fgp_object>();
}

std::vector<int> groups(Ctx &ctx, const std::vector<fgp_object> &set) {
    State *s = st(ctx);
    const Mode m = s ? s->mode : Mode::Item;
    std::vector<int> g;
    g.reserve(set.size());
    for (const fgp_object &o : set)
        g.push_back(group(o, m));
    return g;
}

bool refresh(Ctx &ctx) {
    State *s = st(ctx);
    return s && s->active && enumerate(ctx, *s);
}

std::string verb(Ctx &ctx) {
    State *s = st(ctx);
    return s && s->active ? s->label : std::string();
}

} // namespace use
} // namespace world
} // namespace fgp

extern const fgp::Module fgp_module_world_use = {"world_use",
                                                 fgp::world::use::u_init,
                                                 nullptr,
                                                 fgp::world::use::u_tick,
                                                 nullptr,
                                                 nullptr,
                                                 nullptr,
                                                 fgp::world::use::u_dump,
                                                 fgp::world::use::u_shutdown};
