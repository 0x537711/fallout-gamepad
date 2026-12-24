/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Combat destination hex. See dest.h. */

#include "world/dest.h"

#include "context/context.h"
#include "input/bindings.h"
#include "pointer/arbiter.h"
#include "pointer/driver.h"
#include "tuning/report.h"
#include "tuning/tunables.h"
#include "world/camera.h"
#include "world/geometry.h"
#include "world/hexgrid.h"
#include "world/lattice.h"
#include "world/walk.h"

#include "cJSON.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <new>
#include <string>
#include <unordered_map>

namespace fgp {
namespace world {
namespace dest {

namespace {

constexpr uint64_t kUsPerS = 1000000;

struct Tun {
    int sectors = -1, hysteresis = -1, step_rate = -1, repeat_delay = -1, skip = -1, query_hz = -1,
        nudge_px = -1, nudge_ms = -1;
};

struct Fence {
    bool pass = false;
    int32_t ap_cost = -1, len = 0;
};

enum class Clear : uint8_t {
    Cancel,
    Center,
    Walk,
    Moving,
    TurnEnd,
    MapChange,
    Mouse,
    Lapsed,
    Reset
};
constexpr int kClearCount = 9;
const char *clear_name(Clear c) {
    static const char *const kNames[] = {"cancel", "center",     "walk",   "moving", "turn_end",
                                         "map",    "mouse_mode", "lapsed", "reset"};
    return kNames[int(c)];
}

struct State {
    Lattice lat;
    bool lat_ok = false;
    Tun t;
    Measure m;
    uint64_t clears[kClearCount] = {};

    bool shown = false;
    int32_t tile = -1;
    Fence at; /* the fence answer for `tile` */

    /* stick */
    bool engaged = false;
    bool gated = true; /* the stick must pass through neutral first */
    int dir = -1;
    hexgrid::Stepper stepper;
    uint64_t next_step_us = 0;
    double defl = 0, stick_deg = 0;

    /* fence cache, valid for (player tile, ap, generation) */
    std::unordered_map<int32_t, Fence> cache;
    int32_t key_tile = -2, key_ap = -2;
    uint32_t key_gen = 0;

    uint32_t map_gen = 0;
    bool have_gen = false;
    uint32_t turn_gen = 0; /* context::turn_generation() at the last tick (B3) */

    /* display */
    bool cursor_shown = false; /* this module asked for the engine cursor */
    int32_t subject = -1;      /* the camera subject this module set last */
    uint64_t nudge_until_us = 0;
    int32_t nudge_dx = 0, nudge_dy = 0;

    /* claims of this tick */
    uint64_t claim_interact_tick = UINT64_MAX, claim_cancel_tick = UINT64_MAX;

    bool logged_disabled = false;
};

State *state(Ctx &ctx) {
    return module_state<State>(ctx, fgp_module_dest);
}

double tv(Ctx &ctx, int i) {
    return tunables::value(ctx, i);
}

void event(Ctx &ctx, const char *what, int32_t tile, const char *extra = nullptr) {
    char buf[256];
    std::snprintf(buf, sizeof buf, "{\"event\":\"dest\",\"what\":\"%s\",\"tile\":%d%s%s}", what,
                  static_cast<int>(tile), extra ? "," : "", extra ? extra : "");
    emit_event(ctx, buf);
}

bool in_turn(Ctx &ctx) {
    const fgp_host_state &hs = ctx.host_state;
    if (hs.player_tile < 0 || hs.screen_tag != nullptr)
        return false;
    return std::strcmp(context::id_of(ctx, context::base(ctx)), "combat.turn") == 0;
}

void hide_cursor(Ctx &ctx, State &s) {
    if (!s.cursor_shown)
        return;
    s.cursor_shown = false;
    if (ctx.host.set_engine_cursor && pointer::input_mode(ctx) == pointer::InputMode::Pad)
        ctx.host.set_engine_cursor(ctx.host.user, 0, FGP_CURSOR_MOVE);
}

void clear(Ctx &ctx, State &s, Clear why) {
    s.engaged = false;
    s.gated = true;
    if (!s.shown)
        return;
    s.shown = false;
    const int32_t t = s.tile;
    s.tile = -1;
    s.clears[int(why)]++;
    s.nudge_until_us = 0;
    hide_cursor(ctx, s);
    char extra[48];
    std::snprintf(extra, sizeof extra, "\"why\":\"%s\"", clear_name(why));
    event(ctx, "clear", t, extra);
}

/* ---- the fence ---- */

void check_key(Ctx &ctx, State &s) {
    const fgp_host_state &hs = ctx.host_state;
    if (s.key_tile != hs.player_tile || s.key_ap != hs.ap || s.key_gen != hs.map_generation) {
        s.cache.clear();
        s.key_tile = hs.player_tile;
        s.key_ap = hs.ap;
        s.key_gen = hs.map_generation;
    }
}

Fence fence(Ctx &ctx, State &s, int32_t tile, int32_t *queries) {
    check_key(ctx, s);
    const fgp_host_state &hs = ctx.host_state;
    Fence f;
    if (tile == hs.player_tile) {
        f.pass = true;
        f.ap_cost = 0;
        return f;
    }
    auto it = s.cache.find(tile);
    if (it != s.cache.end()) {
        s.m.cache_hits++;
        return it->second;
    }
    fgp_tile_info ti;
    std::memset(&ti, 0, sizeof ti);
    s.m.tile_queries++;
    const bool tile_ok = tile >= 0 && ctx.host.query_tile(ctx.host.user, tile, &ti) == 1 &&
                         ti.valid && ti.walkable && ti.in_scroll_bounds;
    if (tile_ok) {
        fgp_path p;
        std::memset(&p, 0, sizeof p);
        s.m.path_queries++;
        ++*queries;
        if (ctx.host.query_path(ctx.host.user, tile, &p) == 1 && p.reachable && p.length > 0) {
            f.len = p.length;
            f.ap_cost = p.ap_cost;
            f.pass = p.ap_cost < 0 || hs.ap < 0 || p.ap_cost <= hs.ap;
        }
    }
    s.cache[tile] = f;
    return f;
}

/* ---- stepping ---- */

void show_on_player(Ctx &ctx, State &s) {
    s.shown = true;
    s.tile = ctx.host_state.player_tile;
    s.at = Fence();
    s.at.pass = true;
    s.at.ap_cost = 0;
    event(ctx, "show", s.tile);
}

/* One step in the stepper's direction, with skip-over. Returns the path queries it made. */
int32_t step(Ctx &ctx, State &s, uint64_t now) {
    int32_t queries = 0;
    const hexgrid::Stepper before = s.stepper;
    const LatticeStep first = s.stepper.peek(s.lat);
    const int skip = std::max(0, int(std::lround(tv(ctx, s.t.skip))));
    int32_t cur = s.tile;
    for (int k = 0; k <= skip; ++k) {
        cur = hexgrid::neighbour(ctx, cur, s.stepper.next(s.lat));
        if (cur < 0)
            break;
        const Fence f = fence(ctx, s, cur, &queries);
        if (f.pass) {
            s.tile = cur;
            s.at = f;
            s.m.steps++;
            s.m.skipped += uint64_t(k);
            char extra[96];
            std::snprintf(extra, sizeof extra,
                          "\"dir\":\"%s\",\"skipped\":%d,\"ap_cost\":%d,\"queries\":%d",
                          s.lat.directions[size_t(s.dir)].name.c_str(), k,
                          static_cast<int>(f.ap_cost), static_cast<int>(queries));
            event(ctx, "step", cur, extra);
            s.m.max_queries_per_step = std::max(s.m.max_queries_per_step, queries);
            return queries;
        }
    }
    /* refused: the destination stays, the alternation does not advance */
    s.stepper = before;
    s.m.refused++;
    s.m.max_queries_per_step = std::max(s.m.max_queries_per_step, queries);
    const double len = std::hypot(double(first.dx), double(first.dy));
    const double px = tv(ctx, s.t.nudge_px);
    s.nudge_dx = len > 0 ? int32_t(std::lround(px * first.dx / len)) : 0;
    s.nudge_dy = len > 0 ? int32_t(std::lround(px * first.dy / len)) : 0;
    s.nudge_until_us = now + uint64_t(tv(ctx, s.t.nudge_ms) * kUsPerMs);
    char extra[64];
    std::snprintf(extra, sizeof extra, "\"dir\":\"%s\",\"queries\":%d",
                  s.lat.directions[size_t(s.dir)].name.c_str(), static_cast<int>(queries));
    event(ctx, "refuse", s.tile, extra);
    emit_event(ctx, "{\"event\":\"bump\",\"module\":\"dest\",\"why\":\"fence\"}");
    report::add(ctx, "dest", "refused", 1);
    return queries;
}

/* Time to the next repeat after a step that made `queries` path queries. */
uint64_t repeat_interval_us(Ctx &ctx, State &s, int32_t queries) {
    const double rate = tv(ctx, s.t.step_rate) * s.defl;
    double us = rate > 0 ? double(kUsPerS) / rate : tv(ctx, s.t.repeat_delay) * kUsPerMs;
    const double hz = tv(ctx, s.t.query_hz);
    if (hz > 0 && queries > 0)
        us = std::max(us, double(queries) * double(kUsPerS) / hz);
    return uint64_t(us);
}

void handle_actions(Ctx &ctx, State &s) {
    for (const bindings::ActionEvent &e : bindings::actions(ctx)) {
        if (!e.action)
            continue;
        const std::string &n = e.action->name;
        const bool trig = e.phase == bindings::Phase::Press || e.phase == bindings::Phase::Tap;
        if (!trig)
            continue;
        if (n == "world.interact" && s.shown) {
            s.claim_interact_tick = ctx.tick_count;
            const int32_t t = s.tile;
            const Fence at = s.at;
            if (t != ctx.host_state.player_tile && ctx.host.perform) {
                fgp_command c;
                std::memset(&c, 0, sizeof c);
                c.struct_size = sizeof c;
                c.type = FGP_CMD_MOVE_TO_TILE;
                c.target = FGP_HANDLE_NONE;
                c.arg = t;
                /* walk unless the game's Running preference is on (walk.run_source =
                 * game_pref), as a mouse click (game_mouse.cc:1081-1093); never while the host
                 * clears FGP_PF_CAN_RUN. The AP budget is the same either way. */
                c.arg2 =
                    (walk::pref_run(ctx) && (ctx.host_state.player_flags & FGP_PF_CAN_RUN)) ? 1 : 0;
                c.phases = FGP_PHASE_COMBAT_TURN;
                c.map_generation = ctx.host_state.map_generation;
                if (bindings::enqueue(ctx, c)) {
                    s.m.commits++;
                    char extra[64];
                    std::snprintf(extra, sizeof extra, "\"ap_cost\":%d,\"ap\":%d,\"path_len\":%d",
                                  static_cast<int>(at.ap_cost), static_cast<int>(ctx.host_state.ap),
                                  static_cast<int>(at.len));
                    event(ctx, "walk", t, extra);
                    report::add(ctx, "dest", "walks", 1);
                }
            }
            clear(ctx, s, Clear::Walk);
        } else if (n == "world.cancel" && s.shown) {
            s.claim_cancel_tick = ctx.tick_count;
            clear(ctx, s, Clear::Cancel);
        } else if (n == "camera.center" && s.shown) {
            clear(ctx, s, Clear::Center);
        }
    }
}

void handle_stick(Ctx &ctx, State &s, uint64_t now) {
    float sx = 0, sy = 0;
    const bool has = bindings::stick(ctx, bindings::Role::Dest, &sx, &sy);
    const double defl = has ? std::min(1.0, std::hypot(double(sx), double(sy))) : 0;
    if (defl <= 0) {
        s.engaged = false;
        s.gated = false;
        return;
    }
    if (s.gated || (ctx.host_state.player_flags & FGP_PF_MOVING))
        return;
    s.defl = defl;
    s.stick_deg = hexgrid::stick_deg(sx, sy);
    const hexgrid::Sectors mode =
        hexgrid::sectors_from_index(int(std::lround(tv(ctx, s.t.sectors))));
    const int d = hexgrid::direction_for(s.lat, mode, s.stick_deg, s.engaged ? s.dir : -1,
                                         tv(ctx, s.t.hysteresis));
    if (d < 0)
        return;
    const uint64_t delay = uint64_t(tv(ctx, s.t.repeat_delay) * kUsPerMs);
    if (!s.engaged || d != s.dir) {
        s.engaged = true;
        s.dir = d;
        s.stepper.start(s.lat, d, s.stick_deg);
        if (!s.shown)
            show_on_player(ctx, s);
        const int32_t q = step(ctx, s, now);
        s.next_step_us = now + std::max(delay, repeat_interval_us(ctx, s, q));
        return;
    }
    if (now >= s.next_step_us) {
        const int32_t q = step(ctx, s, now);
        s.next_step_us = now + repeat_interval_us(ctx, s, q);
    }
}

/* Re-check the shown destination when the player's tile, AP or the map changed. */
void revalidate(Ctx &ctx, State &s) {
    if (!s.shown)
        return;
    const fgp_host_state &hs = ctx.host_state;
    if (s.key_tile == hs.player_tile && s.key_ap == hs.ap && s.key_gen == hs.map_generation)
        return;
    int32_t q = 0;
    const Fence f = fence(ctx, s, s.tile, &q);
    if (!f.pass) {
        clear(ctx, s, Clear::Lapsed);
        return;
    }
    s.at = f;
}

/* View test for the pointer: the hex centre inside the screen and above the bottom of the iso
 * view (twice the camera centre's y, as camera.cc derives it). */
bool in_view(Ctx &ctx, int32_t x, int32_t y) {
    const fgp_host_state &hs = ctx.host_state;
    int32_t bottom = hs.screen_h;
    if (hs.camera_center_tile >= 0) {
        fgp_tile_info c;
        std::memset(&c, 0, sizeof c);
        if (ctx.host.query_tile(ctx.host.user, hs.camera_center_tile, &c) == 1 && c.valid)
            bottom = std::min(bottom, c.y + c.y);
    }
    return x >= 0 && y >= 0 && x < hs.screen_w && y < bottom;
}

void display(Ctx &ctx, State &s) {
    /* only on a change: the camera's subject is not ours to reset every tick */
    const int32_t subject = s.shown ? s.tile : -1;
    if (subject != s.subject) {
        s.subject = subject;
        camera::set_subject_tile(ctx, subject);
    }
    if (!s.shown) {
        hide_cursor(ctx, s);
        return;
    }
    fgp_tile_info ti;
    std::memset(&ti, 0, sizeof ti);
    const bool ok = ctx.host.query_tile(ctx.host.user, s.tile, &ti) == 1 && ti.valid;
    if (!ok || !in_view(ctx, ti.x, ti.y) || !ctx.host.set_engine_cursor) {
        hide_cursor(ctx, s);
        return;
    }
    pointer::place(ctx, ti.x, ti.y, pointer::Space::World);
    const fgp_host_state &hs = ctx.host_state;
    if (!s.cursor_shown || hs.cursor_hidden || hs.cursor_mode != FGP_CURSOR_MOVE) {
        ctx.host.set_engine_cursor(ctx.host.user, 1, FGP_CURSOR_MOVE);
        s.cursor_shown = true;
    }
}

/* ---- module ---- */

bool d_init(Ctx &ctx, void **out) {
    State *s = new (std::nothrow) State();
    if (!s)
        return false;
    std::string err;
    s->lat_ok = load_lattice(ctx.profile.c_str(), &s->lat, &err);
    if (!s->lat_ok)
        logf(ctx, FGP_LOG_INFO, "dest: no hex lattice (%s); the combat destination is off",
             err.c_str());
    *out = s;
    return true;
}

void d_start(Ctx &ctx, void *p) {
    State &s = *static_cast<State *>(p);
    Tun &t = s.t;
    t.sectors = tunables::find(ctx, "dest.sectors");
    t.hysteresis = tunables::find(ctx, "dest.sector_hysteresis_deg");
    t.step_rate = tunables::find(ctx, "dest.step_rate");
    t.repeat_delay = tunables::find(ctx, "dest.repeat_delay_ms");
    t.skip = tunables::find(ctx, "dest.skip_hexes");
    t.query_hz = tunables::find(ctx, "path.query_hz");
    t.nudge_px = tunables::find(ctx, "dest.bump_nudge_px");
    t.nudge_ms = tunables::find(ctx, "dest.bump_nudge_ms");
    const int all[] = {t.sectors, t.hysteresis, t.step_rate, t.repeat_delay,
                       t.skip,    t.query_hz,   t.nudge_px,  t.nudge_ms};
    for (int i : all)
        if (i < 0) {
            logf(ctx, FGP_LOG_WARN,
                 "dest: a dest.* tunable is not declared; the destination is off");
            s.lat_ok = false;
            break;
        }
}

void d_tick(Ctx &ctx, void *p, uint64_t now) {
    State &s = *static_cast<State *>(p);
    const fgp_host_state &hs = ctx.host_state;
    const bool usable = s.lat_ok && ctx.host.query_tile && ctx.host.screen_to_tile &&
                        ctx.host.query_path && ctx.host.perform;
    if (!usable) {
        if (!s.logged_disabled && in_turn(ctx)) {
            s.logged_disabled = true;
            logf(ctx, FGP_LOG_INFO,
                 "dest: unavailable (lattice or query_tile/screen_to_tile/query_path missing)");
        }
        return;
    }
    if (s.have_gen && hs.map_generation != s.map_gen)
        clear(ctx, s, Clear::MapChange);
    s.map_gen = hs.map_generation;
    s.have_gen = true;

    if (const uint32_t tg = context::turn_generation(ctx); tg != s.turn_gen) {
        /* B3: the player's turn ended since the last tick (no tick runs during the other
           turns): the turn-end clear, then this tick goes on as the new turn's first */
        s.turn_gen = tg;
        clear(ctx, s, Clear::TurnEnd);
    }
    if (!in_turn(ctx)) {
        clear(ctx, s, Clear::TurnEnd);
        display(ctx, s);
        return;
    }
    if (pointer::input_mode(ctx) == pointer::InputMode::Mouse) {
        clear(ctx, s, Clear::Mouse);
        s.gated = false; /* the next push of the stick is pad input again */
        display(ctx, s);
        return;
    }
    handle_actions(ctx, s);
    if (s.shown && (hs.player_flags & FGP_PF_MOVING))
        clear(ctx, s, Clear::Moving);
    revalidate(ctx, s);
    handle_stick(ctx, s, now);
    if (now >= s.nudge_until_us)
        s.nudge_dx = s.nudge_dy = 0;
    display(ctx, s);
}

void d_reset(Ctx &ctx, void *p, ResetReason why) {
    State &s = *static_cast<State *>(p);
    /* Overlays (LT look, LB browse, the hold-A wheel) change the context chain but keep the
       destination; the base-context check in tick clears it at the end of the turn (also when
       combat.release_on_turn_change releases at the turn boundary, F1). */
    if (why == ResetReason::ContextChange || why == ResetReason::MapChange ||
        why == ResetReason::TurnBoundary)
        return;
    clear(ctx, s, Clear::Reset);
    display(ctx, s);
}

void d_dump(Ctx &ctx, void *p, cJSON *obj) {
    State &s = *static_cast<State *>(p);
    cJSON_AddBoolToObject(obj, "shown", s.shown);
    cJSON_AddNumberToObject(obj, "tile", s.tile);
    cJSON_AddNumberToObject(obj, "ap_cost", s.shown ? s.at.ap_cost : -1);
    cJSON_AddNumberToObject(obj, "path_len", s.shown ? s.at.len : 0);
    cJSON_AddStringToObject(obj, "dir",
                            s.dir >= 0 && size_t(s.dir) < s.lat.directions.size()
                                ? s.lat.directions[size_t(s.dir)].name.c_str()
                                : "");
    cJSON_AddBoolToObject(obj, "engaged", s.engaged);
    cJSON_AddBoolToObject(obj, "gated", s.gated);
    cJSON_AddBoolToObject(obj, "cursor", s.cursor_shown);
    cJSON_AddBoolToObject(obj, "in_turn", in_turn(ctx));
    cJSON *n = cJSON_AddObjectToObject(obj, "nudge");
    cJSON_AddNumberToObject(n, "dx", s.nudge_dx);
    cJSON_AddNumberToObject(n, "dy", s.nudge_dy);
    cJSON *m = cJSON_AddObjectToObject(obj, "measure");
    cJSON_AddNumberToObject(m, "steps", double(s.m.steps));
    cJSON_AddNumberToObject(m, "refused", double(s.m.refused));
    cJSON_AddNumberToObject(m, "skipped", double(s.m.skipped));
    cJSON_AddNumberToObject(m, "path_queries", double(s.m.path_queries));
    cJSON_AddNumberToObject(m, "tile_queries", double(s.m.tile_queries));
    cJSON_AddNumberToObject(m, "cache_hits", double(s.m.cache_hits));
    cJSON_AddNumberToObject(m, "max_queries_per_step", s.m.max_queries_per_step);
    cJSON_AddNumberToObject(m, "commits", double(s.m.commits));
    cJSON *c = cJSON_AddObjectToObject(m, "clears");
    for (int i = 0; i < kClearCount; ++i)
        cJSON_AddNumberToObject(c, clear_name(Clear(i)), double(s.clears[i]));
}

void d_shutdown(Ctx &, void *p) {
    delete static_cast<State *>(p);
}

} // namespace

Info info(Ctx &ctx) {
    Info out;
    State *s = state(ctx);
    if (!s || !s->shown)
        return out;
    out.shown = true;
    out.tile = s->tile;
    out.ap_cost = s->at.ap_cost;
    out.path_len = s->at.len;
    out.nudge_dx = s->nudge_dx;
    out.nudge_dy = s->nudge_dy;
    out.cursor = s->cursor_shown;
    fgp_tile_info ti;
    std::memset(&ti, 0, sizeof ti);
    if (ctx.host.query_tile && ctx.host.query_tile(ctx.host.user, s->tile, &ti) == 1 && ti.valid) {
        out.x = ti.x;
        out.y = ti.y;
    }
    return out;
}

bool claimed(Ctx &ctx, const char *action) {
    State *s = state(ctx);
    if (!s || !action)
        return false;
    if (!std::strcmp(action, "world.interact"))
        return s->claim_interact_tick == ctx.tick_count;
    if (!std::strcmp(action, "world.cancel"))
        return s->claim_cancel_tick == ctx.tick_count;
    return false;
}

const Measure &measure(Ctx &ctx) {
    static const Measure kEmpty;
    State *s = state(ctx);
    return s ? s->m : kEmpty;
}

} // namespace dest
} // namespace world
} // namespace fgp

extern const fgp::Module fgp_module_dest = {"dest",
                                            fgp::world::dest::d_init,
                                            fgp::world::dest::d_start,
                                            fgp::world::dest::d_tick,
                                            nullptr,
                                            nullptr,
                                            fgp::world::dest::d_reset,
                                            fgp::world::dest::d_dump,
                                            fgp::world::dest::d_shutdown};
