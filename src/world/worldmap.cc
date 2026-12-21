/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#include "world/worldmap.h"

#include "cJSON.h"
#include "context/context.h"
#include "focus/runtime.h"
#include "input/bindings.h"
#include "overlay/drawlist.h"
#include "overlay/hud.h"
#include "tuning/tunables.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <new>
#include <string>

extern const fgp::Module fgp_module_worldmap;

namespace fgp {
namespace world {
namespace worldmap {

/* ---- pure helpers ---- */

Point steer_target(Point party, double ax, double ay, double lookahead, int32_t w, int32_t h,
                   bool *clamped) {
    const double len = std::hypot(ax, ay);
    Point t = party;
    if (len > 0) {
        t.x = party.x + ax / len * lookahead;
        t.y = party.y + ay / len * lookahead;
    }
    bool c = false;
    if (w > 0 && h > 0) {
        const Point raw = t;
        t.x = std::min(std::max(t.x, 0.0), double(w - 1));
        t.y = std::min(std::max(t.y, 0.0), double(h - 1));
        c = raw.x != t.x || raw.y != t.y;
    }
    if (clamped)
        *clamped = c;
    return t;
}

std::vector<int32_t> place_order(const std::vector<fgp_map_point> &pts, Point party) {
    std::vector<const fgp_map_point *> v;
    v.reserve(pts.size());
    for (const fgp_map_point &p : pts)
        v.push_back(&p);
    auto d2 = [&party](const fgp_map_point *p) {
        const double dx = p->x - party.x, dy = p->y - party.y;
        return dx * dx + dy * dy;
    };
    std::stable_sort(v.begin(), v.end(), [&](const fgp_map_point *a, const fgp_map_point *b) {
        const double da = d2(a), db = d2(b);
        if (da != db)
            return da < db;
        return a->id < b->id;
    });
    std::vector<int32_t> ids;
    ids.reserve(v.size());
    for (const fgp_map_point *p : v)
        ids.push_back(p->id);
    return ids;
}

double angle_diff_deg(double a_rad, double b_rad) {
    const double pi = std::acos(-1.0);
    const double d = std::fabs(std::remainder(a_rad - b_rad, pi + pi));
    return d / pi * 180.0;
}

namespace {

constexpr uint64_t kUsPerMs = 1000;
constexpr int kFullCircleMdeg = 360000;
constexpr size_t kPointsGuess = 64; /* enum_map_points buffer; grown when the host has more */
/* Measurement window for the stuck and runaway counters (a mechanical check, not feel). */
constexpr uint64_t kStuckUs = 1000000;

enum class Source { None, Step, List, Settle };

const char *source_name(Source s) {
    switch (s) {
    case Source::Step:
        return "step";
    case Source::List:
        return "list";
    case Source::Settle:
        return "settle";
    default:
        return "none";
    }
}

struct State {
    bool active = false;
    fgp_worldmap_info wm{};
    std::vector<fgp_map_point> pts;

    /* steering */
    bool engaged = false;
    bool issued = false;
    bool clamped = false;
    double last_angle = 0;
    Point last_target;
    uint64_t last_issue_us = 0;
    Point steer_start;
    uint64_t engage_us = 0;
    double steer_dx = 0, steer_dy = 0;

    /* the chosen place */
    int32_t chosen = -1;
    Source source = Source::None;
    int32_t travel_to = -1;
    bool travel_seen = false; /* the host has reported the A travel under way */
    uint64_t travel_us = 0;
    bool settle_pending = false;

    /* stepping */
    std::vector<int32_t> order;
    uint64_t order_until_us = 0;
    Point order_party;

    /* list sync */
    int32_t synced = -1;
    bool on_button = false;    /* the D-pad's ↑/↓ left the list focus on a non-place button */
    bool list_follow = false;  /* the list's ↑/↓ chose last: its focus row stays the choice */
    int32_t sync_pending = -1; /* place whose row is being scrolled into view */
    int scrolls = 0;           /* scroll requests made to bring a row into view */

    /* counters */
    int issues = 0, stops = 0, enters = 0, travels = 0, steps = 0, list_choices = 0;
    int settles = 0, town = 0;

    /* measurement */
    bool have_pos = false;
    int32_t last_x = 0, last_y = 0;
    uint64_t last_move_us = 0;
    bool was_off = false;
    int off_map = 0;
    bool stuck_counted = false;
    int stuck = 0;
    bool watch_runaway = false;
    uint64_t release_us = 0;
    int runaway = 0;

    /* drawing */
    int drawn_cmds = 0;
};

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

const fgp_map_point *find_point(const State &s, int32_t id) {
    for (const fgp_map_point &p : s.pts)
        if (p.id == id)
            return &p;
    return nullptr;
}

const fgp_map_point *current_point(const State &s) {
    for (const fgp_map_point &p : s.pts)
        if (p.flags & FGP_MP_CURRENT)
            return &p;
    return nullptr;
}

Point party(const State &s) {
    Point p;
    p.x = s.wm.party_x;
    p.y = s.wm.party_y;
    return p;
}

fgp_command make(Ctx &ctx, int32_t type, int32_t a, int32_t b) {
    fgp_command c;
    std::memset(&c, 0, sizeof c);
    c.struct_size = sizeof c;
    c.type = type;
    c.target = FGP_HANDLE_NONE;
    c.arg = a;
    c.arg2 = b;
    c.phases = FGP_PHASE_WORLDMAP;
    c.map_generation = ctx.host_state.map_generation;
    return c;
}

void travel(Ctx &ctx, int32_t x, int32_t y) {
    bindings::enqueue(ctx, make(ctx, FGP_CMD_WORLDMAP_TRAVEL, x, y));
}

void stop(Ctx &ctx, State &s) {
    bindings::enqueue(ctx, make(ctx, FGP_CMD_STOP_MOVE, 0, 0));
    ++s.stops;
}

void enter(Ctx &ctx, State &s) {
    travel(ctx, s.wm.party_x, s.wm.party_y);
    ++s.enters;
}

void emit_choice(Ctx &ctx, const State &s) {
    const fgp_map_point *p = find_point(s, s.chosen);
    char buf[160];
    std::snprintf(buf, sizeof buf,
                  "{\"event\":\"worldmap\",\"what\":\"choose\",\"id\":%d,\"source\":\"%s\"}",
                  static_cast<int>(p ? p->id : -1), source_name(s.source));
    emit_event(ctx, buf);
}

void choose(Ctx &ctx, State &s, int32_t id, Source src) {
    if (id == s.chosen && src == s.source)
        return;
    s.chosen = id;
    s.source = id < 0 ? Source::None : src;
    emit_choice(ctx, s);
}

int32_t list_index(Ctx &ctx, int32_t id) {
    int32_t li = -1;
    if (!ctx.host.query_int || !ctx.host.query_int(ctx.host.user, "worldmap.list_index", id, &li))
        return -1;
    return li;
}

/* Move the location list's focus onto the row of place `id`. A row showing it gets the focus
 * (true). Otherwise, when the place is in the list but scrolled out of view, one scroll request
 * towards it (the list's own scroll control, as many line steps as the place lies beyond the
 * visible rows); the caller tries again once it is done. */
bool sync_list(Ctx &ctx, State &s, int32_t id) {
    focus::LiveView lv;
    if (!ctx.host.query_int || !focus::live_view(ctx, &lv) || !lv.screen || !lv.res)
        return false;
    int32_t lo = -1, hi = -1;
    const focus::Node *list = nullptr;
    for (const focus::Resolved &r : *lv.res) {
        if (r.item < 0 || r.node < 0 || size_t(r.node) >= lv.screen->nodes.size())
            continue;
        const focus::Node &n = lv.screen->nodes[size_t(r.node)];
        if (n.item_key.empty() || r.disabled)
            continue;
        int32_t v = -1;
        if (!ctx.host.query_int(ctx.host.user, n.item_key.c_str(), r.identity, &v))
            continue;
        if (v == id) {
            focus::request_focus(ctx, n.id.c_str(), r.item);
            s.synced = id;
            s.on_button = false;
            return true;
        }
        const int32_t li = list_index(ctx, v);
        if (li < 0)
            continue;
        list = &n;
        lo = lo < 0 ? li : std::min(lo, li);
        hi = std::max(hi, li);
    }
    const int32_t want = list_index(ctx, id);
    if (!list || want < 0 || (want >= lo && want <= hi))
        return false;
    const bool down = want > hi;
    if (focus::request_scroll(ctx, list->id.c_str(), down, down ? want - hi : lo - want))
        ++s.scrolls;
    return false;
}

/* Keep bringing the pending place's row into view until it has the focus; dropped when the
 * choice changes, the list cannot scroll further, or nothing scrolls. */
void sync_tick(Ctx &ctx, State &s) {
    if (s.sync_pending < 0)
        return;
    if (s.sync_pending != s.chosen) {
        s.sync_pending = -1;
        return;
    }
    const focus::ScrollState st = focus::scroll_state(ctx);
    if (st == focus::ScrollState::Busy)
        return;
    const int before = s.scrolls;
    if (st == focus::ScrollState::Failed || sync_list(ctx, s, s.sync_pending) ||
        s.scrolls == before)
        s.sync_pending = -1;
}

void sync_to(Ctx &ctx, State &s, int32_t id) {
    s.sync_pending = id;
    s.list_follow = false;
    const int before = s.scrolls;
    if (sync_list(ctx, s, id) || s.scrolls == before)
        s.sync_pending = -1;
}

/* The place the list focus is on (its row's item_key value, which the focus runtime keeps as
 * the item's identity), -1 when not on a place row. */
int32_t list_focus_place(Ctx &ctx, const State &s) {
    focus::FocusInfo fi;
    if (!focus::current(ctx, &fi) || !fi.screen || fi.item < 0 || fi.node < 0 ||
        size_t(fi.node) >= fi.screen->nodes.size())
        return -1;
    if (fi.screen->nodes[size_t(fi.node)].item_key.empty())
        return -1;
    return find_point(s, fi.identity) ? fi.identity : -1;
}

void step(Ctx &ctx, State &s, int dir) {
    if (s.pts.empty())
        return;
    const Point p = party(s);
    const double settle = tunables::get(ctx, "worldmap.settle_px", 0);
    const bool moved = std::hypot(p.x - s.order_party.x, p.y - s.order_party.y) > settle;
    bool stale = s.order.empty() || ctx.now_us > s.order_until_us || moved;
    if (!stale) {
        /* vanished places drop out, newcomers append */
        std::vector<int32_t> keep;
        for (int32_t id : s.order)
            if (find_point(s, id))
                keep.push_back(id);
        for (int32_t id : place_order(s.pts, p))
            if (std::find(keep.begin(), keep.end(), id) == keep.end())
                keep.push_back(id);
        s.order.swap(keep);
    } else {
        s.order = place_order(s.pts, p);
        s.order_party = p;
    }
    const int n = int(s.order.size());
    int pos = -1;
    for (int i = 0; i < n; ++i)
        if (s.order[size_t(i)] == s.chosen)
            pos = i;
    if (pos < 0)
        pos = dir > 0 ? 0 : n - 1;
    else
        pos = ((pos + dir) % n + n) % n;
    s.order_until_us =
        ctx.now_us + uint64_t(tunables::get(ctx, "cycle.freeze_ms", 0) * double(kUsPerMs));
    ++s.steps;
    choose(ctx, s, s.order[size_t(pos)], Source::Step);
    sync_to(ctx, s, s.chosen);
}

/* True when the focus is on a plain button of the panel that wears the worldmap.town (X)
 * badge, i.e. the graph's Town/World: ↓ past the list's last row lands there (UX §4.16). */
bool focus_on_x_button(Ctx &ctx) {
    focus::FocusInfo fi;
    if (!focus::current(ctx, &fi) || !fi.screen || fi.node < 0 ||
        size_t(fi.node) >= fi.screen->nodes.size())
        return false;
    const focus::Node &n = fi.screen->nodes[size_t(fi.node)];
    return n.item_key.empty() && n.glyph.always == "worldmap.town";
}

void town_world(Ctx &ctx, State &s) {
    std::string err;
    if (bindings::run_text(ctx, "key:t", &err))
        ++s.town;
}

void activate(Ctx &ctx, State &s) {
    if (s.wm.traveling && s.travel_to >= 0) {
        stop(ctx, s);
        s.travel_to = -1;
        return;
    }
    if (s.on_button && focus_on_x_button(ctx)) {
        town_world(ctx, s); /* A on Town/World, reached with the D-pad */
        return;
    }
    if (s.chosen < 0) {
        /* Nothing chosen yet, but the list's focus row (A badge) shows a place: A acts on it. */
        const int32_t id = list_focus_place(ctx, s);
        if (id >= 0) {
            ++s.list_choices;
            choose(ctx, s, id, Source::List);
            s.synced = id;
        }
    }
    if (const fgp_map_point *c = find_point(s, s.chosen)) {
        const bool here = (c->flags & FGP_MP_CURRENT) ||
                          (!s.wm.traveling && std::abs(c->x - s.wm.party_x) < kEnterRadius &&
                           std::abs(c->y - s.wm.party_y) < kEnterRadius);
        if (here) {
            if (!s.wm.traveling)
                enter(ctx, s);
            return;
        }
        travel(ctx, c->x, c->y);
        s.travel_to = c->id;
        s.travel_seen = false;
        s.travel_us = ctx.now_us;
        ++s.travels;
        return;
    }
    if (!s.wm.traveling && current_point(s))
        enter(ctx, s);
}

void steer(Ctx &ctx, State &s) {
    float sx = 0, sy = 0;
    const bool has = bindings::stick(ctx, bindings::Role::SteerParty, &sx, &sy);
    const double defl = has ? std::hypot(double(sx), double(sy)) : 0.0;
    const double engage = tunables::get(ctx, "stick.menu_engage", 1);
    const double release = tunables::get(ctx, "stick.menu_release", 0);
    const bool on = s.engaged ? defl >= release && defl > 0 : defl >= engage && defl > 0;
    const Point p = party(s);
    if (!on) {
        if (s.engaged) {
            s.engaged = false;
            stop(ctx, s);
            s.settle_pending = true;
            s.watch_runaway = true;
            s.release_us = ctx.now_us;
        }
        return;
    }
    if (!s.engaged) {
        s.engaged = true;
        s.issued = false;
        s.steer_start = p;
        s.engage_us = ctx.now_us;
        s.stuck_counted = false;
        s.watch_runaway = false;
        s.settle_pending = false;
        s.travel_to = -1;
        s.list_follow = false;
        choose(ctx, s, -1, Source::None);
    }
    s.steer_dx = p.x - s.steer_start.x;
    s.steer_dy = p.y - s.steer_start.y;
    const double angle = std::atan2(double(sy), double(sx));
    const double look = tunables::get(ctx, "worldmap.steer_lookahead_px", 0);
    bool clamped = false;
    const Point t = steer_target(p, sx, sy, look, s.wm.world_w, s.wm.world_h, &clamped);
    s.clamped = clamped;
    const double remaining = std::hypot(s.last_target.x - p.x, s.last_target.y - p.y);
    const bool want =
        !s.issued || !s.wm.traveling ||
        angle_diff_deg(angle, s.last_angle) > tunables::get(ctx, "worldmap.steer_reissue_deg", 0) ||
        remaining < look / 2;
    const uint64_t gap =
        uint64_t(tunables::get(ctx, "worldmap.steer_min_issue_ms", 0) * double(kUsPerMs));
    if (!want || (s.issued && ctx.now_us < s.last_issue_us + gap))
        return;
    const int32_t tx = int32_t(std::lround(t.x)), ty = int32_t(std::lround(t.y));
    if (std::abs(tx - s.wm.party_x) < kEnterRadius && std::abs(ty - s.wm.party_y) < kEnterRadius)
        return; /* against the edge: a destination this close would enter a location */
    if (s.issued && s.wm.traveling && tx == int32_t(std::lround(s.last_target.x)) &&
        ty == int32_t(std::lround(s.last_target.y)))
        return;
    travel(ctx, tx, ty);
    s.issued = true;
    s.last_angle = angle;
    s.last_target.x = tx;
    s.last_target.y = ty;
    s.last_issue_us = ctx.now_us;
    ++s.issues;
}

void measure(Ctx &ctx, State &s) {
    const int32_t x = s.wm.party_x, y = s.wm.party_y;
    const bool moved = s.have_pos && (x != s.last_x || y != s.last_y);
    if (!s.have_pos || moved) {
        s.last_move_us = ctx.now_us;
        s.stuck_counted = false;
    }
    s.have_pos = true;
    s.last_x = x;
    s.last_y = y;
    const bool off = s.wm.world_w > 0 && s.wm.world_h > 0 &&
                     (x < 0 || y < 0 || x >= s.wm.world_w || y >= s.wm.world_h);
    if (off && !s.was_off)
        ++s.off_map;
    s.was_off = off;
    if (s.engaged && s.issued && !s.clamped && !s.stuck_counted &&
        ctx.now_us >= std::max(s.last_move_us, s.engage_us) + kStuckUs) {
        ++s.stuck;
        s.stuck_counted = true;
    }
    if (s.watch_runaway && ctx.now_us >= s.release_us + kStuckUs) {
        if (moved && s.travel_to < 0) {
            ++s.runaway;
            s.watch_runaway = false;
        } else if (!s.wm.traveling) {
            s.watch_runaway = false;
        }
    }
}

void settle(Ctx &ctx, State &s) {
    if (s.travel_to >= 0) {
        if (s.wm.traveling) {
            s.travel_seen = true;
        } else if (s.travel_seen || ctx.now_us >= s.travel_us + kStuckUs) {
            /* arrived, stopped short, or refused: the place stays chosen, the next A enters it */
            s.travel_to = -1;
        }
    }
    if (!s.settle_pending || s.engaged || s.wm.traveling)
        return;
    s.settle_pending = false;
    const fgp_map_point *best = current_point(s);
    if (!best) {
        const double r = tunables::get(ctx, "worldmap.settle_px", 0);
        double bd = r;
        for (const fgp_map_point &p : s.pts) {
            const double d = std::hypot(p.x - s.wm.party_x, p.y - s.wm.party_y);
            if (d <= bd) {
                bd = d;
                best = &p;
            }
        }
    }
    if (best) {
        ++s.settles;
        choose(ctx, s, best->id, Source::Settle);
        sync_to(ctx, s, best->id);
    }
}

void draw(Ctx &ctx, State &s) {
    s.drawn_cmds = 0;
    overlay::OverlayState *ov = overlay::state(ctx);
    const fgp_map_point *c = find_point(s, s.chosen);
    if (!ov || !c || ctx.host_state.overlay_suppressed)
        return;
    const fgp_rect &v = s.wm.view_screen;
    const int x = v.x + (c->x - s.wm.view_origin_x);
    const int y = v.y + (c->y - s.wm.view_origin_y);
    if (x < v.x || y < v.y || x >= v.x + v.w || y >= v.y + v.h)
        return;
    overlay::DrawList &dl = ov->list;
    const int before = dl.pending_count();
    const uint32_t fg = uint32_t(tunables::get(ctx, "overlay.focus_color", 0));
    const uint32_t bg = uint32_t(tunables::get(ctx, "overlay.focus_rim_color", 0));
    const int r = std::max(1, int(std::lround(tunables::get(ctx, "worldmap.settle_px", 0))));
    dl.arc(FGP_SPACE_LOGICAL, {x - r, y - r, r + r, r + r}, 0, kFullCircleMdeg, fg, 1);
    const std::string name(c->name, strnlen(c->name, sizeof c->name));
    const int tw = int(name.size()) * overlay::kFontCellW;
    const std::string g = overlay::hud::glyph_for_action(ctx, "worldmap.activate");
    int gw = 0, gh = 0;
    if (!g.empty())
        overlay::hud::glyph_size(ctx, g, &gw, &gh);
    const int total = tw + (gw > 0 ? gw + 1 + 1 : 0);
    int lx = x - total / 2;
    int ly = y - r - overlay::kFontCellH - 1 - 1;
    lx = std::max(v.x, std::min(lx, v.x + v.w - total));
    ly = std::max(v.y, ly);
    dl.rect_fill(FGP_SPACE_LOGICAL, {lx - 1, ly - 1, tw + 1 + 1, overlay::kFontCellH + 1 + 1}, bg);
    dl.text(FGP_SPACE_LOGICAL, lx, ly, name.c_str(), fg);
    if (gw > 0)
        overlay::hud::draw_glyph(ctx, g, lx + tw + 1 + 1, ly + overlay::kFontCellH / 2 - gh / 2,
                                 true);
    s.drawn_cmds = dl.pending_count() - before;
}

void enter_map(State &s) {
    s.engaged = false;
    s.issued = false;
    s.chosen = -1;
    s.source = Source::None;
    s.travel_to = -1;
    s.settle_pending = false;
    s.order.clear();
    s.synced = -1;
    s.list_follow = false;
    s.sync_pending = -1;
    s.have_pos = false;
    s.was_off = false;
    s.watch_runaway = false;
}

bool w_init(Ctx &, void **out) {
    State *s = new (std::nothrow) State();
    if (!s)
        return false;
    *out = s;
    return true;
}

void w_tick(Ctx &ctx, void *p, uint64_t) {
    State &s = *static_cast<State *>(p);
    fgp_worldmap_info wm;
    std::memset(&wm, 0, sizeof wm);
    const bool up = chain_has(ctx, "worldmap") && ctx.host.query_worldmap &&
                    ctx.host.query_worldmap(ctx.host.user, &wm) == 1 && wm.active;
    if (!up) {
        if (s.active)
            enter_map(s);
        s.active = false;
        s.drawn_cmds = 0;
        return;
    }
    if (!s.active)
        enter_map(s);
    s.active = true;
    s.wm = wm;
    s.pts.clear();
    if (ctx.host.enum_map_points) {
        std::vector<fgp_map_point> buf(kPointsGuess);
        int n = ctx.host.enum_map_points(ctx.host.user, buf.data(), int(buf.size()));
        if (n > int(buf.size())) {
            buf.resize(size_t(n));
            n = ctx.host.enum_map_points(ctx.host.user, buf.data(), int(buf.size()));
        }
        n = std::max(0, std::min(n, int(buf.size())));
        s.pts.assign(buf.begin(), buf.begin() + n);
    }
    if (s.chosen >= 0 && !find_point(s, s.chosen))
        choose(ctx, s, -1, Source::None);

    bool list_moved = false;
    for (const bindings::ActionEvent &e : bindings::actions(ctx)) {
        const bool press = e.phase == bindings::Phase::Press ||
                           e.phase == bindings::Phase::Repeat || e.phase == bindings::Phase::Tap;
        if (!press)
            continue;
        const std::string &n = e.action->name;
        if (n == "worldmap.place_next") {
            step(ctx, s, 1);
        } else if (n == "worldmap.place_prev") {
            step(ctx, s, -1);
        } else if (n == "worldmap.activate" && e.phase != bindings::Phase::Repeat) {
            activate(ctx, s);
        } else if (n == "worldmap.cancel" && e.phase != bindings::Phase::Repeat) {
            if (s.wm.traveling) {
                stop(ctx, s);
                s.travel_to = -1;
            } else {
                s.list_follow = false;
                choose(ctx, s, -1, Source::None);
            }
        } else if (n == "worldmap.town" && e.phase != bindings::Phase::Repeat) {
            town_world(ctx, s);
        } else if (n == "nav.up" || n == "nav.down" || n == "nav.scroll_up" ||
                   n == "nav.scroll_down" || n == "nav.page_up" || n == "nav.page_down") {
            list_moved = true;
        }
    }
    if (list_moved || s.list_follow) {
        /* the focus runtime ran first this tick: its focus already moved. A move at the visible
           end scrolls and keeps the row: its place changes on a later tick, which is followed
           too, until something else chooses. */
        const int32_t id = list_focus_place(ctx, s);
        if (list_moved) {
            s.on_button = id < 0;
            s.list_follow = id >= 0;
            s.sync_pending = -1;
        }
        if (id >= 0 && id != s.chosen) {
            ++s.list_choices;
            choose(ctx, s, id, Source::List);
            s.synced = id;
        }
    }
    sync_tick(ctx, s);
    steer(ctx, s);
    settle(ctx, s);
    measure(ctx, s);
    draw(ctx, s);
}

void w_reset(Ctx &ctx, void *p, ResetReason) {
    State &s = *static_cast<State *>(p);
    if (s.engaged) {
        s.engaged = false;
        if (s.active) {
            stop(ctx, s);
            s.settle_pending = true;
        }
    }
}

void w_dump(Ctx &ctx, void *p, cJSON *o) {
    State &s = *static_cast<State *>(p);
    cJSON_AddBoolToObject(o, "active", s.active);
    cJSON_AddBoolToObject(o, "engaged", s.engaged);
    cJSON_AddBoolToObject(o, "traveling", s.wm.traveling != 0);
    cJSON_AddNumberToObject(o, "party_x", s.wm.party_x);
    cJSON_AddNumberToObject(o, "party_y", s.wm.party_y);
    cJSON_AddNumberToObject(o, "world_w", s.wm.world_w);
    cJSON_AddNumberToObject(o, "world_h", s.wm.world_h);
    cJSON_AddNumberToObject(o, "places", double(s.pts.size()));
    cJSON_AddNumberToObject(o, "chosen", s.chosen);
    const fgp_map_point *c = find_point(s, s.chosen);
    cJSON_AddStringToObject(
        o, "chosen_name", c ? std::string(c->name, strnlen(c->name, sizeof c->name)).c_str() : "");
    cJSON_AddBoolToObject(o, "chosen_current", c && (c->flags & FGP_MP_CURRENT));
    cJSON_AddStringToObject(o, "source", source_name(s.source));
    int32_t li = -1;
    if (c && ctx.host.query_int)
        if (!ctx.host.query_int(ctx.host.user, "worldmap.list_index", c->id, &li))
            li = -1;
    cJSON_AddNumberToObject(o, "list_index", li);
    cJSON_AddNumberToObject(o, "synced", s.synced);
    cJSON_AddNumberToObject(o, "sync_pending", s.sync_pending);
    const int32_t lf = list_focus_place(ctx, s);
    cJSON_AddNumberToObject(o, "list_focus", lf);
    cJSON_AddBoolToObject(o, "list_on_chosen", lf >= 0 && lf == s.chosen);
    cJSON_AddNumberToObject(o, "scrolls", s.scrolls);
    const fgp_map_point *cur = current_point(s);
    cJSON_AddStringToObject(
        o, "current",
        cur ? std::string(cur->name, strnlen(cur->name, sizeof cur->name)).c_str() : "");
    cJSON_AddNumberToObject(o, "travel_to", s.travel_to);
    cJSON *pts = cJSON_AddArrayToObject(o, "points");
    for (const fgp_map_point &pt : s.pts) {
        cJSON *j = cJSON_CreateObject();
        cJSON_AddNumberToObject(j, "id", pt.id);
        cJSON_AddStringToObject(j, "name",
                                std::string(pt.name, strnlen(pt.name, sizeof pt.name)).c_str());
        cJSON_AddNumberToObject(j, "x", pt.x);
        cJSON_AddNumberToObject(j, "y", pt.y);
        cJSON_AddNumberToObject(j, "flags", pt.flags);
        cJSON_AddItemToArray(pts, j);
    }
    cJSON *ord = cJSON_AddArrayToObject(o, "order");
    for (int32_t id : s.order)
        cJSON_AddItemToArray(ord, cJSON_CreateNumber(id));
    cJSON_AddNumberToObject(o, "target_x", s.last_target.x);
    cJSON_AddNumberToObject(o, "target_y", s.last_target.y);
    cJSON_AddNumberToObject(o, "steer_dx", s.steer_dx);
    cJSON_AddNumberToObject(o, "steer_dy", s.steer_dy);
    cJSON_AddNumberToObject(o, "rest_ms",
                            s.have_pos ? double((ctx.now_us - s.last_move_us) / kUsPerMs) : 0.0);
    cJSON_AddNumberToObject(o, "issues", s.issues);
    cJSON_AddNumberToObject(o, "stops", s.stops);
    cJSON_AddNumberToObject(o, "travels", s.travels);
    cJSON_AddNumberToObject(o, "enters", s.enters);
    cJSON_AddNumberToObject(o, "steps", s.steps);
    cJSON_AddNumberToObject(o, "list_choices", s.list_choices);
    cJSON_AddNumberToObject(o, "settles", s.settles);
    cJSON_AddNumberToObject(o, "town", s.town);
    cJSON_AddNumberToObject(o, "stuck", s.stuck);
    cJSON_AddNumberToObject(o, "off_map", s.off_map);
    cJSON_AddNumberToObject(o, "runaway", s.runaway);
    cJSON_AddNumberToObject(o, "drawn_cmds", s.drawn_cmds);
}

void w_shutdown(Ctx &, void *p) {
    delete static_cast<State *>(p);
}

} // namespace

Info info(Ctx &ctx) {
    Info i;
    State *s = module_state<State>(ctx, fgp_module_worldmap);
    if (!s)
        return i;
    i.active = s->active;
    i.engaged = s->engaged;
    i.chosen = s->chosen;
    i.travel_to = s->travel_to;
    i.issues = s->issues;
    i.stops = s->stops;
    i.enters = s->enters;
    i.travels = s->travels;
    i.stuck = s->stuck;
    i.off_map = s->off_map;
    i.runaway = s->runaway;
    return i;
}

} // namespace worldmap
} // namespace world
} // namespace fgp

extern const fgp::Module fgp_module_worldmap = {"worldmap",
                                                fgp::world::worldmap::w_init,
                                                nullptr,
                                                fgp::world::worldmap::w_tick,
                                                nullptr,
                                                nullptr,
                                                fgp::world::worldmap::w_reset,
                                                fgp::world::worldmap::w_dump,
                                                fgp::world::worldmap::w_shutdown};
