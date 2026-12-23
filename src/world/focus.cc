/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* The one world focus. See focus.h. */

#include "world/focus.h"

#include "context/context.h"
#include "input/bindings.h"
#include "input/gesture.h"
#include "overlay/drawlist.h"
#include "overlay/hud.h"
#include "tuning/tunables.h"
#include "world/ambient.h"
#include "world/candidates.h"
#include "world/combat.h"
#include "world/cycle.h"
#include "world/dest.h"
#include "world/geometry.h"
#include "world/select.h"
#include "world/use.h"

#include "cJSON.h"

#include <algorithm>
#include <cinttypes>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <new>
#include <string>
#include <vector>

namespace fgp {
namespace world {
namespace focus {
namespace {

struct State {
    amb::Ambient ambient;
    cyc::Stepper stepper;
    sel::Browser browser;
    bool stick_browse = false;    /* the browse was started by a bare right-stick push */
    bool rs_wait_neutral = false; /* one stick browse per push: wait for the stick to centre */

    fgp_handle handle = FGP_HANDLE_NONE;
    Source source = Source::None;
    double chosen_walked = 0;

    /* press guard: the focus before the last automatic change */
    fgp_handle before_auto = FGP_HANDLE_NONE;
    uint64_t auto_changed_us = 0;
    bool auto_changed = false;

    fgp_handle shown = FGP_HANDLE_NONE;
    bool in_world = false, combat = false;
    bool use = false;        /* targeting.use: the set is use::targets(), no automatic focus */
    bool was_combat = false; /* combat last tick: a false -> true change starts a turn */
    uint32_t turn_gen = 0;   /* context::turn_generation() at the last tick (B3) */

    /* movement */
    double walked = 0;
    int32_t last_tile = -1;
    bool has_heading = false;
    double heading = 0;
    uint32_t map_generation = 0;
    bool have_generation = false;
    bool acquire = true;

    /* stepping label */
    int step_pos = 0, step_count = 0;
    uint64_t step_label_until = 0;
    bool step_others = false; /* the last step crossed from the hostiles into the others */
    cyc::Filter step_filter = cyc::Filter::All; /* the filter the frozen order was built with */

    /* last tick */
    std::vector<fgp_object> set;
    double ox = 0, oy = 0;
    int drawn_cmds = 0, drawn_items = 0;
    bool label_drawn = false; /* the name label this tick, and its box (the hud's world badge) */
    fgp_rect label_rect{0, 0, 0, 0};

    /* counters (state JSON) */
    uint64_t steps = 0, wraps = 0, browses = 0, browse_choices = 0, auto_changes = 0, lapses = 0,
             bumps = 0, guards = 0, changes = 0, turn_picks = 0;
};

State *st(Ctx &ctx) {
    return module_state<State>(ctx, fgp_module_world_focus);
}

std::string handle_text(fgp_handle h) {
    if (h == FGP_HANDLE_NONE)
        return "";
    char buf[24];
    std::snprintf(buf, sizeof buf, "0x%" PRIx64, static_cast<uint64_t>(h));
    return buf;
}

const fgp_object *find(const std::vector<fgp_object> &set, fgp_handle h) {
    if (h == FGP_HANDLE_NONE)
        return nullptr;
    for (const fgp_object &o : set)
        if (o.handle == h)
            return &o;
    return nullptr;
}

/* Whether the active chain descends from a context id. */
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

void emit(Ctx &ctx, const char *json) {
    emit_event(ctx, json);
}

void bump(Ctx &ctx, State &s, const char *why) {
    ++s.bumps;
    char buf[96];
    std::snprintf(buf, sizeof buf, "{\"event\":\"bump\",\"module\":\"world_focus\",\"why\":\"%s\"}",
                  why);
    emit(ctx, buf);
}

void toast(Ctx &ctx, const char *text) {
    overlay::hud::toast(ctx, text);
}

void set_focus(Ctx &ctx, State &s, fgp_handle h, Source src) {
    if (h == s.handle && src == s.source)
        return;
    const bool auto_change = src == Source::Auto && h != s.handle;
    if (auto_change) {
        s.before_auto = s.handle;
        s.auto_changed_us = ctx.now_us;
        s.auto_changed = true;
        ++s.auto_changes;
    } else if (src != Source::Auto) {
        s.auto_changed = false;
    }
    if (h != s.handle)
        ++s.changes;
    s.handle = h;
    s.source = h == FGP_HANDLE_NONE ? Source::None : src;
    if (src == Source::Step || src == Source::Browse || src == Source::Wheel || src == Source::Use)
        s.chosen_walked = s.walked;
    const fgp_object *o = find(s.set, h);
    cJSON *e = cJSON_CreateObject();
    cJSON_AddStringToObject(e, "event", "world_focus");
    cJSON_AddStringToObject(e, "handle", handle_text(h).c_str());
    cJSON_AddStringToObject(
        e, "name", o ? std::string(o->name, strnlen(o->name, sizeof o->name)).c_str() : "");
    cJSON_AddStringToObject(e, "source", source_name(s.source));
    char *j = cJSON_PrintUnformatted(e);
    cJSON_Delete(e);
    if (j) {
        emit(ctx, j);
        cJSON_free(j);
    }
}

bool is_chosen(Source src) {
    return src == Source::Step || src == Source::Browse || src == Source::Wheel ||
           src == Source::Use;
}

void show(Ctx &ctx, State &s, fgp_handle h) {
    if (s.shown != h && s.shown != FGP_HANDLE_NONE)
        highlight(ctx, s.shown, FGP_HL_NONE);
    s.shown = h;
    if (h != FGP_HANDLE_NONE)
        highlight(ctx, h, FGP_HL_FOCUS); /* idempotent; re-applies after a prune */
}

void clear_all(Ctx &ctx, State &s) {
    show(ctx, s, FGP_HANDLE_NONE);
    s.browser.cancel();
    s.stepper.reset();
    s.ambient.reset();
    s.handle = FGP_HANDLE_NONE;
    s.source = Source::None;
    s.auto_changed = false;
    s.walked = 0;
    s.last_tile = -1;
    s.has_heading = false;
    s.acquire = true;
    s.step_label_until = 0;
}

/* Movement: walked hexes and heading from tile changes (both tiles' centres in the current
   view, so the difference is the world direction on screen). */
void track_movement(Ctx &ctx, State &s) {
    const int32_t tile = ctx.host_state.player_tile;
    if (tile < 0)
        return;
    if (s.last_tile >= 0 && tile != s.last_tile) {
        s.walked += 1;
        if (ctx.host.query_tile) {
            fgp_tile_info a, b;
            std::memset(&a, 0, sizeof a);
            std::memset(&b, 0, sizeof b);
            if (ctx.host.query_tile(ctx.host.user, s.last_tile, &a) &&
                ctx.host.query_tile(ctx.host.user, tile, &b) && a.valid && b.valid &&
                (a.x != b.x || a.y != b.y)) {
                s.heading = angle_deg(double(b.x - a.x), double(b.y - a.y));
                s.has_heading = true;
            }
        }
    }
    s.last_tile = tile;
}

void origin(Ctx &ctx, double *ox, double *oy) {
    const fgp_host_state &hs = ctx.host_state;
    const bool on = hs.player_x >= 0 && hs.player_y >= 0 && hs.player_x < hs.screen_w &&
                    hs.player_y < hs.screen_h;
    if (on || hs.screen_w <= 0) {
        *ox = hs.player_x;
        *oy = hs.player_y;
    } else {
        *ox = hs.screen_w / 2.0;
        *oy = hs.screen_h / 2.0;
    }
}

void refresh_set(Ctx &ctx, State &s, bool now) {
    if (s.use) {
        if (now)
            use::refresh(ctx);
        s.set = use::targets(ctx);
        return;
    }
    if (now)
        refresh(ctx);
    s.set = candidates(ctx, s.combat ? Set::Targets : Set::Interactable);
}

/* Stepping groups: Self first in targeting.use, target groups in combat, none otherwise. */
std::vector<int> step_groups(Ctx &ctx, State &s) {
    if (s.use)
        return use::groups(ctx, s.set);
    return s.combat ? cyc::target_groups(s.set) : std::vector<int>();
}

/* The set a step cycles through: s.set with its stepping groups, narrowed by step_filter()
   (cycle.empty_loot and the filter) outside targeting.use, where an empty container is a valid
   target for a skill or an item. s.set itself stays whole (lapse, draw, browse need all). */
void browse_origin(Ctx &ctx, double *ox, double *oy);

void stepping_set(Ctx &ctx, State &s, const cyc::Params &p, cyc::Filter f,
                  std::vector<fgp_object> *set, std::vector<int> *groups) {
    *set = s.set;
    *groups = step_groups(ctx, s);
    if (s.use)
        return;
    std::vector<fgp_handle> d_pad_only;
    if (p.empty_loot == cyc::EmptyLoot::Skip) {
        /* what browsing cannot reach stays steppable, so nothing becomes unreachable */
        double ox = 0, oy = 0;
        browse_origin(ctx, &ox, &oy);
        d_pad_only = sel::unpointable(s.set, ox, oy, sel::params(ctx));
    }
    cyc::step_filter(set, groups, p.empty_loot, f, d_pad_only);
}

void on_step(Ctx &ctx, State &s, int dir, cyc::Filter f) {
    if (f == cyc::Filter::Loot && (s.use || s.combat)) {
        /* loot stepping is an exploration feature (world.loot is bound in world.walk only);
           a user binding that reaches combat or targeting.use steps nothing */
        bump(ctx, s, "no_loot_here");
        return;
    }
    const cyc::Params p = cyc::params(ctx);
    if (f != s.step_filter) {
        /* another filter: the frozen order was built from another set */
        s.stepper.reset();
        s.step_filter = f;
    }
    const bool fresh = !s.stepper.frozen(ctx.now_us, s.walked, p);
    refresh_set(ctx, s, fresh);
    const fgp_object *before = find(s.set, s.handle);
    const int group_before = before ? target_group(*before) : -1;
    std::vector<fgp_object> set;
    std::vector<int> groups;
    stepping_set(ctx, s, p, f, &set, &groups);
    const cyc::StepResult r =
        s.stepper.step(dir, s.handle, set, s.ox, s.oy, groups, ctx.now_us, s.walked, p);
    ++s.steps;
    if (r.handle == FGP_HANDLE_NONE) {
        bump(ctx, s, "nothing");
        toast(ctx, f == cyc::Filter::Loot ? "Nothing to loot" : "Nothing nearby");
        return;
    }
    if (r.wrapped) {
        ++s.wraps;
        bump(ctx, s, "wrap");
    }
    /* combat: a tick and "Others" mark the step from the last hostile into the other groups */
    const fgp_object *after = find(s.set, r.handle);
    s.step_others = s.combat && group_before == 0 && after && target_group(*after) > 0;
    if (s.step_others)
        bump(ctx, s, "others");
    set_focus(ctx, s, r.handle, Source::Step);
    s.step_pos = r.pos;
    s.step_count = r.count;
    s.step_label_until =
        ctx.now_us + uint64_t(tunables::get(ctx, "cycle.count_label_ms", 0) * kUsPerMs);
}

/* Browse measures from the character as seen on screen, also when the camera is panned away
   from it (select.h "origin"); the view centre only without a player position. */
void browse_origin(Ctx &ctx, double *ox, double *oy) {
    const fgp_host_state &hs = ctx.host_state;
    fgp_object self;
    if (hs.player_tile >= 0 && player_object(ctx, &self) &&
        sel::sprite_origin(self.sprite_rect, ox, oy))
        return;
    if (hs.player_tile >= 0) {
        *ox = hs.player_x;
        *oy = hs.player_y;
    } else {
        *ox = hs.screen_w / 2.0;
        *oy = hs.screen_h / 2.0;
    }
}

void on_browse_enter(Ctx &ctx, State &s) {
    refresh_set(ctx, s, true);
    ++s.browses;
    /* Self sits on the origin, so no direction points at it: stepping reaches it */
    std::vector<fgp_object> pointable;
    for (const fgp_object &o : s.set)
        if (o.kind != FGP_OBJ_PLAYER)
            pointable.push_back(o);
    double ox = 0, oy = 0;
    browse_origin(ctx, &ox, &oy);
    if (!s.browser.begin(pointable, ox, oy, s.handle, sel::params(ctx), ctx.now_us)) {
        bump(ctx, s, "nothing");
        toast(ctx, "Nothing here");
    }
}

void on_browse_exit(Ctx &ctx, State &s) {
    if (!s.browser.active())
        return;
    const fgp_handle h = s.browser.release(ctx.now_us, sel::params(ctx));
    if (h == FGP_HANDLE_NONE || !find(s.set, h))
        return; /* centred release: nothing changes */
    ++s.browse_choices;
    set_focus(ctx, s, h, Source::Browse);
}

/* A held button whose binding aims with the right stick (hold RB's action wheel, hold Menu's
   shortcuts wheel) owns that stick: pointing does not start while it is down, and a pointing
   in progress is dropped. */
bool rs_claimed(Ctx &ctx) {
    gesture::Engine *eng = gesture::engine(ctx);
    if (!eng)
        return false;
    for (int i = 0; i < gesture::kInputCount; ++i) {
        if (!eng->down(i))
            continue;
        const bindings::Binding *b = bindings::lookup(ctx, i);
        if (b &&
            (b->spec.aim == gesture::AimStick::Right || b->spec.aim == gesture::AimStick::Either))
            return true;
    }
    return false;
}

/* Browse on a bare right-stick push (owner, 2026-12-21): where the context gives the right
   stick the select role, pushing it past select.engage starts a browse exactly as hold LB did,
   and letting it centre ends it (Browser::release: the highlighted thing, or the one within
   select.latch_ms, is chosen). One browse per push. */
void stick_browse(Ctx &ctx, State &s) {
    if (!s.browser.active())
        s.stick_browse = false; /* cancelled elsewhere (a screen, a reset, the use set) */
    float x = 0, y = 0;
    const bool has = bindings::stick(ctx, bindings::Role::Select, &x, &y) && !rs_claimed(ctx);
    const double mag = has ? std::hypot(double(x), double(y)) : 0.0;
    const sel::Params p = sel::params(ctx);
    if (s.stick_browse && !has) {
        s.browser.cancel(); /* a wheel took the stick: nothing is chosen */
        s.stick_browse = false;
        s.rs_wait_neutral = true;
    }
    if (!s.stick_browse && mag < p.release)
        s.rs_wait_neutral = false;
    if (has && !s.browser.active() && !s.rs_wait_neutral && mag >= p.engage) {
        on_browse_enter(ctx, s);
        s.stick_browse = s.browser.active();
        s.rs_wait_neutral = true;
    }
}

void handle_actions(Ctx &ctx, State &s) {
    for (const bindings::ActionEvent &e : bindings::actions(ctx)) {
        if (!e.action)
            continue;
        const std::string &id = e.action->name;
        const bool trig = e.phase == bindings::Phase::Press || e.phase == bindings::Phase::Repeat;
        /* target.next/prev step the whole set; the _loot pair (world.loot, hold LB) the lootables
         */
        const bool next = id == "target.next" || id == "target.next_loot";
        const bool step = next || id == "target.prev" || id == "target.prev_loot";
        const cyc::Filter filter = id == "target.next_loot" || id == "target.prev_loot"
                                       ? cyc::Filter::Loot
                                       : cyc::Filter::All;
        if (step && trig && s.stick_browse && s.browser.active()) {
            /* while the right stick points, D-pad left/right page the groups of things */
            if (!s.browser.page(next ? 1 : -1))
                bump(ctx, s, "one_page");
        } else if (id == "world.cancel" && trig && s.stick_browse && s.browser.active()) {
            /* B while pointing: nothing is chosen, the focus never changed */
            s.browser.cancel();
            s.stick_browse = false;
            s.rs_wait_neutral = true;
        } else if (step && trig && !s.browser.active()) {
            on_step(ctx, s, next ? 1 : -1, filter);
        } else if (id == "select.browse") {
            if (e.phase == bindings::Phase::Enter)
                on_browse_enter(ctx, s);
            else if (e.phase == bindings::Phase::Exit)
                on_browse_exit(ctx, s);
            else if (e.phase == bindings::Phase::Cancel)
                s.browser.cancel(); /* B or a reset: the focus never changed */
        } else if ((id == "select.page_next" || id == "select.page_prev") && trig &&
                   s.browser.active()) {
            if (!s.browser.page(id == "select.page_next" ? 1 : -1))
                bump(ctx, s, "one_page");
        } else if (id == "world.cancel" && trig && is_chosen(s.source) &&
                   !dest::claimed(ctx, "world.cancel")) {
            /* B drops a chosen focus; the automatic focus resumes */
            s.ambient.clear();
            s.acquire = true;
            set_focus(ctx, s, FGP_HANDLE_NONE, Source::None);
        }
    }
}

/* ---- drawing: the name label, nothing else (the hud puts "[A] <verb>" beside it) ---- */

void draw_text_box(overlay::DrawList &dl, int x, int y, const std::string &text, uint32_t fg,
                   uint32_t bg) {
    const int w = int(text.size()) * overlay::kFontCellW;
    dl.rect_fill(FGP_SPACE_LOGICAL, {x - 1, y - 1, w + 1 + 1, overlay::kFontCellH + 1 + 1}, bg);
    dl.text(FGP_SPACE_LOGICAL, x, y, text.c_str(), fg);
}

std::string label_text(Ctx &ctx, State &s, const fgp_object &o) {
    std::string t(o.name, strnlen(o.name, sizeof o.name));
    if (s.source == Source::Step && o.handle == s.handle && ctx.now_us < s.step_label_until &&
        tunables::get(ctx, "cycle.count_label", 1) != 0 && s.step_count > 0) {
        t += "  " + std::to_string(s.step_pos) + " / " + std::to_string(s.step_count);
        if (s.step_others)
            t += "  Others";
    }
    return t;
}

void draw(Ctx &ctx, State &s) {
    s.drawn_cmds = s.drawn_items = 0;
    s.label_drawn = false;
    overlay::OverlayState *ov = overlay::state(ctx);
    if (!ov || ctx.host_state.overlay_suppressed || !s.in_world)
        return;
    overlay::DrawList &dl = ov->list;
    const int before = dl.pending_count();
    const uint32_t fg = uint32_t(tunables::get(ctx, "overlay.focus_color", 0));
    const uint32_t bg = uint32_t(tunables::get(ctx, "overlay.focus_rim_color", 0));
    if (const fgp_object *o = find(s.set, s.shown)) {
        const std::string t = label_text(ctx, s, *o);
        const int w = int(t.size()) * overlay::kFontCellW;
        int x = o->sprite_rect.x + o->sprite_rect.w / 2 - w / 2;
        int y = o->sprite_rect.y - overlay::kFontCellH - 1 - 1;
        x = std::max(1, std::min(x, ctx.host_state.screen_w - w - 1));
        y = std::max(1, y);
        draw_text_box(dl, x, y, t, fg, bg);
        s.label_drawn = true;
        s.label_rect = {x - 1, y - 1, w + 2, overlay::kFontCellH + 2};
        ++s.drawn_items;
    }
    s.drawn_cmds = dl.pending_count() - before;
}

/* ---- module hooks ---- */

bool f_init(Ctx &, void **out) {
    State *s = new (std::nothrow) State();
    if (!s)
        return false;
    *out = s;
    return true;
}

void f_tick(Ctx &ctx, void *p, uint64_t now_us) {
    State &s = *static_cast<State *>(p);
    const fgp_host_state &hs = ctx.host_state;
    if (!s.have_generation || hs.map_generation != s.map_generation) {
        if (s.have_generation)
            clear_all(ctx, s);
        s.map_generation = hs.map_generation;
        s.have_generation = true;
    }
    if (const uint32_t tg = context::turn_generation(ctx); tg != s.turn_gen) {
        /* B3: the player's turn ended since the last tick. Do what a tick during the other
           turns would have done (the !in_world branch below). */
        s.turn_gen = tg;
        s.browser.cancel();
        s.was_combat = false;
    }
    s.in_world = hs.player_tile >= 0 && hs.screen_tag == nullptr && chain_has(ctx, "world");
    if (!s.in_world) {
        /* a screen or someone else's turn: hide the outline, keep the focus */
        s.browser.cancel();
        s.was_combat = false; /* someone else's turn: the next combat.turn is a turn start */
        show(ctx, s, FGP_HANDLE_NONE);
        s.drawn_cmds = s.drawn_items = 0;
        s.label_drawn = false;
        if (hs.player_tile < 0)
            clear_all(ctx, s);
        return;
    }
    s.combat = chain_has(ctx, "combat.turn") || chain_has(ctx, "targeting.attack");
    const bool use_now = use::active(ctx);
    const bool use_entered = use_now && !s.use;
    if (use_now != s.use) {
        /* the set changes meaning: no frozen order or browse carries over */
        s.stepper.reset();
        s.browser.cancel();
        s.use = use_now;
    }
    const bool turn_start = s.combat && !s.was_combat;
    if (!s.combat && s.was_combat)
        s.acquire = true; /* back to exploration: the automatic focus acquires afresh */
    s.was_combat = s.combat;
    track_movement(ctx, s);
    origin(ctx, &s.ox, &s.oy);
    refresh_set(ctx, s, false);
    if (use_entered) {
        /* UX §4.5 first selection: the exploration focus if legal, else Self, else the nearest */
        const fgp_handle first = use::first_selection(s.set, s.handle);
        set_focus(ctx, s, first, first == FGP_HANDLE_NONE ? Source::None : Source::Use);
    }

    handle_actions(ctx, s);

    /* a vanished or off-screen thing drops out of everything; the focus on it lapses */
    if (s.handle != FGP_HANDLE_NONE && !find(s.set, s.handle)) {
        ++s.lapses;
        if (is_chosen(s.source)) {
            s.ambient.clear();
            s.acquire = true;
        }
        set_focus(ctx, s, FGP_HANDLE_NONE, Source::None);
    }
    stick_browse(ctx, s);
    if (s.browser.active()) {
        std::vector<fgp_handle> gone;
        for (const sel::Page &pg : s.browser.pages())
            for (const sel::Slot &sl : pg)
                if (!find(s.set, sl.handle))
                    gone.push_back(sl.handle);
        for (fgp_handle h : gone)
            s.browser.drop(h);
        float x = 0, y = 0;
        if (!s.stick_browse || !rs_claimed(ctx))
            bindings::stick(ctx, bindings::Role::Select, &x, &y);
        s.browser.update(x, y, now_us, sel::params(ctx));
        if (s.stick_browse && !s.browser.engaged()) {
            /* the stick centred: what it pointed at (or within select.latch_ms) is chosen */
            on_browse_exit(ctx, s);
            s.stick_browse = false;
        }
    }

    /* chosen focus lapse: walked far enough and the thing is beyond the automatic radius */
    if (is_chosen(s.source)) {
        const fgp_object *o = find(s.set, s.handle);
        const double rel = tunables::get(ctx, "focus.release_hexes", 0);
        const double radius = tunables::get(ctx, "ambient.radius_hexes", 0);
        if (o && s.walked - s.chosen_walked >= rel && o->hex_distance > radius) {
            ++s.lapses;
            s.ambient.clear();
            s.acquire = true;
            set_focus(ctx, s, FGP_HANDLE_NONE, Source::None);
        }
    }

    /* automatic focus: not while browsing, never over a chosen focus. In combat it is the first
       selection of the turn (combat::first_target): at turn start, and whenever there is none */
    const amb::Params ap = amb::params(ctx);
    if (!s.browser.active() && !is_chosen(s.source) && !s.use && s.combat) {
        if (turn_start || s.handle == FGP_HANDLE_NONE) {
            fgp_handle last = FGP_HANDLE_NONE;
            if (ctx.host.query_handle)
                ctx.host.query_handle(ctx.host.user, "combat.last_target", &last);
            const fgp_handle h = combat::first_target(s.set, last);
            if (h != s.handle && (h != FGP_HANDLE_NONE || turn_start)) {
                ++s.turn_picks;
                set_focus(ctx, s, h, Source::Auto);
            }
        }
    } else if (!s.browser.active() && !is_chosen(s.source) && !s.use) {
        if (!ap.enabled) {
            if (s.source == Source::Auto)
                set_focus(ctx, s, FGP_HANDLE_NONE, Source::None);
        } else {
            amb::Input in;
            in.ox = s.ox;
            in.oy = s.oy;
            in.has_heading = s.has_heading;
            in.heading_deg = s.heading;
            in.moving = (hs.player_flags & FGP_PF_MOVING) != 0;
            in.acquire = s.acquire;
            in.now_us = now_us;
            const fgp_handle h = s.ambient.update(s.set, in, ap);
            if (s.acquire && !s.set.empty())
                s.acquire = false;
            if (h != s.handle)
                set_focus(ctx, s, h, Source::Auto);
        }
    }

    fgp_handle shown = s.handle;
    if (s.browser.active() && s.browser.highlighted() != FGP_HANDLE_NONE)
        shown = s.browser.highlighted();
    show(ctx, s, shown);
    draw(ctx, s);
}

void f_reset(Ctx &, void *p, ResetReason why) {
    State &s = *static_cast<State *>(p);
    s.browser.cancel(); /* the gesture also reports Cancel; nothing is chosen */
    if (why == ResetReason::MapChange) {
        s.handle = FGP_HANDLE_NONE;
        s.source = Source::None;
        s.acquire = true;
    }
}

void slots_json(cJSON *arr, const sel::Page &pg) {
    for (const sel::Slot &sl : pg) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "handle", handle_text(sl.handle).c_str());
        cJSON_AddNumberToObject(o, "true_deg", sl.true_deg);
        cJSON_AddNumberToObject(o, "deg", sl.deg);
        cJSON_AddNumberToObject(o, "width", sl.width);
        cJSON_AddNumberToObject(o, "dist_px", sl.dist_px);
        cJSON_AddBoolToObject(o, "shadowed", sl.shadowed);
        cJSON_AddItemToArray(arr, o);
    }
}

void f_dump(Ctx &ctx, void *p, cJSON *obj) {
    State &s = *static_cast<State *>(p);
    const fgp_object *o = find(s.set, s.handle);
    cJSON_AddStringToObject(obj, "handle", handle_text(s.handle).c_str());
    cJSON_AddStringToObject(
        obj, "name", o ? std::string(o->name, strnlen(o->name, sizeof o->name)).c_str() : "");
    cJSON_AddStringToObject(obj, "source", source_name(s.source));
    cJSON_AddBoolToObject(obj, "chosen", is_chosen(s.source));
    cJSON_AddStringToObject(obj, "shown", handle_text(s.shown).c_str());
    const fgp_object *so = find(s.set, s.shown);
    cJSON_AddStringToObject(obj, "shown_name",
                            so ? std::string(so->name, strnlen(so->name, sizeof so->name)).c_str()
                               : "");
    cJSON_AddNumberToObject(obj, "shown_style",
                            s.shown == FGP_HANDLE_NONE ? 0 : highlight_of(ctx, s.shown));
    cJSON_AddBoolToObject(obj, "in_world", s.in_world);
    cJSON_AddStringToObject(obj, "set", s.use ? "use" : s.combat ? "targets" : "interactable");
    cJSON_AddNumberToObject(obj, "set_count", double(s.set.size()));
    cJSON_AddNumberToObject(obj, "walked", s.walked);
    cJSON_AddNumberToObject(obj, "lapse_walked",
                            is_chosen(s.source) ? s.walked - s.chosen_walked : 0);
    cJSON_AddBoolToObject(obj, "has_heading", s.has_heading);
    cJSON_AddNumberToObject(obj, "heading_deg", s.heading);
    cJSON_AddStringToObject(obj, "ambient", handle_text(s.ambient.current()).c_str());
    cJSON *step = cJSON_AddObjectToObject(obj, "step");
    cJSON_AddBoolToObject(step, "frozen", s.stepper.frozen(ctx.now_us, s.walked, cyc::params(ctx)));
    cJSON_AddNumberToObject(step, "pos", s.step_pos);
    cJSON_AddNumberToObject(step, "count", s.step_count);
    cJSON *ord = cJSON_AddArrayToObject(step, "order");
    for (fgp_handle h : s.stepper.frozen_order())
        cJSON_AddItemToArray(ord, cJSON_CreateString(handle_text(h).c_str()));
    cJSON_AddStringToObject(step, "filter", cyc::filter_name(s.step_filter));
    cJSON_AddStringToObject(step, "empty_loot", cyc::empty_loot_name(cyc::params(ctx).empty_loot));
    cJSON *br = cJSON_AddObjectToObject(obj, "browse");
    cJSON_AddBoolToObject(br, "active", s.browser.active());
    cJSON_AddNumberToObject(br, "page", s.browser.page_index());
    cJSON_AddNumberToObject(br, "pages", s.browser.page_count());
    cJSON_AddNumberToObject(br, "total", s.browser.total());
    cJSON_AddBoolToObject(br, "engaged", s.browser.engaged());
    cJSON_AddNumberToObject(br, "stick_deg", s.browser.stick_deg());
    cJSON_AddStringToObject(br, "highlighted", handle_text(s.browser.highlighted()).c_str());
    cJSON_AddBoolToObject(br, "nothing_that_way", s.browser.nothing_that_way());
    cJSON_AddStringToObject(br, "status", browse_status(ctx).c_str());
    if (const sel::Page *pg = s.browser.active() ? s.browser.current_page() : nullptr)
        slots_json(cJSON_AddArrayToObject(br, "slots"), *pg);
    cJSON_AddNumberToObject(obj, "drawn_items", s.drawn_items);
    cJSON *n = cJSON_AddObjectToObject(obj, "counts");
    cJSON_AddNumberToObject(n, "changes", double(s.changes));
    cJSON_AddNumberToObject(n, "steps", double(s.steps));
    cJSON_AddNumberToObject(n, "wraps", double(s.wraps));
    cJSON_AddNumberToObject(n, "browses", double(s.browses));
    cJSON_AddNumberToObject(n, "browse_choices", double(s.browse_choices));
    cJSON_AddNumberToObject(n, "auto_changes", double(s.auto_changes));
    cJSON_AddNumberToObject(n, "lapses", double(s.lapses));
    cJSON_AddNumberToObject(n, "guards", double(s.guards));
    cJSON_AddNumberToObject(n, "bumps", double(s.bumps));
    cJSON_AddNumberToObject(n, "turn_picks", double(s.turn_picks));
}

void f_shutdown(Ctx &ctx, void *p) {
    State *s = static_cast<State *>(p);
    show(ctx, *s, FGP_HANDLE_NONE);
    delete s;
}

} // namespace

const char *source_name(Source s) {
    switch (s) {
    case Source::None:
        return "none";
    case Source::Auto:
        return "auto";
    case Source::Step:
        return "step";
    case Source::Browse:
        return "browse";
    case Source::Wheel:
        return "wheel";
    case Source::Use:
        return "use";
    }
    return "none";
}

void resume_auto(Ctx &ctx) {
    State *s = st(ctx);
    if (!s || !is_chosen(s->source))
        return;
    s->ambient.clear();
    s->acquire = true;
    set_focus(ctx, *s, FGP_HANDLE_NONE, Source::None);
}

std::vector<fgp_handle> step_set(Ctx &ctx, cyc::Filter f) {
    std::vector<fgp_handle> out;
    State *s = st(ctx);
    if (!s)
        return out;
    std::vector<fgp_object> set;
    std::vector<int> groups;
    stepping_set(ctx, *s, cyc::params(ctx), f, &set, &groups);
    out.reserve(set.size());
    for (const fgp_object &o : set)
        out.push_back(o.handle);
    return out;
}

Info info(Ctx &ctx) {
    Info i;
    State *s = st(ctx);
    if (!s)
        return i;
    i.handle = s->handle;
    i.source = s->source;
    i.chosen = is_chosen(s->source);
    i.shown = s->shown;
    i.browsing = s->browser.active();
    i.browse_highlight = s->browser.highlighted();
    i.step_count = s->step_count;
    i.step_filter = s->step_filter;
    return i;
}

fgp_handle press_target(Ctx &ctx) {
    State *s = st(ctx);
    if (!s || !s->in_world || s->browser.active())
        return FGP_HANDLE_NONE;
    const double guard = tunables::get(ctx, "ambient.press_guard_ms", 0);
    if (s->source == Source::Auto && s->auto_changed && s->before_auto != FGP_HANDLE_NONE &&
        ms_between(s->auto_changed_us, ctx.now_us) < guard && find(s->set, s->before_auto) &&
        revalidate(ctx, s->before_auto, nullptr)) {
        /* the player pressed for what they saw: the focus (and the outline) go back */
        ++s->guards;
        const fgp_handle back = s->before_auto;
        s->ambient.force(back);
        set_focus(ctx, *s, back, Source::Auto);
        s->auto_changed = false;
        show(ctx, *s, back);
    }
    if (s->handle != FGP_HANDLE_NONE && !revalidate(ctx, s->handle, nullptr))
        return FGP_HANDLE_NONE;
    return s->handle;
}

void choose(Ctx &ctx, fgp_handle h, Source source) {
    State *s = st(ctx);
    if (!s || h == FGP_HANDLE_NONE)
        return;
    set_focus(ctx, *s, h, source);
    if (s->in_world && !s->browser.active())
        show(ctx, *s, h);
}

std::string browse_status(Ctx &ctx) {
    State *s = st(ctx);
    if (!s || !s->browser.active() || !s->in_world)
        return "";
    std::string t;
    if (s->browser.page_count() > 1)
        t = std::to_string(s->browser.first_pos()) + "-" + std::to_string(s->browser.last_pos()) +
            " of " + std::to_string(s->browser.total());
    const char *why = s->browser.empty()              ? "Nothing here"
                      : s->browser.nothing_that_way() ? "Nothing that way"
                                                      : nullptr;
    if (why)
        t += (t.empty() ? "" : "   ") + std::string(why);
    return t;
}

bool label_rect(Ctx &ctx, fgp_rect *out) {
    State *s = st(ctx);
    if (!s || !s->label_drawn)
        return false;
    *out = s->label_rect;
    return true;
}

int drawn_items(Ctx &ctx) {
    State *s = st(ctx);
    return s ? s->drawn_items : 0;
}

int drawn_cmds(Ctx &ctx) {
    State *s = st(ctx);
    return s ? s->drawn_cmds : 0;
}

std::vector<sel::Page> browse_pages(Ctx &ctx) {
    State *s = st(ctx);
    if (!s || !s->browser.active())
        return {};
    return s->browser.pages();
}

int browse_page(Ctx &ctx) {
    State *s = st(ctx);
    return s && s->browser.active() ? s->browser.page_index() : -1;
}

} // namespace focus
} // namespace world
} // namespace fgp

extern const fgp::Module fgp_module_world_focus = {"world_focus",
                                                   fgp::world::focus::f_init,
                                                   nullptr,
                                                   fgp::world::focus::f_tick,
                                                   nullptr,
                                                   nullptr,
                                                   fgp::world::focus::f_reset,
                                                   fgp::world::focus::f_dump,
                                                   fgp::world::focus::f_shutdown};
