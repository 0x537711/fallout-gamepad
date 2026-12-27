/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* World candidates and the scene dump. See candidates.h. */

#include "world/candidates.h"

#include "world/combat.h"

#include "tuning/tunables.h"

#include "cJSON.h"

#include <algorithm>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <new>
#include <string>

namespace fgp {
namespace world {
namespace {

constexpr double kUsPerSecond = 1e6; /* unit conversion, not a feel value */

struct CandidatesState {
    std::vector<fgp_object> all;
    std::vector<fgp_object> scratch; /* enum_objects buffer */
    uint32_t map_generation = 0;
    bool have_generation = false;
    bool on_map = false;
    uint64_t last_enum_us = 0, last_reval_us = 0;
    bool enumerated = false;
    uint64_t enums = 0, revalidations = 0;
    std::map<fgp_handle, int32_t> highlights; /* handle -> style we set */
};

CandidatesState *state(Ctx &ctx) {
    return module_state<CandidatesState>(ctx, fgp_module_candidates);
}

bool on_map(const Ctx &ctx) {
    return ctx.host_state.player_tile >= 0 && ctx.host_state.screen_tag == nullptr;
}

/* A rate tunable (Hz) as a period. The registry clamps to the declared range (>= 1). */
uint64_t period_us(Ctx &ctx, const char *key) {
    double hz = tunables::get(ctx, key, 1);
    if (hz < 1)
        hz = 1;
    return static_cast<uint64_t>(kUsPerSecond / hz);
}

bool by_distance(const fgp_object &a, const fgp_object &b) {
    if (a.hex_distance != b.hex_distance)
        return a.hex_distance < b.hex_distance;
    return a.handle < b.handle;
}

void drop_highlight(Ctx &ctx, CandidatesState &s, fgp_handle h) {
    auto it = s.highlights.find(h);
    if (it == s.highlights.end())
        return;
    if (ctx.host.set_object_highlight)
        ctx.host.set_object_highlight(ctx.host.user, h, FGP_HL_NONE);
    s.highlights.erase(it);
}

/* Highlights on things that are no longer candidates are cleared (the thing vanished). */
void prune_highlights(Ctx &ctx, CandidatesState &s) {
    for (auto it = s.highlights.begin(); it != s.highlights.end();) {
        const fgp_handle h = it->first;
        const bool present = std::any_of(s.all.begin(), s.all.end(),
                                         [h](const fgp_object &o) { return o.handle == h; });
        ++it;
        if (!present)
            drop_highlight(ctx, s, h);
    }
}

bool enumerate(Ctx &ctx, CandidatesState &s) {
    if (!ctx.host.enum_objects || !on_map(ctx))
        return false;
    const uint32_t filter = FGP_Q_INTERACTABLE | FGP_Q_ONSCREEN_ONLY;
    if (s.scratch.empty())
        s.scratch.resize(64);
    int n = ctx.host.enum_objects(ctx.host.user, filter, s.scratch.data(),
                                  static_cast<int>(s.scratch.size()));
    if (n > static_cast<int>(s.scratch.size())) {
        s.scratch.resize(static_cast<size_t>(n));
        n = ctx.host.enum_objects(ctx.host.user, filter, s.scratch.data(), n);
        n = std::min(n, static_cast<int>(s.scratch.size()));
    }
    s.all = build_all(s.scratch.data(), std::max(n, 0));
    s.last_enum_us = s.last_reval_us = ctx.now_us;
    s.enumerated = true;
    ++s.enums;
    prune_highlights(ctx, s);
    return true;
}

void revalidate_all(Ctx &ctx, CandidatesState &s) {
    if (!ctx.host.query_object)
        return;
    std::vector<fgp_object> kept;
    kept.reserve(s.all.size());
    for (const fgp_object &o : s.all) {
        fgp_object fresh;
        std::memset(&fresh, 0, sizeof fresh);
        if (ctx.host.query_object(ctx.host.user, o.handle, &fresh) &&
            (fresh.flags & FGP_OF_ON_SCREEN))
            kept.push_back(fresh);
    }
    s.all.swap(kept);
    std::sort(s.all.begin(), s.all.end(), by_distance);
    s.last_reval_us = ctx.now_us;
    ++s.revalidations;
    prune_highlights(ctx, s);
}

void clear(Ctx &ctx, CandidatesState &s) {
    /* The host forgets its outlines with the old map; only our bookkeeping goes. Still ask it to
       clear, so a host that keeps handles across an elevation change stays consistent. */
    std::vector<fgp_handle> hs;
    for (const auto &kv : s.highlights)
        hs.push_back(kv.first);
    for (fgp_handle h : hs)
        drop_highlight(ctx, s, h);
    s.all.clear();
    s.enumerated = false;
}

/* ---- module hooks ---- */

bool c_init(Ctx &, void **out) {
    CandidatesState *s = new (std::nothrow) CandidatesState();
    if (!s)
        return false;
    *out = s;
    return true;
}

void c_tick(Ctx &ctx, void *p, uint64_t now_us) {
    CandidatesState &s = *static_cast<CandidatesState *>(p);
    const uint32_t gen = ctx.host_state.map_generation;
    if (!s.have_generation || gen != s.map_generation) {
        if (s.have_generation)
            clear(ctx, s);
        s.map_generation = gen;
        s.have_generation = true;
    }
    s.on_map = on_map(ctx);
    if (!s.on_map) {
        if (s.enumerated || !s.highlights.empty())
            clear(ctx, s);
        return;
    }
    if (!s.enumerated || now_us - s.last_enum_us >= period_us(ctx, "candidates.enum_hz")) {
        enumerate(ctx, s);
        return;
    }
    if (now_us - s.last_reval_us >= period_us(ctx, "candidates.revalidate_hz"))
        revalidate_all(ctx, s);
}

void c_dump(Ctx &ctx, void *p, cJSON *obj) {
    CandidatesState &s = *static_cast<CandidatesState *>(p);
    cJSON_AddBoolToObject(obj, "on_map", s.on_map);
    cJSON_AddNumberToObject(obj, "map_generation", s.map_generation);
    cJSON_AddNumberToObject(obj, "count", static_cast<double>(s.all.size()));
    cJSON_AddNumberToObject(obj, "interactable",
                            static_cast<double>(select(s.all, Set::Interactable).size()));
    cJSON_AddNumberToObject(obj, "enums", static_cast<double>(s.enums));
    cJSON_AddNumberToObject(obj, "revalidations", static_cast<double>(s.revalidations));
    cJSON *names = cJSON_AddArrayToObject(obj, "names");
    for (const fgp_object &o : s.all)
        cJSON_AddItemToArray(names, cJSON_CreateString(o.name));
    cJSON_AddNumberToObject(obj, "highlights", static_cast<double>(s.highlights.size()));
    (void)ctx;
}

void c_shutdown(Ctx &ctx, void *p) {
    CandidatesState *s = static_cast<CandidatesState *>(p);
    clear(ctx, *s);
    delete s;
}

std::string handle_text(fgp_handle h) {
    char buf[24];
    std::snprintf(buf, sizeof buf, "0x%" PRIx64, static_cast<uint64_t>(h));
    return buf;
}

cJSON *rect_json(const fgp_rect &r) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddNumberToObject(o, "x", r.x);
    cJSON_AddNumberToObject(o, "y", r.y);
    cJSON_AddNumberToObject(o, "w", r.w);
    cJSON_AddNumberToObject(o, "h", r.h);
    return o;
}

} // namespace

const char *set_name(Set s) {
    switch (s) {
    case Set::All:
        return "all";
    case Set::Interactable:
        return "interactable";
    case Set::Targets:
        return "targets";
    }
    return "all";
}

bool player_object(Ctx &ctx, fgp_object *out) {
    if (!ctx.host.enum_objects || !on_map(ctx))
        return false;
    /* FGP_Q_SELF alone: the player and nothing else (a few spare entries for a host that
       reports more) */
    constexpr int kCap = 4;
    fgp_object buf[kCap];
    std::memset(buf, 0, sizeof buf);
    const int n = std::min(ctx.host.enum_objects(ctx.host.user, FGP_Q_SELF, buf, kCap), kCap);
    for (int i = 0; i < n; ++i)
        if (buf[i].kind == FGP_OBJ_PLAYER) {
            if (out)
                *out = buf[i];
            return true;
        }
    return false;
}

std::vector<fgp_object> build_all(const fgp_object *objs, int n) {
    std::vector<fgp_object> out;
    std::map<std::string, size_t> exit_by_name;
    for (int i = 0; i < n; ++i) {
        const fgp_object &o = objs[i];
        if (o.kind == FGP_OBJ_PLAYER || !(o.flags & FGP_OF_ON_SCREEN) ||
            o.handle == FGP_HANDLE_NONE)
            continue;
        if (o.kind == FGP_OBJ_EXIT_GRID) {
            const std::string name(o.name, strnlen(o.name, sizeof o.name));
            auto it = exit_by_name.find(name);
            if (it != exit_by_name.end()) {
                if (by_distance(o, out[it->second]))
                    out[it->second] = o;
                continue;
            }
            exit_by_name[name] = out.size();
        }
        out.push_back(o);
    }
    std::sort(out.begin(), out.end(), by_distance);
    return out;
}

int target_group(const fgp_object &o) {
    if (o.handle == combat::kGroundHandle)
        return 3; /* "Ground" closes the list (X01) */
    if (o.kind == FGP_OBJ_PLAYER)
        return -1;
    if (o.kind == FGP_OBJ_CRITTER) {
        if (o.flags & FGP_OF_DEAD)
            return -1;
        if ((o.flags & FGP_OF_HOSTILE) && !(o.flags & FGP_OF_KNOCKED_OUT))
            return 0;
        return 1;
    }
    return (o.flags & FGP_OF_HAS_DEFAULT_ACTION) ? 2 : -1;
}

namespace {
bool loot_kind(const fgp_object &o) {
    return o.kind == FGP_OBJ_CONTAINER || (o.kind == FGP_OBJ_CRITTER && (o.flags & FGP_OF_DEAD));
}
} // namespace

bool is_empty_loot(const fgp_object &o) {
    return loot_kind(o) && !(o.flags & (FGP_OF_HAS_LOOT | FGP_OF_LOCKED));
}

bool is_lootable(const fgp_object &o) {
    if (!(o.flags & FGP_OF_HAS_DEFAULT_ACTION))
        return false;
    if (o.kind == FGP_OBJ_CONTAINER && (o.flags & FGP_OF_LOCKED))
        return true; /* whatever it holds (owner, F8): stepping must not tell */
    return o.kind == FGP_OBJ_ITEM || (loot_kind(o) && (o.flags & FGP_OF_HAS_LOOT));
}

bool in_set(const fgp_object &o, Set s) {
    switch (s) {
    case Set::All:
        return o.kind != FGP_OBJ_PLAYER;
    case Set::Interactable:
        return o.kind != FGP_OBJ_PLAYER && (o.flags & FGP_OF_HAS_DEFAULT_ACTION);
    case Set::Targets:
        return target_group(o) >= 0;
    }
    return false;
}

std::vector<fgp_object> select(const std::vector<fgp_object> &all, Set s) {
    std::vector<fgp_object> out;
    for (const fgp_object &o : all)
        if (in_set(o, s))
            out.push_back(o);
    if (s == Set::Targets)
        std::stable_sort(out.begin(), out.end(), [](const fgp_object &a, const fgp_object &b) {
            const int ga = target_group(a), gb = target_group(b);
            if (ga != gb)
                return ga < gb;
            return by_distance(a, b);
        });
    return out;
}

std::vector<fgp_object> candidates(Ctx &ctx, Set s) {
    CandidatesState *st = state(ctx);
    if (!st)
        return {};
    if (s == Set::All)
        return st->all;
    std::vector<fgp_object> out = select(st->all, s);
    fgp_object g;
    if (s == Set::Targets && combat::ground(ctx, &g))
        out.push_back(g);
    return out;
}

bool refresh(Ctx &ctx) {
    CandidatesState *s = state(ctx);
    return s && enumerate(ctx, *s);
}

bool revalidate(Ctx &ctx, fgp_handle h, fgp_object *out) {
    if (h == combat::kGroundHandle)
        return combat::ground(ctx, out);
    CandidatesState *s = state(ctx);
    fgp_object fresh;
    std::memset(&fresh, 0, sizeof fresh);
    const bool ok = h != FGP_HANDLE_NONE && on_map(ctx) && ctx.host.query_object &&
                    ctx.host.query_object(ctx.host.user, h, &fresh) &&
                    (fresh.flags & FGP_OF_ON_SCREEN);
    if (s) {
        auto it = std::find_if(s->all.begin(), s->all.end(),
                               [h](const fgp_object &o) { return o.handle == h; });
        if (it != s->all.end()) {
            if (ok)
                *it = fresh;
            else
                s->all.erase(it);
        }
        if (!ok)
            drop_highlight(ctx, *s, h);
    }
    if (ok && out)
        *out = fresh;
    return ok;
}

void highlight(Ctx &ctx, fgp_handle h, int32_t style) {
    CandidatesState *s = state(ctx);
    if (!s || h == FGP_HANDLE_NONE || h == combat::kGroundHandle)
        return; /* the Ground pseudo-candidate has no outline */
    if (style == FGP_HL_NONE) {
        drop_highlight(ctx, *s, h);
        return;
    }
    auto it = s->highlights.find(h);
    if (it != s->highlights.end() && it->second == style)
        return;
    if (ctx.host.set_object_highlight)
        ctx.host.set_object_highlight(ctx.host.user, h, style);
    s->highlights[h] = style;
}

int32_t highlight_of(Ctx &ctx, fgp_handle h) {
    CandidatesState *s = state(ctx);
    if (!s)
        return FGP_HL_NONE;
    auto it = s->highlights.find(h);
    return it == s->highlights.end() ? FGP_HL_NONE : it->second;
}

uint64_t enum_count(Ctx &ctx) {
    CandidatesState *s = state(ctx);
    return s ? s->enums : 0;
}

uint64_t revalidation_count(Ctx &ctx) {
    CandidatesState *s = state(ctx);
    return s ? s->revalidations : 0;
}

const char *kind_name(uint32_t kind) {
    switch (kind) {
    case FGP_OBJ_CRITTER:
        return "critter";
    case FGP_OBJ_ITEM:
        return "item";
    case FGP_OBJ_CONTAINER:
        return "container";
    case FGP_OBJ_DOOR:
        return "door";
    case FGP_OBJ_SCENERY_USABLE:
        return "scenery";
    case FGP_OBJ_EXIT_GRID:
        return "exit_grid";
    case FGP_OBJ_PLAYER:
        return "player";
    default:
        return "unknown";
    }
}

namespace {
const struct {
    uint32_t bit;
    const char *name;
} kFlagNames[] = {
    {FGP_OF_HOSTILE, "hostile"},         {FGP_OF_DEAD, "dead"},
    {FGP_OF_KNOCKED_OUT, "knocked_out"}, {FGP_OF_PARTY, "party"},
    {FGP_OF_HAS_LOOT, "has_loot"},       {FGP_OF_LOCKED, "locked"},
    {FGP_OF_IN_LOS, "in_los"},           {FGP_OF_ON_SCREEN, "on_screen"},
    {FGP_OF_CAN_TALK, "can_talk"},       {FGP_OF_IN_RANGE, "in_range"},
    {FGP_OF_NEUTRAL, "neutral"},         {FGP_OF_HAS_DEFAULT_ACTION, "has_default_action"},
    {FGP_OF_SCRIPTED, "scripted"},
};
} // namespace

void add_flag_names(cJSON *array, uint32_t flags) {
    for (const auto &f : kFlagNames)
        if (flags & f.bit)
            cJSON_AddItemToArray(array, cJSON_CreateString(f.name));
}

uint32_t flag_from_name(const char *name) {
    for (const auto &f : kFlagNames)
        if (std::strcmp(f.name, name) == 0)
            return f.bit;
    return 0;
}

uint32_t kind_from_name(const char *name) {
    const uint32_t kinds[] = {FGP_OBJ_CRITTER, FGP_OBJ_ITEM,           FGP_OBJ_CONTAINER,
                              FGP_OBJ_DOOR,    FGP_OBJ_SCENERY_USABLE, FGP_OBJ_EXIT_GRID,
                              FGP_OBJ_PLAYER};
    for (uint32_t k : kinds)
        if (std::strcmp(kind_name(k), name) == 0)
            return k;
    return 0;
}

} // namespace world
} // namespace fgp

extern const fgp::Module fgp_module_candidates = {"candidates",
                                                  fgp::world::c_init,
                                                  nullptr,
                                                  fgp::world::c_tick,
                                                  nullptr,
                                                  nullptr,
                                                  nullptr,
                                                  fgp::world::c_dump,
                                                  fgp::world::c_shutdown};

extern "C" int fgp_debug_dump_scene(fgp_ctx *ctx, char **json) {
    using namespace fgp::world;
    if (json)
        *json = nullptr;
    if (!ctx || !json)
        return FGP_E_INVALID_ARG;
    fgp::Ctx &c = *ctx;
    CandidatesState *s = state(c);
    if (!s || !c.host.enum_objects)
        return fgp::fail(c, FGP_E_UNSUPPORTED,
                         "fgp_debug_dump_scene: no world objects (no candidates module or no "
                         "enum_objects callback)");
    if (on_map(c))
        enumerate(c, *s); /* the dump shows the scene as it is now */
    const fgp_host_state &hs = c.host_state;

    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "format", "fgp-scene");
    cJSON_AddNumberToObject(root, "version", 1);
    cJSON_AddStringToObject(root, "profile", c.profile.c_str());
    cJSON_AddNumberToObject(root, "tick", static_cast<double>(c.tick_count));
    cJSON_AddBoolToObject(root, "on_map", on_map(c));
    cJSON_AddNumberToObject(root, "map_generation", hs.map_generation);
    cJSON *screen = cJSON_AddObjectToObject(root, "screen");
    cJSON_AddNumberToObject(screen, "w", hs.screen_w);
    cJSON_AddNumberToObject(screen, "h", hs.screen_h);
    cJSON *player = cJSON_AddObjectToObject(root, "player");
    cJSON_AddNumberToObject(player, "tile", hs.player_tile);
    cJSON_AddNumberToObject(player, "x", hs.player_x);
    cJSON_AddNumberToObject(player, "y", hs.player_y);
    cJSON_AddNumberToObject(player, "flags", hs.player_flags);
    fgp_object self;
    if (player_object(c, &self))
        cJSON_AddItemToObject(player, "rect", rect_json(self.sprite_rect));
    cJSON_AddNumberToObject(root, "camera_center_tile", hs.camera_center_tile);
    cJSON_AddBoolToObject(root, "in_combat", hs.ap >= 0);

    cJSON *arr = cJSON_AddArrayToObject(root, "candidates");
    for (const fgp_object &o : s->all) {
        cJSON *e = cJSON_CreateObject();
        cJSON_AddStringToObject(e, "handle", handle_text(o.handle).c_str());
        cJSON_AddStringToObject(e, "kind", kind_name(o.kind));
        cJSON_AddStringToObject(e, "name",
                                std::string(o.name, strnlen(o.name, sizeof o.name)).c_str());
        cJSON *hot = cJSON_AddObjectToObject(e, "hot");
        cJSON_AddNumberToObject(hot, "x", o.hot_x);
        cJSON_AddNumberToObject(hot, "y", o.hot_y);
        cJSON_AddItemToObject(e, "rect", rect_json(o.sprite_rect));
        cJSON_AddNumberToObject(e, "tile", o.tile);
        cJSON_AddNumberToObject(e, "hex_distance", o.hex_distance);
        add_flag_names(cJSON_AddArrayToObject(e, "flags"), o.flags);
        cJSON *sets = cJSON_AddArrayToObject(e, "sets");
        for (Set st : {Set::Interactable, Set::Targets})
            if (in_set(o, st))
                cJSON_AddItemToArray(sets, cJSON_CreateString(set_name(st)));
        cJSON_AddItemToArray(arr, e);
    }
    for (Set st : {Set::Interactable, Set::Targets}) {
        cJSON *order = cJSON_AddArrayToObject(root, (std::string(set_name(st)) + "_order").c_str());
        for (const fgp_object &o : select(s->all, st))
            cJSON_AddItemToArray(order, cJSON_CreateString(handle_text(o.handle).c_str()));
    }

    char *text = cJSON_Print(root);
    cJSON_Delete(root);
    if (!text)
        return fgp::fail(c, FGP_E_NO_MEMORY, "fgp_debug_dump_scene: out of memory");
    const size_t len = std::strlen(text);
    char *copy = static_cast<char *>(std::malloc(len + 1));
    if (copy)
        std::memcpy(copy, text, len + 1);
    cJSON_free(text);
    if (!copy)
        return fgp::fail(c, FGP_E_NO_MEMORY, "fgp_debug_dump_scene: out of memory");
    *json = copy;
    return FGP_OK;
}
