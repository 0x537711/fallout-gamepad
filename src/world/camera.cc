/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Camera: follow, LT look + Survey, park and return, recentre, edge arrow (K01). See camera.h. */

#include "world/camera.h"

#include "cJSON.h"
#include "context/context.h"
#include "input/bindings.h"
#include "input/gesture.h"
#include "overlay/drawlist.h"
#include "tuning/tunables.h"
#include "world/candidates.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace fgp {
namespace camera {

namespace {

constexpr int kStepX = 32; /* px per FGP_CMD_SCROLL_MAP x step (the engine's mapScroll) */
constexpr int kStepY = 24; /* px per y step */
constexpr uint64_t kMaxDtUs = 100000; /* a stalled frame does not pan a whole screen */
constexpr double kUsPerMs = 1000.0;
constexpr double kUsPerS = 1e6;
constexpr double kMsPerS = 1000.0;
constexpr double kRefW = 640.0, kRefH = 480.0; /* camera.dead_box_* are given at 640x480 */
constexpr int kLabelImageBase = 0x4B3000;      /* Survey label images (this module only) */
constexpr int kLabelCacheMax = 96;
constexpr uint32_t kLabelRgba = 0xE8E8E8FFu;
constexpr uint32_t kLabelBack = 0x000000A0u;
constexpr int kArrowInset = 18; /* arrow tip distance from the view edge, px */
constexpr int kArrowLen = 16;
constexpr int kArrowHalf = 8;

/* A critically damped spring on a 2-D point (the px camera's subject filter). */
struct Smooth {
    float x = 0, y = 0, vx = 0, vy = 0;
    bool init = false; /* false: the next step snaps to the target */
};

/* One step of dt_s towards (tx, ty) with time constant tau_s: the exact solution of
 * e'' + 2 e' / tau + e / tau^2 = 0 for the error e = pos - target, the target held over the step.
 * It never overshoots a target at rest. tau_s <= 0 (or !init) puts the point on the target. */
void smooth_axis(float *pos, float *vel, float target, float w, float dt_s) {
    const float e = *pos - target;
    const float j = *vel + w * e;
    const float decay = std::exp(-w * dt_s);
    *pos = target + (e + j * dt_s) * decay;
    *vel = (*vel - w * j * dt_s) * decay;
}

void smooth_step(Smooth &s, float tx, float ty, float tau_s, float dt_s) {
    if (!s.init || tau_s <= 0) {
        s.x = tx;
        s.y = ty;
        s.vx = s.vy = 0;
        s.init = true;
        return;
    }
    if (dt_s <= 0)
        return;
    const float w = 1 / tau_s;
    smooth_axis(&s.x, &s.vx, tx, w, dt_s);
    smooth_axis(&s.y, &s.vy, ty, w, dt_s);
}

int sign(int v) {
    return (v > 0) - (v < 0);
}

/* Whole px past +-half (towards zero: the camera never moves further than the overflow). */
int overflow_px(float offset, int half) {
    const float h = static_cast<float>(std::max(0, half));
    return static_cast<int>(offset - std::clamp(offset, -h, h));
}

/* Ease-in-out on [0, 1]: 3t^2 - 2t^3 (clamped). */
double smoothstep(double t) {
    t = std::clamp(t, 0.0, 1.0);
    return t * t * (3 - 2 * t);
}

struct Label {
    int image = 0, w = 0, h = 0;
    bool raster = false; /* false: drawn with the built-in debug font */
};

struct State {
    Mode mode = Mode::Follow;
    uint64_t last_us = 0;
    uint32_t map_gen = 0;
    bool have_gen = false;

    /* tunables */
    int t_follow = -1, t_speed = -1, t_recenter = -1, t_box_w = -1, t_box_h = -1, t_survey = -1,
        t_tap = -1, t_return = -1, t_on_turn = -1, t_inv_x = -1, t_inv_y = -1, t_hold_scale = -1,
        t_arrow = -1, t_rim = -1, t_smooth = -1, t_settle_delay = -1, t_settle = -1;

    /* contexts */
    int ctx_look = -1, ctx_turn = -1, ctx_wait = -1, ctx_world = -1;
    int last_base = -1;
    uint32_t turn_gen = 0; /* context::turn_generation() at the last tick (B3) */

    /* look */
    bool pan_left = false;      /* the left stick had the pan role when look began */
    bool toggled = false;       /* world.look pushed by camera.look_toggle (we pop it) */
    uint64_t look_since = 0;    /* look entered */
    bool panned = false;        /* a pan step was issued during this look */
    float acc_x = 0, acc_y = 0; /* sub-step pan, px */

    /* parked / return */
    int32_t parked_tile = -1;
    uint64_t ease_end = 0;
    double carry_x = 0, carry_y = 0; /* fractional steps of the ease */

    /* subject */
    int32_t subject_tile = -1; /* combat destination (M02), -1 = player */

    /* pixel scrolling (FGP_CMD_SCROLL_PX): the host's camera.scroll_px, asked once per map */
    bool px = false, px_asked = false, px_logged = false;
    /* camera-free positions: px from the anchor tile's point (the first camera_center_tile seen
       on this map, re-read every tick), so the camera's own motion does not move them */
    int32_t anchor_tile = -1;
    int view_x = 0, view_y = 0; /* the view centre (C) */
    Smooth subj;                /* the subject (S), filtered with camera.smooth_ms */
    /* px return: S - C when the ease began (eased to 0 with smoothstep over camera.recenter_ms) */
    bool ret_init = false;
    bool ret_player = false; /* a tap / turn recentre: eases to the player, as the CENTER_ON cut */
    bool pend_cut = false;   /* pend_center is the cut itself: a recentre ease that ended short */
    bool subject_dest = false; /* the subject this tick is the combat destination, not the player */
    int player_fx = 0, player_fy = 0; /* the player's point, camera-free (unfiltered) */
    float ret_x0 = 0, ret_y0 = 0;
    /* px rest, from the host's own signals (the reported point is no guide: the idle animation
       moves it by its frame offsets): the player tile, FGP_PF_MOVING and the combat subject tile
       unchanged since rest_since; moved_us: the last camera move other than a settle step */
    bool rest_init = false;
    int32_t rest_tile = -1, rest_subject = -1;
    uint64_t rest_since = 0, moved_us = 0;
    /* px settle to the grid: total (dx, dy) from C = from, eased over camera.settle_ms from t0.
       settled: done (or given up) until the subject moves. */
    bool settling = false, settled = false, pend_settle = false;
    /* follow: no grid position keeps the subject in the box (a box under a step); the settle
       goes to the nearest and follow waits for it (then the hold) */
    bool settle_over = false;
    int settle_dx = 0, settle_dy = 0, settle_from_x = 0, settle_from_y = 0;
    /* the view as last seen and the SCROLL_PX sent since: a view that moved otherwise was moved
       by something else (a mouse or keyboard scroll, a new anchor) */
    bool vt_init = false;
    int vt_x = 0, vt_y = 0, vt_cmd_x = 0, vt_cmd_y = 0;
    float raw_x = 0, raw_y = 0; /* the subject's point, unfiltered (camera-free) */
    uint64_t settle_t0 = 0;
    /* at rest after a settle (or with nothing to settle): follow and the settle hold the view
       until the subject moves (rest ends) or the view moves by something else */
    bool rest_hold = false;

    /* pending commands for the next safe point */
    int pend_dx = 0, pend_dy = 0;
    int pend_px_x = 0, pend_px_y = 0; /* SCROLL_PX, whole px */
    bool pend_center = false;
    /* a follow scroll refused at this (centre, player) pair is not retried until one changes */
    int32_t blocked_center = -2, blocked_player = -2;
    int blocked_sx = 0, blocked_sy = 0; /* px follow: the directions of the refused SCROLL_PX */

    /* view of the last tick */
    bool on_map = false, view_ok = false;
    fgp_rect view{0, 0, 0, 0};
    int cx = 0, cy = 0; /* view centre */
    int sx = 0, sy = 0; /* subject point */
    bool arrow = false;

    /* survey */
    std::set<fgp_handle> faint; /* handles this module outlined FAINT */
    std::map<std::string, Label> labels;
    int next_label = 0;
    int survey_count = 0;

    /* counters (state JSON) */
    uint64_t scrolls = 0, scroll_steps = 0, refused = 0, centers = 0, returns = 0, looks = 0;
    uint64_t settle_moves = 0; /* SCROLL_PX commands of the settle (trace: after_release) */
    int64_t settle_px_x = 0, settle_px_y = 0; /* px those commands asked for, summed */
    uint64_t scroll_px_requested =
        0; /* px asked of SCROLL_PX (larger axis per command), NOT px moved: a refused or partial
              command still counts; measure motion from the trace */
    uint64_t wait_ignored = 0; /* F1: centre requests (tap LT, double tap) in combat.wait */
    int last_dx = 0, last_dy = 0, last_result = -1;
};

State *st_of(Ctx &ctx);

/* Current value of a tunable index cached at start (0 when the key is unknown). */
double tv(Ctx &ctx, int idx) {
    return tunables::value(ctx, idx);
}

bool contains(const std::vector<int> &v, int x) {
    return x >= 0 && std::find(v.begin(), v.end(), x) != v.end();
}

bool in_combat(const State &s, int base) {
    return base >= 0 && (base == s.ctx_turn || base == s.ctx_wait);
}

/* The hex map with a world context at the base: exploration, combat, targeting. */
bool world_base(Ctx &ctx, const State &s, int base) {
    if (base < 0)
        return false;
    if (in_combat(s, base))
        return true;
    for (int c : context::chain(ctx))
        if (c == s.ctx_world)
            return true;
    return false;
}

void clear_survey(Ctx &ctx, State &s) {
    for (fgp_handle h : s.faint)
        if (world::highlight_of(ctx, h) == FGP_HL_FAINT)
            world::highlight(ctx, h, FGP_HL_NONE);
    s.faint.clear();
    s.survey_count = 0;
}

void center_now(State &s) {
    s.pend_center = true;
    s.pend_cut = false;
    s.pend_dx = s.pend_dy = 0;
    s.pend_px_x = s.pend_px_y = 0;
    s.acc_x = s.acc_y = 0;
    s.settling = false;
    s.mode = Mode::Follow;
}

/* px: a tap / turn recentre whose ease ended short (refused, or timed out with the player off
   the view) falls back to the CENTER_ON cut, so the player is always brought on screen */
void cut_now(State &s) {
    center_now(s);
    s.pend_cut = true;
}

void start_ease(Ctx &ctx, State &s) {
    s.mode = Mode::Return;
    s.carry_x = s.carry_y = 0;
    s.ret_init = false; /* px: the start offset is taken on the first Return tick */
    s.ret_player = false;
    s.ease_end = ctx.now_us + static_cast<uint64_t>(tv(ctx, s.t_recenter) * kUsPerMs);
}

void begin_return(Ctx &ctx, State &s) {
    start_ease(ctx, s);
    s.returns++;
}

void enter_look(Ctx &ctx, State &s) {
    s.mode = Mode::Look;
    s.look_since = ctx.now_us;
    s.panned = false;
    s.acc_x = s.acc_y = 0;
    s.pend_dx = s.pend_dy = 0;
    s.pend_px_x = s.pend_px_y = 0;
    s.looks++;
    /* the left stick pans (owner, 2026-12-21): it walks again only after it has centred */
    s.pan_left = bindings::stick_role(ctx, bindings::Stick::Left) == bindings::Role::Pan;
    if (tv(ctx, s.t_survey) != 0)
        world::refresh(ctx);
}

void leave_look(Ctx &ctx, State &s) {
    clear_survey(ctx, s);
    s.acc_x = s.acc_y = 0;
    s.parked_tile = ctx.host_state.player_tile;
    s.mode = Mode::Parked;
    if (s.pan_left) {
        if (gesture::Engine *eng = gesture::engine(ctx))
            eng->gate_ls(); /* letting go of LT with the stick pushed must not start a walk */
        s.pan_left = false;
    }
    /* already walking: the return starts at once */
    if (tv(ctx, s.t_return) == 0 && (ctx.host_state.player_flags & FGP_PF_MOVING))
        begin_return(ctx, s);
}

const Label *label_for(Ctx &ctx, State &s, const std::string &name) {
    auto it = s.labels.find(name);
    if (it != s.labels.end())
        return &it->second;
    overlay::OverlayState *ov = overlay::state(ctx);
    if (!ov)
        return nullptr;
    if (static_cast<int>(s.labels.size()) >= kLabelCacheMax) {
        s.labels.clear(); /* image ids are reused from the start */
        s.next_label = 0;
    }
    Label l;
    l.image = kLabelImageBase + s.next_label++;
    void *px = nullptr;
    int32_t w = 0, h = 0;
    if (ctx.host.rasterize_text &&
        ctx.host.rasterize_text(ctx.host.user, name.c_str(), 0, kLabelRgba, &px, &w, &h) && px &&
        w > 0 && h > 0) {
        ov->list.set_image(l.image, w, h, px);
        l.w = w;
        l.h = h;
        l.raster = true;
    } else {
        l.w = static_cast<int>(name.size()) * overlay::kFontCellW;
        l.h = overlay::kFontCellH;
    }
    if (px && ctx.host.free_buffer)
        ctx.host.free_buffer(ctx.host.user, px);
    return &(s.labels[name] = l);
}

void survey(Ctx &ctx, State &s, bool combat) {
    std::vector<fgp_object> set =
        world::candidates(ctx, combat ? world::Set::Targets : world::Set::Interactable);
    std::set<fgp_handle> now;
    overlay::OverlayState *ov = overlay::state(ctx);
    for (const fgp_object &o : set) {
        now.insert(o.handle);
        const int32_t hl = world::highlight_of(ctx, o.handle);
        if (hl == FGP_HL_FOCUS)
            continue; /* the focus keeps its outline and its own full label */
        if (hl != FGP_HL_FAINT)
            world::highlight(ctx, o.handle, FGP_HL_FAINT);
        s.faint.insert(o.handle);
        if (!ov)
            continue;
        const std::string name(o.name, strnlen(o.name, sizeof o.name));
        if (name.empty())
            continue;
        const Label *l = label_for(ctx, s, name);
        if (!l)
            continue;
        const int x = o.sprite_rect.x + o.sprite_rect.w / 2 - l->w / 2;
        const int y = o.sprite_rect.y - l->h - 3;
        ov->list.rect_fill(FGP_SPACE_LOGICAL, {x - 2, y - 1, l->w + 4, l->h + 2}, kLabelBack);
        if (l->raster)
            ov->list.image(FGP_SPACE_LOGICAL, l->image, {0, 0, l->w, l->h}, {x, y, l->w, l->h});
        else
            ov->list.text(FGP_SPACE_LOGICAL, x, y, name.c_str(), kLabelRgba);
    }
    for (auto it = s.faint.begin(); it != s.faint.end();) {
        if (now.count(*it)) {
            ++it;
            continue;
        }
        if (world::highlight_of(ctx, *it) == FGP_HL_FAINT)
            world::highlight(ctx, *it, FGP_HL_NONE);
        it = s.faint.erase(it);
    }
    s.survey_count = static_cast<int>(now.size());
}

void draw_arrow(Ctx &ctx, State &s) {
    overlay::OverlayState *ov = overlay::state(ctx);
    if (!ov)
        return;
    int ex = 0, ey = 0;
    edge_point(s.view, kArrowInset, s.sx, s.sy, &ex, &ey);
    const double dx = s.sx - (s.view.x + s.view.w / 2.0), dy = s.sy - (s.view.y + s.view.h / 2.0);
    const double len = std::sqrt(dx * dx + dy * dy);
    if (len < 1)
        return;
    const double ux = dx / len, uy = dy / len;
    const int bx = ex - static_cast<int>(std::lround(ux * kArrowLen));
    const int by = ey - static_cast<int>(std::lround(uy * kArrowLen));
    fgp_point pts[4] = {
        {ex, ey},
        {bx - static_cast<int>(std::lround(uy * kArrowHalf)),
         by + static_cast<int>(std::lround(ux * kArrowHalf))},
        {bx + static_cast<int>(std::lround(uy * kArrowHalf)),
         by - static_cast<int>(std::lround(ux * kArrowHalf))},
        {ex, ey},
    };
    const uint32_t fg = static_cast<uint32_t>(tv(ctx, s.t_arrow));
    const uint32_t rim = static_cast<uint32_t>(tv(ctx, s.t_rim));
    ov->list.polyline(FGP_SPACE_LOGICAL, pts, 4, rim, 5);
    ov->list.polyline(FGP_SPACE_LOGICAL, pts, 4, fg, 3);
}

/* Read the view and the subject's point. false when the camera tile is unknown. */
bool read_view(Ctx &ctx, State &s, bool combat) {
    const fgp_host_state &hs = ctx.host_state;
    fgp_tile_info ti;
    std::memset(&ti, 0, sizeof ti);
    if (hs.camera_center_tile < 0 || !ctx.host.query_tile ||
        !ctx.host.query_tile(ctx.host.user, hs.camera_center_tile, &ti) || !ti.valid)
        return false;
    s.cx = ti.x;
    s.cy = ti.y;
    if (s.px) {
        /* the fixed view centre: where the centre tile is drawn with no residual */
        s.cx -= hs.map_offset_x;
        s.cy -= hs.map_offset_y;
    }
    const int vh = std::max(1, std::min(hs.screen_h > 0 ? hs.screen_h : 2 * s.cy, 2 * s.cy));
    s.view = {0, 0, hs.screen_w > 0 ? hs.screen_w : 2 * s.cx, vh};
    s.subject_dest = false;
    s.sx = hs.player_x;
    s.sy = hs.player_y;
    if (combat && s.subject_tile >= 0) {
        fgp_tile_info d;
        std::memset(&d, 0, sizeof d);
        if (ctx.host.query_tile(ctx.host.user, s.subject_tile, &d) && d.valid) {
            s.sx = d.x;
            s.subject_dest = true;
            s.sy = d.y;
        }
    }
    return true;
}

/* px mode: the view centre and the filtered subject relative to the anchor tile (after
   read_view). A jump of more than half a screen (a teleport) snaps the filter. */
void track_px(Ctx &ctx, State &s, uint64_t dt_us) {
    const fgp_host_state &hs = ctx.host_state;
    fgp_tile_info a;
    std::memset(&a, 0, sizeof a);
    if (s.anchor_tile < 0 || !ctx.host.query_tile(ctx.host.user, s.anchor_tile, &a) || !a.valid) {
        /* re-anchor on the centre tile (read_view found it valid): the positions jump */
        s.anchor_tile = hs.camera_center_tile;
        std::memset(&a, 0, sizeof a);
        ctx.host.query_tile(ctx.host.user, s.anchor_tile, &a);
        s.subj.init = false;
    }
    s.view_x = s.cx - a.x;
    s.view_y = s.cy - a.y;
    s.player_fx = hs.player_x - a.x;
    s.player_fy = hs.player_y - a.y;
    const float tx = static_cast<float>(s.sx - a.x), ty = static_cast<float>(s.sy - a.y);
    s.raw_x = tx;
    s.raw_y = ty;
    const float jump = static_cast<float>(hs.screen_h > 0 ? hs.screen_h : s.view.h) / 2;
    if (std::fabs(tx - s.subj.x) > jump || std::fabs(ty - s.subj.y) > jump)
        s.subj.init = false;
    smooth_step(s.subj, tx, ty, static_cast<float>(tv(ctx, s.t_smooth) / kMsPerS),
                static_cast<float>(double(dt_us) / kUsPerS));
}

/* px camera: the view rests on the grid; it stays until the rest ends (see State::rest_*). */
void hold_rest(State &s) {
    s.rest_hold = true;
}

/* px camera: the move towards the grid at rest (camera.settle_*), into pend_px. Candidates put
   the residual (map_offset) at 0 on this grid position or a neighbour. Follow: the nearest that
   keeps the subject in the box, else (a box under a step) the nearest, with follow waiting for
   the settle and the hold after it. Parked (LT released: the camera stays put): the nearest only,
   within half a step. A direction refused at this (centre, player) pair is not a candidate. */
void settle_px(Ctx &ctx, State &s, int hw, int hh, bool follow) {
    const fgp_host_state &hs = ctx.host_state;
    const uint64_t now = ctx.now_us;
    const double settle_us = tv(ctx, s.t_settle) * kUsPerMs;
    if (s.settling) {
        if (settle_us <= 0) {
            s.settling = false;
            s.settled = true;
            return;
        }
    } else {
        if (s.settled || s.rest_hold || settle_us <= 0)
            return;
        const double delay_us = tv(ctx, s.t_settle_delay) * kUsPerMs;
        if (double(now - std::max(s.rest_since, s.moved_us)) < delay_us)
            return;
        /* and the filter has arrived on the point: a target chosen on a lagging point would be
           pushed past by the rest of its travel, and follow would move the view back */
        if (std::fabs(s.subj.x - s.raw_x) >= 1 || std::fabs(s.subj.y - s.raw_y) >= 1)
            return;
        const bool blocked =
            hs.camera_center_tile == s.blocked_center && hs.player_tile == s.blocked_player;
        const float ox = s.subj.x - float(s.view_x), oy = s.subj.y - float(s.view_y);
        bool found = false, found_in = false;
        int best = 0, bx = 0, by = 0;
        for (int k = -1; k <= 1; ++k)
            for (int j = -1; j <= 1; ++j) {
                const int dx = hs.map_offset_x + k * kStepX, dy = hs.map_offset_y + j * kStepY;
                if (blocked &&
                    ((dx && sign(dx) == s.blocked_sx) || (dy && sign(dy) == s.blocked_sy)))
                    continue;
                if (!follow && (2 * std::abs(dx) > kStepX || 2 * std::abs(dy) > kStepY))
                    continue; /* parked: the nearest grid position only */
                const bool in = !follow || (std::fabs(ox - float(dx)) <= float(hw) &&
                                            std::fabs(oy - float(dy)) <= float(hh));
                const int cost = std::abs(dx) + std::abs(dy);
                if (!found || (in && !found_in) || (in == found_in && cost < best)) {
                    found = true;
                    found_in = in;
                    best = cost;
                    bx = dx;
                    by = dy;
                }
            }
        s.settled = true; /* one settle per rest */
        if (!found)
            return;
        if (bx == 0 && by == 0) {
            hold_rest(s); /* already on the grid */
            return;
        }
        s.settling = true;
        s.settle_over = !found_in; /* follow: the subject ends past the box; follow waits */
        s.settle_dx = bx;
        s.settle_dy = by;
        s.settle_from_x = s.view_x;
        s.settle_from_y = s.view_y;
        s.settle_t0 = now;
    }
    const double e = smoothstep(double(now - s.settle_t0) / settle_us);
    const int wx = s.settle_from_x + static_cast<int>(std::lround(s.settle_dx * e));
    const int wy = s.settle_from_y + static_cast<int>(std::lround(s.settle_dy * e));
    s.pend_px_x = wx - s.view_x;
    s.pend_px_y = wy - s.view_y;
    s.pend_settle = s.pend_px_x != 0 || s.pend_px_y != 0;
    if (e >= 1) {
        s.settling = false; /* the last step; settled stays until the subject moves */
        hold_rest(s);
    }
}

void cam_tick(Ctx &ctx, void *p, uint64_t now) {
    State &s = *static_cast<State *>(p);
    const uint64_t dt = s.last_us ? std::min(now - s.last_us, kMaxDtUs) : 0;
    s.last_us = now;
    const fgp_host_state &hs = ctx.host_state;

    if (!s.have_gen || hs.map_generation != s.map_gen) {
        if (s.have_gen) {
            s.faint.clear(); /* the candidates module drops its outlines on a map change */
            s.labels.clear();
            s.next_label = 0;
            s.mode = Mode::Follow;
            s.pend_dx = s.pend_dy = 0;
            s.pend_center = s.pend_cut = false;
            s.subject_tile = -1;
        }
        s.map_gen = hs.map_generation;
        s.have_gen = true;
        s.px_asked = false; /* asked again on a new map (the host may have changed) */
        s.pend_px_x = s.pend_px_y = 0;
        s.anchor_tile = -1;
        s.subj.init = false;
        s.rest_init = s.settling = s.settled = s.rest_hold = s.vt_init = false;
    }
    if (!s.px_asked && hs.player_tile >= 0) {
        int32_t v = 0;
        s.px = ctx.host.query_int &&
               ctx.host.query_int(ctx.host.user, "camera.scroll_px", 0, &v) == 1 && v == 1;
        s.px_asked = true;
        if (!s.px && !s.px_logged) {
            s.px_logged = true;
            logf(ctx, FGP_LOG_INFO,
                 "camera: the host has no camera.scroll_px; the view moves in whole tile steps");
        }
    }

    const int base = context::base(ctx);
    bool turn_boundary = false;
    if (const uint32_t tg = context::turn_generation(ctx); tg != s.turn_gen) {
        /* B3: the player's turn ended since the last tick; no tick saw the other turns */
        s.turn_gen = tg;
        turn_boundary = true;
        if (s.last_base == s.ctx_turn)
            s.last_base = s.ctx_wait;
    }
    const bool combat = in_combat(s, base);
    const bool was_combat = in_combat(s, s.last_base);
    const bool turn_start = base == s.ctx_turn && s.last_base != s.ctx_turn;
    const bool base_changed = base != s.last_base;
    s.last_base = base;
    if (turn_boundary || (base_changed && combat && was_combat)) {
        /* a combat turn boundary: a settle or a follow move refused by the enemy-turn gate (the
           host takes no scroll while the engine's own scrolling is off) is tried again, so the
           view does not rest off the grid until the subject moves */
        s.blocked_center = s.blocked_player = -2;
        if (!s.settling && (hs.map_offset_x != 0 || hs.map_offset_y != 0))
            s.settled = s.rest_hold = false;
    }

    s.on_map = hs.player_tile >= 0 && hs.screen_tag == nullptr && world_base(ctx, s, base);
    const bool look_up = contains(context::overlays(ctx), s.ctx_look);

    /* look follows the world.look overlay (held LT, or toggled) */
    if (look_up && s.mode != Mode::Look && s.on_map)
        enter_look(ctx, s);
    else if (s.mode == Mode::Look && (!look_up || !s.on_map)) {
        if (s.toggled && look_up)
            context::pop(ctx, s.ctx_look);
        s.toggled = false;
        leave_look(ctx, s);
    }

    if (!s.on_map) {
        s.arrow = false;
        s.view_ok = false;
        s.pend_dx = s.pend_dy = 0;
        s.pend_px_x = s.pend_px_y = 0;
        s.settling = s.vt_init = false;
        return;
    }

    /* actions */
    const double tap_us = tv(ctx, s.t_tap) * tv(ctx, s.t_hold_scale) * kUsPerMs;
    /* F1: no input centres the view in someone else's turn (vanilla: only the edge scroll) */
    const bool waiting = base >= 0 && base == s.ctx_wait;
    for (const bindings::ActionEvent &e : bindings::actions(ctx)) {
        const std::string &id = e.action->name;
        if (id == "camera.center") {
            if (waiting)
                s.wait_ignored++;
            else
                center_now(s);
        } else if (id == "camera.look_toggle" && e.phase == bindings::Phase::Press) {
            if (s.mode != Mode::Look) {
                if (context::push(ctx, s.ctx_look)) {
                    s.toggled = true;
                    enter_look(ctx, s);
                }
            } else {
                const bool quick = double(ctx.now_us - s.look_since) < tap_us && !s.panned;
                context::pop(ctx, s.ctx_look);
                s.toggled = false;
                leave_look(ctx, s);
                if (quick && waiting)
                    s.wait_ignored++;
                else if (quick)
                    center_now(s); /* double tap */
            }
        }
    }

    if (base_changed && tv(ctx, s.t_on_turn) != 0 && combat && (turn_start || !was_combat))
        center_now(s);

    s.view_ok = read_view(ctx, s, combat);
    if (!s.view_ok) {
        s.vt_init = false;
        s.arrow = false;
        return;
    }
    /* px: tap and turn recentres use the return ease (camera.recenter_ms; 0 = the CENTER_ON cut,
       as on the step path); in someone else's turn the recentre waits, as the cut does */
    if (s.px && s.pend_center && !s.pend_cut && !waiting && tv(ctx, s.t_recenter) > 0) {
        s.pend_center = false;
        start_ease(ctx, s);
        s.ret_player =
            true; /* the same target as the cut (CENTER_ON -1): only the timing differs */
    }
    s.pend_settle = false;
    if (s.px) {
        track_px(ctx, s, dt);
        if (!s.rest_init || (hs.player_flags & FGP_PF_MOVING) || hs.player_tile != s.rest_tile ||
            s.subject_tile != s.rest_subject) {
            /* the subject moved (a new tile, walking, a new combat destination): a new rest
               begins; a running settle stops (follow takes over) and the hold ends */
            s.rest_init = true;
            s.rest_tile = hs.player_tile;
            s.rest_subject = s.subject_tile;
            s.rest_since = now;
            s.settling = s.settled = s.rest_hold = false;
        }
        auto within = [](int moved, int asked) {
            return asked >= 0 ? moved >= 0 && moved <= asked : moved <= 0 && moved >= asked;
        };
        if (s.vt_init &&
            (!within(s.view_x - s.vt_x, s.vt_cmd_x) || !within(s.view_y - s.vt_y, s.vt_cmd_y))) {
            /* moved by something else: a running settle's plan is stale and a hold is off the
               mark; settle again once the view has been still for camera.settle_delay_ms (so a
               mouse that keeps scrolling is never fought). A settle that ended short at a map
               limit is not retried: the view did not move since. */
            s.moved_us = now;
            s.settling = s.settled = s.rest_hold = false;
        }
        s.vt_init = true;
        s.vt_x = s.view_x;
        s.vt_y = s.view_y;
        s.vt_cmd_x = s.vt_cmd_y = 0;
        if (s.mode == Mode::Look || s.mode == Mode::Return)
            s.settling = s.settled = s.rest_hold = false; /* the settle runs at rest after these */
    }
    const int offx = s.sx - s.cx, offy = s.sy - s.cy;
    const double kx = hs.screen_w > 0 ? hs.screen_w / kRefW : 1.0;
    const double ky = hs.screen_h > 0 ? hs.screen_h / kRefH : 1.0;
    const int hw = static_cast<int>(tv(ctx, s.t_box_w) * kx / 2);
    const int hh = static_cast<int>(tv(ctx, s.t_box_h) * ky / 2);

    switch (s.mode) {
    case Mode::Look: {
        float x = 0, y = 0;
        bindings::stick(ctx, bindings::Role::Pan, &x, &y);
        if (tv(ctx, s.t_inv_x) != 0)
            x = -x;
        if (tv(ctx, s.t_inv_y) != 0)
            y = -y;
        const double speed = tv(ctx, s.t_speed) * double(std::max(0, hs.screen_h));
        s.acc_x += static_cast<float>(x * speed * double(dt) / kUsPerS);
        s.acc_y += static_cast<float>(y * speed * double(dt) / kUsPerS);
        /* whole tile steps, or (px) whole px; the fraction carries */
        const int ux = s.px ? 1 : kStepX, uy = s.px ? 1 : kStepY;
        const int stx = static_cast<int>(s.acc_x / float(ux));
        const int sty = static_cast<int>(s.acc_y / float(uy));
        s.acc_x -= float(stx * ux);
        s.acc_y -= float(sty * uy);
        if (x == 0)
            s.acc_x = 0;
        if (y == 0)
            s.acc_y = 0;
        if (stx || sty) {
            if (s.px) {
                s.pend_px_x += stx;
                s.pend_px_y += sty;
            } else {
                s.pend_dx += stx;
                s.pend_dy += sty;
            }
            s.panned = true;
            gesture::Engine *eng = gesture::engine(ctx);
            if (eng && eng->held_mode() >= 0)
                eng->mark_used(eng->held_mode()); /* the LT release is no longer a tap */
        }
        if (tv(ctx, s.t_survey) != 0)
            survey(ctx, s, combat);
        else if (!s.faint.empty())
            clear_survey(ctx, s);
        break;
    }
    case Mode::Parked:
        if (tv(ctx, s.t_return) == 0 && ((s.parked_tile >= 0 && hs.player_tile != s.parked_tile) ||
                                         (hs.player_flags & FGP_PF_MOVING)))
            begin_return(ctx, s);
        if (s.mode != Mode::Return) {
            if (s.px && tv(ctx, s.t_follow) != 0)
                settle_px(ctx, s, hw, hh, false);
            break;
        }
        [[fallthrough]]; /* the return starts this tick */
    case Mode::Return: {
        const uint64_t ease_us = static_cast<uint64_t>(tv(ctx, s.t_recenter) * kUsPerMs);
        if (s.px) {
            /* ease S - C to 0: smoothstep on the start offset, the subject tracked as it moves;
               done within 1 px, or after a second ease time (a limit that holds one axis) */
            /* a recentre targets the player (the combat destination M02 may be the subject);
               otherwise the (filtered) subject */
            const bool to_player = s.ret_player && s.subject_dest;
            const float tx = to_player ? float(s.player_fx) : s.subj.x;
            const float ty = to_player ? float(s.player_fy) : s.subj.y;
            const float ox = tx - float(s.view_x), oy = ty - float(s.view_y);
            if (!s.ret_init) {
                s.ret_init = true;
                s.ret_x0 = ox;
                s.ret_y0 = oy;
            }
            const bool done = std::fabs(ox) <= 1 && std::fabs(oy) <= 1;
            if (done || now > s.ease_end + ease_us + kMaxDtUs) {
                /* a recentre that timed out with the player still off the view: the cut */
                const bool off = hs.player_x < s.view.x || hs.player_y < s.view.y ||
                                 hs.player_x >= s.view.x + s.view.w ||
                                 hs.player_y >= s.view.y + s.view.h;
                if (!done && s.ret_player && off)
                    cut_now(s);
                else
                    s.mode = Mode::Follow;
                break;
            }
            const uint64_t left = s.ease_end > now ? s.ease_end - now : 0;
            const double keep = ease_us ? 1 - smoothstep(1 - double(left) / double(ease_us)) : 0;
            s.pend_px_x = static_cast<int>(std::lround(ox - s.ret_x0 * keep));
            s.pend_px_y = static_cast<int>(std::lround(oy - s.ret_y0 * keep));
            break;
        }
        const int rx = nearest_steps(offx, kStepX);
        const int ry = nearest_steps(offy, kStepY);
        /* done; or a second ease time has passed (steps that do not move the view as planned,
           e.g. at an EDG edge, never keep it returning) */
        if ((rx == 0 && ry == 0) || now > s.ease_end + ease_us + kMaxDtUs) {
            s.mode = Mode::Follow;
            break;
        }
        const uint64_t left = s.ease_end > now ? s.ease_end - now : 0;
        s.pend_dx = ease_steps(rx, left, dt, &s.carry_x);
        s.pend_dy = ease_steps(ry, left, dt, &s.carry_y);
        break;
    }
    case Mode::Follow: {
        if (tv(ctx, s.t_follow) == 0 || s.pend_center)
            break;
        const bool blocked =
            hs.camera_center_tile == s.blocked_center && hs.player_tile == s.blocked_player;
        if (s.px) {
            /* the filtered subject against the view centre: move by exactly the overflow */
            if (s.rest_hold) {
                s.pend_px_x = s.pend_px_y = 0; /* at rest on the grid: the idle animation moves
                                                  the point, not the player */
                break;
            }
            if (s.settling && s.settle_over) {
                /* settling to a grid position past the box (a box under a step): follow waits */
                s.pend_px_x = s.pend_px_y = 0;
                settle_px(ctx, s, hw, hh, true);
                break;
            }
            const int mx = overflow_px(s.subj.x - float(s.view_x), hw);
            const int my = overflow_px(s.subj.y - float(s.view_y), hh);
            /* only the refused direction waits: the other axis keeps following */
            s.pend_px_x = blocked && sign(mx) == s.blocked_sx ? 0 : mx;
            s.pend_px_y = blocked && sign(my) == s.blocked_sy ? 0 : my;
            if (mx || my)
                s.settling = s.settled = false; /* the subject is past the box: follow */
            else
                settle_px(ctx, s, hw, hh, true);
            break;
        }
        const int fx = follow_steps(offx, hw, kStepX);
        const int fy = follow_steps(offy, hh, kStepY);
        if ((fx || fy) && !blocked) {
            s.pend_dx = fx;
            s.pend_dy = fy;
        } else {
            s.pend_dx = s.pend_dy = 0;
        }
        break;
    }
    }

    s.arrow = s.sx < s.view.x || s.sy < s.view.y || s.sx >= s.view.x + s.view.w ||
              s.sy >= s.view.y + s.view.h;
    if (s.arrow)
        draw_arrow(ctx, s);
}

/* Perform a SCROLL_MAP or SCROLL_PX; 0 is a refusal (nothing moved). */
void scroll(Ctx &ctx, State &s, fgp_command &c) {
    s.last_dx = c.arg;
    s.last_dy = c.arg2;
    s.last_result = ctx.host.perform(ctx.host.user, &c);
    s.scrolls++;
    if (!s.last_result) {
        s.refused++;
        if (c.type == FGP_CMD_SCROLL_PX && s.pend_settle) {
            /* a limit: the refused axes keep what they reached, the others finish; with
               nothing left it ends (settled stays: not retried until the subject moves) */
            if (c.arg != 0)
                s.settle_dx = s.view_x - s.settle_from_x;
            if (c.arg2 != 0)
                s.settle_dy = s.view_y - s.settle_from_y;
            if (s.view_x - s.settle_from_x == s.settle_dx &&
                s.view_y - s.settle_from_y == s.settle_dy) {
                s.settling = false;
                if (s.settle_over)
                    hold_rest(s); /* past the box: follow must not pull it back and retry */
            }
        }
        if (s.mode == Mode::Return) {
            /* the view cannot get closer: a map limit. A recentre (tap / turn) falls back to the
               CENTER_ON cut, as the step path does */
            if (c.type == FGP_CMD_SCROLL_PX && s.ret_player)
                cut_now(s);
            else
                s.mode = Mode::Follow;
        } else if (s.mode == Mode::Follow) {
            const bool again = s.blocked_center == ctx.host_state.camera_center_tile &&
                               s.blocked_player == ctx.host_state.player_tile;
            s.blocked_center = ctx.host_state.camera_center_tile;
            s.blocked_player = ctx.host_state.player_tile;
            /* px: a direction stays refused at this pair until it changes (an axis left out of
               this move keeps what an earlier refusal found) */
            const bool px = c.type == FGP_CMD_SCROLL_PX;
            if (!again || c.arg != 0)
                s.blocked_sx = px ? sign(c.arg) : 0;
            if (!again || c.arg2 != 0)
                s.blocked_sy = px ? sign(c.arg2) : 0;
        } else if (s.mode == Mode::Look) {
            s.acc_x = s.acc_y = 0;
        }
    } else {
        s.blocked_center = s.blocked_player = -2;
    }
}

void cam_safe_point(Ctx &ctx, void *p, fgp_phase phase) {
    State &s = *static_cast<State *>(p);
    if (!(phase & (FGP_PHASE_WORLD | FGP_PHASE_COMBAT_TURN | FGP_PHASE_COMBAT_WAIT)) ||
        !ctx.host.perform || !s.on_map || !s.view_ok)
        return;
    /* F1: in the other combatants' turns only scrolls run (the engine's edge scroll works then);
       a pending recentre waits for the player's turn */
    const bool wait = phase == FGP_PHASE_COMBAT_WAIT;
    fgp_command c;
    std::memset(&c, 0, sizeof c);
    c.struct_size = sizeof c;
    c.phases = FGP_PHASE_WORLD | FGP_PHASE_COMBAT_TURN;
    c.map_generation = ctx.host_state.map_generation;
    c.target = FGP_HANDLE_NONE;
    if (s.pend_center && !wait) {
        s.pend_center = false;
        s.pend_cut = false;
        c.type = FGP_CMD_CENTER_ON;
        c.arg = -1;
        s.last_result = ctx.host.perform(ctx.host.user, &c);
        s.centers++;
        s.blocked_center = s.blocked_player = -2;
        s.subj.init = false; /* the filter snaps: no lag to chase after the cut */
        s.moved_us = ctx.now_us;
        s.settling = s.settled = s.rest_hold = s.vt_init = false;
        return;
    }
    c.phases |= FGP_PHASE_COMBAT_WAIT;
    if (s.pend_px_x != 0 || s.pend_px_y != 0) {
        c.type = FGP_CMD_SCROLL_PX;
        c.arg = s.pend_px_x;
        c.arg2 = s.pend_px_y;
        s.pend_px_x = s.pend_px_y = 0;
        s.vt_cmd_x = c.arg;
        s.vt_cmd_y = c.arg2;
        if (s.pend_settle) {
            s.settle_moves++;
            s.settle_px_x += c.arg;
            s.settle_px_y += c.arg2;
        }
        scroll(ctx, s, c);
        s.scroll_px_requested += static_cast<uint64_t>(std::max(std::abs(c.arg), std::abs(c.arg2)));
        if (!s.pend_settle) {
            s.moved_us = ctx.now_us; /* the settle waits for the camera to be still too */
            s.settled = false;       /* and runs again after any other move */
        }
        s.pend_settle = false;
    }
    if (s.pend_dx != 0 || s.pend_dy != 0) {
        c.type = FGP_CMD_SCROLL_MAP;
        c.arg = s.pend_dx;
        c.arg2 = s.pend_dy;
        s.pend_dx = s.pend_dy = 0;
        scroll(ctx, s, c);
        s.scroll_steps += static_cast<uint64_t>(std::max(std::abs(c.arg), std::abs(c.arg2)));
    }
}

void cam_reset(Ctx &ctx, void *p, ResetReason why) {
    State &s = *static_cast<State *>(p);
    s.pend_dx = s.pend_dy = 0;
    s.pend_px_x = s.pend_px_y = 0;
    s.acc_x = s.acc_y = 0;
    s.settling = false;
    if (why == ResetReason::MapChange) {
        s.faint.clear();
        s.mode = Mode::Follow;
        s.pend_center = s.pend_cut = false;
    }
    (void)ctx;
}

bool cam_init(Ctx &ctx, void **state) {
    (void)ctx;
    *state = new State();
    return true;
}

void cam_start(Ctx &ctx, void *p) {
    State &s = *static_cast<State *>(p);
    s.t_follow = tunables::find(ctx, "camera.follow");
    s.t_speed = tunables::find(ctx, "camera.pan_speed");
    s.t_recenter = tunables::find(ctx, "camera.recenter_ms");
    s.t_box_w = tunables::find(ctx, "camera.dead_box_w");
    s.t_box_h = tunables::find(ctx, "camera.dead_box_h");
    s.t_survey = tunables::find(ctx, "camera.look_survey");
    s.t_tap = tunables::find(ctx, "camera.tap_ms");
    s.t_return = tunables::find(ctx, "camera.return_mode");
    s.t_on_turn = tunables::find(ctx, "camera.recenter_on_turn");
    s.t_inv_x = tunables::find(ctx, "camera.invert_x");
    s.t_inv_y = tunables::find(ctx, "camera.invert_y");
    s.t_smooth = tunables::find(ctx, "camera.smooth_ms");
    s.t_settle_delay = tunables::find(ctx, "camera.settle_delay_ms");
    s.t_settle = tunables::find(ctx, "camera.settle_ms");
    s.t_hold_scale = tunables::find(ctx, "hold.scale");
    s.t_arrow = tunables::find(ctx, "overlay.focus_color");
    s.t_rim = tunables::find(ctx, "overlay.focus_rim_color");
    s.ctx_look = context::find(ctx, "world.look");
    s.ctx_turn = context::find(ctx, "combat.turn");
    s.ctx_wait = context::find(ctx, "combat.wait");
    s.ctx_world = context::find(ctx, "world");
}

void cam_dump(Ctx &ctx, void *p, cJSON *obj) {
    (void)ctx;
    State &s = *static_cast<State *>(p);
    cJSON_AddStringToObject(obj, "state", mode_name(s.mode));
    cJSON_AddBoolToObject(obj, "on_map", s.on_map);
    cJSON_AddBoolToObject(obj, "toggled", s.toggled);
    cJSON_AddBoolToObject(obj, "panned", s.panned);
    cJSON *v = cJSON_AddObjectToObject(obj, "view");
    cJSON_AddBoolToObject(v, "valid", s.view_ok);
    cJSON_AddNumberToObject(v, "w", s.view.w);
    cJSON_AddNumberToObject(v, "h", s.view.h);
    cJSON_AddNumberToObject(v, "cx", s.cx);
    cJSON_AddNumberToObject(v, "cy", s.cy);
    cJSON *sub = cJSON_AddObjectToObject(obj, "subject");
    cJSON_AddNumberToObject(sub, "tile", s.subject_tile);
    cJSON_AddNumberToObject(sub, "x", s.sx);
    cJSON_AddNumberToObject(sub, "y", s.sy);
    cJSON_AddNumberToObject(sub, "dx", s.sx - s.cx);
    cJSON_AddNumberToObject(sub, "dy", s.sy - s.cy);
    cJSON *px = cJSON_AddObjectToObject(obj, "px");
    cJSON_AddBoolToObject(px, "on", s.px);
    cJSON_AddNumberToObject(px, "anchor_tile", s.anchor_tile);
    cJSON_AddNumberToObject(px, "view_x", s.view_x);
    cJSON_AddNumberToObject(px, "view_y", s.view_y);
    cJSON_AddNumberToObject(px, "subj_x", s.subj.x);
    cJSON_AddNumberToObject(px, "subj_y", s.subj.y);
    cJSON_AddBoolToObject(px, "settling", s.settling);
    cJSON_AddBoolToObject(px, "rest_hold", s.rest_hold);
    cJSON_AddNumberToObject(px, "settle_dx", s.settle_dx);
    cJSON_AddNumberToObject(px, "settle_dy", s.settle_dy);
    cJSON_AddBoolToObject(obj, "edge_arrow", s.arrow);
    cJSON_AddNumberToObject(obj, "parked_tile", s.parked_tile);
    cJSON_AddNumberToObject(obj, "survey_count", s.survey_count);
    cJSON_AddNumberToObject(obj, "survey_faint", static_cast<double>(s.faint.size()));
    cJSON *c = cJSON_AddObjectToObject(obj, "counters");
    cJSON_AddNumberToObject(c, "scrolls", static_cast<double>(s.scrolls));
    cJSON_AddNumberToObject(c, "scroll_steps", static_cast<double>(s.scroll_steps));
    cJSON_AddNumberToObject(c, "scroll_px_requested", static_cast<double>(s.scroll_px_requested));
    cJSON_AddNumberToObject(c, "refused", static_cast<double>(s.refused));
    cJSON_AddNumberToObject(c, "centers", static_cast<double>(s.centers));
    cJSON_AddNumberToObject(c, "returns", static_cast<double>(s.returns));
    cJSON_AddNumberToObject(c, "looks", static_cast<double>(s.looks));
    cJSON_AddNumberToObject(c, "wait_ignored", static_cast<double>(s.wait_ignored));
    cJSON *l = cJSON_AddObjectToObject(obj, "last");
    cJSON_AddNumberToObject(l, "dx", s.last_dx);
    cJSON_AddNumberToObject(l, "dy", s.last_dy);
    cJSON_AddNumberToObject(l, "result", s.last_result);
}

void cam_shutdown(Ctx &ctx, void *p) {
    (void)ctx;
    delete static_cast<State *>(p);
}

State *st_of(Ctx &ctx) {
    return module_state<State>(ctx, fgp_module_camera);
}

} // namespace

const char *mode_name(Mode m) {
    switch (m) {
    case Mode::Follow:
        return "follow";
    case Mode::Look:
        return "look";
    case Mode::Parked:
        return "parked";
    case Mode::Return:
        return "return";
    }
    return "follow";
}

Mode mode(Ctx &ctx) {
    State *s = st_of(ctx);
    return s ? s->mode : Mode::Follow;
}

Probe probe(Ctx &ctx) {
    Probe p;
    if (const State *s = st_of(ctx)) {
        p.mode = s->mode;
        p.scrolls = s->scrolls;
        p.scroll_steps = s->scroll_steps;
        p.refused = s->refused;
        p.centers = s->centers;
        p.last_dx = s->last_dx;
        p.last_dy = s->last_dy;
        p.last_result = s->last_result;
        p.on_map = s->on_map;
        p.px = s->px;
        p.settle_moves = s->settle_moves;
        p.settle_px_x = s->settle_px_x;
        p.settle_px_y = s->settle_px_y;
    }
    return p;
}

void set_subject_tile(Ctx &ctx, int32_t tile) {
    if (State *s = st_of(ctx))
        s->subject_tile = tile;
}

int nearest_steps(int offset_px, int step_px) {
    if (step_px <= 0)
        return 0;
    const int mag = std::abs(offset_px);
    int n = mag / step_px;
    if ((mag % step_px) * 2 > step_px)
        ++n; /* ties go towards zero: a half-step offset needs no scroll */
    return offset_px < 0 ? -n : n;
}

int follow_steps(int offset_px, int half_px, int step_px) {
    if (step_px <= 0)
        return 0;
    const int over = std::abs(offset_px) - std::max(0, half_px);
    if (over <= 0)
        return 0;
    const int n = (over + step_px - 1) / step_px;
    return offset_px > 0 ? n : -n;
}

int ease_steps(int remaining, uint64_t left_us, uint64_t dt_us, double *carry) {
    if (remaining == 0 || left_us <= dt_us) {
        if (carry)
            *carry = 0;
        return remaining;
    }
    double share = double(remaining) * double(dt_us) / double(left_us) + (carry ? *carry : 0);
    int n = static_cast<int>(share); /* towards zero */
    if (std::abs(n) > std::abs(remaining))
        n = remaining;
    if (carry)
        *carry = share - n;
    return n;
}

void edge_point(const fgp_rect &view, int inset, int px, int py, int *ex, int *ey) {
    const double l = view.x + inset, t = view.y + inset;
    const double r = view.x + view.w - inset, b = view.y + view.h - inset;
    const double cx = view.x + view.w / 2.0, cy = view.y + view.h / 2.0;
    const double dx = px - cx, dy = py - cy;
    double k = 0;
    bool any = false;
    if (dx != 0) {
        k = (dx > 0 ? r - cx : l - cx) / dx;
        any = true;
    }
    if (dy != 0) {
        const double ky = (dy > 0 ? b - cy : t - cy) / dy;
        k = any ? std::min(k, ky) : ky;
    }
    *ex = static_cast<int>(std::lround(cx + dx * k));
    *ey = static_cast<int>(std::lround(cy + dy * k));
}

} // namespace camera
} // namespace fgp

extern const fgp::Module fgp_module_camera = {"camera",
                                              fgp::camera::cam_init,
                                              fgp::camera::cam_start,
                                              fgp::camera::cam_tick,
                                              nullptr,
                                              fgp::camera::cam_safe_point,
                                              fgp::camera::cam_reset,
                                              fgp::camera::cam_dump,
                                              fgp::camera::cam_shutdown};
