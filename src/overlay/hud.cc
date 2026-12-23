/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* HUD: glyph badges and toasts. See hud.h. */

#include "overlay/hud.h"

#include "context/context.h"
#include "device/device.h"
#include "focus/runtime.h"
#include "input/bindings.h"
#include "input/gesture.h"
#include "overlay/drawlist.h"
#include "overlay/glyphs.h"
#include "overlay/ttf.h"
#include "pointer/arbiter.h"
#include "tuning/tunables.h"
#include "widgets/wheel.h"
#include "world/dest.h"
#include "world/focus.h"
#include "world/use.h"

#include <cJSON.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <new>
#include <set>
#include <string>
#include <vector>

namespace fgp {
namespace overlay {
namespace hud {
namespace {

/* Image ids: the glyph atlas, then a ring of text rasters. (1 = built-in font, 100 + = other
 * modules.) */
constexpr int kAtlasImage = 2;
constexpr int kTextImageFirst = 400;
constexpr int kTextImageCount = 48;
constexpr int kLabelImageFirst = kTextImageFirst + kTextImageCount; /* crisp badge words */
constexpr int kLabelImageCount = 16;
constexpr float kRefOutputH = 1080.0f; /* overlay.badge_label_px is given for a 1080-line window */
constexpr int kMinLabelEm = 8;         /* smallest crisp word, output px: still legible */

/* Layout in logical px (UX §6.1), not feel values. */
constexpr int kGap = 3;   /* between a glyph and its word, or between two badges */
constexpr int kBarH = 14; /* toast strip height (unscaled) */
constexpr int kDestTagDy =
    14; /* destination tag top below the hex centre: clears the hex cursor art */

struct Style {
    std::string set = "mono";
    int family_override = -1; /* fgp_family, -1 = auto */
    bool badges = true;
    int k = 1; /* 2 with large badges */
    bool large = false;
    int toast_ms = 0, fade_ms = 0;
    bool host_notices = true; /* overlay.host_notices */
    uint32_t badge = 0, badge_focus = 0, rim = 0, text = 0, back = 0;
    uint32_t label = 0, label_back = 0; /* the world label's colours (overlay.focus_*) */
    bool badge_labels = true;           /* words beside the focused node's badges */
    int badge_label_px = 0;
};

/* A crisp badge word (ttf, output px). */
struct LabelImg {
    std::string text;
    int em = 0;
    uint32_t rgba = 0;
    int id = 0, w = 0, h = 0;
    uint64_t used = 0;
};

struct TextImg {
    std::string text;
    uint32_t rgba = 0;
    uint32_t palette = 0;
    int id = 0, w = 0, h = 0;
    uint64_t used = 0;
};

struct State {
    uint32_t tun_gen = 0;
    Style st;
    int atlas_scale = 0;
    std::vector<TextImg> texts;
    std::vector<LabelImg> labels;
    uint64_t text_clock = 0;
    bool pad_seen = false;
    /* toast */
    std::string toast;
    uint64_t toast_until = 0;
    uint32_t disconnects = 0;
    uint32_t unmapped = 0;
    /* host notices (query_int "notice.seq"): the last seen counter, -1 before the first answer */
    int32_t notice_seq = -1;
    bool notice_known = false;
    /* last tick, for the state JSON and the audit */
    std::string world_badge;
    std::string focus_labels; /* the focused node's labelled badges, "a Wear, x Wear, ..." */
    bool fallback_badge = false;
    int badges = 0, cmds = 0, items = 0;
};

State *st_of(Ctx &ctx);

const char *const kUnmappedToast = "Controller not recognised: add it to gamecontrollerdb.txt";

/* The context chain contains `ui` or `world` (not movie, slides, credits, death or none). */
bool in_ui_or_world(Ctx &ctx) {
    const int ui = context::find(ctx, "ui"), world = context::find(ctx, "world");
    for (int i : context::chain(ctx))
        if ((ui >= 0 && i == ui) || (world >= 0 && i == world))
            return true;
    return false;
}

uint32_t col(Ctx &ctx, const char *key, uint32_t fallback) {
    return static_cast<uint32_t>(tunables::get(ctx, key, fallback));
}

void read_style(Ctx &ctx, Style &s) {
    const int style = static_cast<int>(tunables::get(ctx, "overlay.glyph_style", 0));
    s.set = style == 1 ? "coloured" : "mono";
    static const int kFamilies[] = {-1,
                                    FGP_FAMILY_XBOX,
                                    FGP_FAMILY_PLAYSTATION,
                                    FGP_FAMILY_NINTENDO,
                                    FGP_FAMILY_STEAMDECK,
                                    FGP_FAMILY_GENERIC};
    const int fam = static_cast<int>(tunables::get(ctx, "overlay.glyph_set", 0));
    s.family_override = (fam >= 0 && fam < 6) ? kFamilies[fam] : -1;
    s.badges = tunables::get(ctx, "overlay.badges", 1) != 0;
    s.large = tunables::get(ctx, "overlay.large_badges", 0) != 0;
    s.k = s.large ? 2 : 1;
    s.toast_ms = static_cast<int>(tunables::get(ctx, "overlay.toast_ms", 0));
    s.fade_ms = static_cast<int>(tunables::get(ctx, "overlay.mouse_fade_ms", 0));
    s.host_notices = tunables::get(ctx, "overlay.host_notices", 1) != 0;
    s.badge = col(ctx, "overlay.badge_color", 0x5CD65CFFu);
    s.badge_focus = col(ctx, "overlay.badge_focus_color", 0xFFB000FFu);
    s.rim = col(ctx, "overlay.badge_rim_color", 0x101010FFu);
    s.text = col(ctx, "overlay.toast_text_color", 0xE6E1C8FFu);
    s.back = col(ctx, "overlay.toast_back_color", 0x000000B4u);
    s.label = col(ctx, "overlay.focus_color", 0xFFB000FFu);
    s.label_back = col(ctx, "overlay.focus_rim_color", 0x101010FFu);
    s.badge_labels = tunables::get(ctx, "overlay.badge_labels", 1) != 0;
    s.badge_label_px = static_cast<int>(tunables::get(ctx, "overlay.badge_label_px", 0));
}

const char *family(Ctx &ctx, const Style &s) {
    return family_key(s.family_override >= 0 ? s.family_override : device::input(ctx).family);
}

uint32_t fade(uint32_t rgba, float a) {
    if (a >= 1.0f)
        return rgba;
    const uint32_t al = static_cast<uint32_t>(std::lround((rgba & 0xFFu) * std::max(0.0f, a)));
    return (rgba & 0xFFFFFF00u) | al;
}

/* ---- painting: unit coordinates mapped into a draw space ---------------------------------- */

struct Painter {
    Ctx *ctx;
    State *s;
    DrawList *dl;
    int space = FGP_SPACE_LOGICAL;
    float k = 1;        /* target px per unit */
    int ox = 0, oy = 0; /* origin, target px */
    float alpha = 1;
    int cmds_before = 0;

    fgp_rect map(int x, int y, int w, int h) const {
        const int x0 = ox + static_cast<int>(std::lround(x * k));
        const int y0 = oy + static_cast<int>(std::lround(y * k));
        const int x1 = ox + static_cast<int>(std::lround((x + w) * k));
        const int y1 = oy + static_cast<int>(std::lround((y + h) * k));
        return {x0, y0, x1 - x0, y1 - y0};
    }
    void fill(int x, int y, int w, int h, uint32_t rgba) {
        dl->rect_fill(space, map(x, y, w, h), fade(rgba, alpha));
    }
};

/* Size of a glyph in units (1x atlas px). */
bool glyph_rect(Ctx &ctx, State &s, const std::string &id, fgp_rect *r) {
    return !id.empty() && embedded_atlas().find(s.st.set, family(ctx, s.st), id, r);
}

void ensure_atlas(Ctx &ctx, State &s, DrawList &dl, int scale) {
    if (s.atlas_scale == scale && dl.has_image(kAtlasImage))
        return;
    int w = 0, h = 0;
    const std::vector<uint8_t> *px = embedded_atlas_pixels(scale, &w, &h);
    if (!px) {
        s.atlas_scale = -1;
        return;
    }
    dl.set_image(kAtlasImage, w, h, px->data());
    s.atlas_scale = scale;
    (void)ctx;
}

/* Glyph with its rim at unit (x, y). Returns the width in units. */
int paint_glyph(Painter &p, const std::string &id, int x, int y, uint32_t tint) {
    fgp_rect r;
    if (!glyph_rect(*p.ctx, *p.s, id, &r) || p.s->atlas_scale <= 0)
        return 0;
    const int n = p.s->atlas_scale;
    const fgp_rect src = {r.x * n, r.y * n, r.w * n, r.h * n};
    const uint32_t rim = fade(p.s->st.rim, p.alpha);
    static const int kOff[8][2] = {{-1, -1}, {0, -1}, {1, -1}, {-1, 0},
                                   {1, 0},   {-1, 1}, {0, 1},  {1, 1}};
    const fgp_rect d = p.map(x, y, r.w, r.h);
    const int px = std::max(1, static_cast<int>(std::lround(p.k)));
    for (const auto &o : kOff) {
        fgp_rect dd = d;
        dd.x += o[0] * px;
        dd.y += o[1] * px;
        p.dl->glyph(p.space, kAtlasImage, src, dd, rim);
    }
    const uint32_t t = p.s->st.set == "coloured" ? 0xFFFFFFFFu : tint;
    p.dl->glyph(p.space, kAtlasImage, src, d, fade(t, p.alpha));
    return r.w;
}

/* The hold arc: the lower half of a ring around the glyph. */
void paint_hold_arc(Painter &p, int x, int y, int w, int h, uint32_t tint) {
    const fgp_rect r = p.map(x - 1, y + h / 2, w + 2, h / 2 + 3);
    p.dl->arc(p.space, {r.x, r.y - r.h, r.w, r.h * 2}, 90000, 180000, fade(tint, p.alpha),
              std::max(1, static_cast<int>(std::lround(p.k))));
}

/* ---- text ---------------------------------------------------------------------------------- */

const TextImg *raster(Ctx &ctx, State &s, DrawList &dl, const std::string &text, uint32_t rgba) {
    if (!ctx.host.rasterize_text || !ctx.host.free_buffer || text.empty())
        return nullptr;
    const uint32_t pal = ctx.host_state.palette_generation;
    for (TextImg &t : s.texts)
        if (t.text == text && t.rgba == rgba && t.palette == pal) {
            t.used = ++s.text_clock;
            return &t;
        }
    void *px = nullptr;
    int32_t w = 0, h = 0;
    const int ok = ctx.host.rasterize_text(ctx.host.user, text.c_str(), 0, rgba, &px, &w, &h);
    TextImg *slot = nullptr;
    if (ok && px && w > 0 && h > 0) {
        if (static_cast<int>(s.texts.size()) < kTextImageCount) {
            s.texts.push_back(TextImg());
            slot = &s.texts.back();
            slot->id = kTextImageFirst + static_cast<int>(s.texts.size()) - 1;
        } else {
            slot = &*std::min_element(
                s.texts.begin(), s.texts.end(),
                [](const TextImg &a, const TextImg &b) { return a.used < b.used; });
        }
        dl.set_image(slot->id, w, h, px);
        slot->text = text;
        slot->rgba = rgba;
        slot->palette = pal;
        slot->w = w;
        slot->h = h;
        slot->used = ++s.text_clock;
    }
    if (px)
        ctx.host.free_buffer(ctx.host.user, px);
    return slot;
}

/* Text width in units. */
int text_w(Ctx &ctx, State &s, DrawList &dl, const std::string &text) {
    if (const TextImg *t = raster(ctx, s, dl, text, s.st.text))
        return t->w;
    return static_cast<int>(text.size()) * kFontCellW;
}

/* Text vertically centred in a band of height `band` units starting at unit y. */
int paint_text(Painter &p, const std::string &text, int x, int y, int band) {
    if (text.empty())
        return 0;
    if (const TextImg *t = raster(*p.ctx, *p.s, *p.dl, text, p.s->st.text)) {
        const int ty = y + (band - t->h) / 2;
        const fgp_rect d = p.map(x, ty, t->w, t->h);
        if (p.alpha >= 1.0f)
            p.dl->image(p.space, t->id, {0, 0, t->w, t->h}, d);
        else
            p.dl->glyph(p.space, t->id, {0, 0, t->w, t->h}, d, fade(0xFFFFFFFFu, p.alpha));
        return t->w;
    }
    const int scale = std::max(1, static_cast<int>(std::lround(p.k)));
    const fgp_rect d = p.map(x, y + (band - kFontCellH) / 2, 0, 0);
    p.dl->text(p.space, d.x, d.y, text.c_str(), fade(p.s->st.text, p.alpha), scale);
    return static_cast<int>(text.size()) * kFontCellW;
}

/* ---- which input does what -------------------------------------------------------------- */

bool action_matches(const bindings::Action &a, const std::string &want) {
    if (a.kind == bindings::ActKind::None)
        return false;
    if (a.text == want || (a.kind == bindings::ActKind::Named && a.name == want))
        return true;
    for (const bindings::Action &c : a.items)
        if (action_matches(c, want))
            return true;
    return false;
}

/* Logical input bound to `action` in the active chain ("" when none). D-pad before sticks. */
std::string input_for(Ctx &ctx, const std::string &action) {
    for (int i = 0; i < gesture::kInputCount; ++i) {
        const bindings::Binding *b = bindings::lookup(ctx, i);
        if (!b || b->none)
            continue;
        for (const bindings::Action &a : b->act)
            if (action_matches(a, action))
                return gesture::input_name(i);
    }
    return "";
}

/* Screen-level bindings ({gesture: action}) the runtime does not apply yet still name the
 * input the screen means. */
std::string screen_input_for(const focus::Screen *scr, const std::string &action) {
    if (!scr)
        return "";
    for (const focus::Binding &b : scr->bindings)
        if (b.action == action && bindings::input_index(b.gesture.c_str()) >= 0)
            return b.gesture;
    return "";
}

/* The glyph of the physical input the player must use for logical input or atlas id `logical`:
 * remaps, the confirm/cancel swap and swap_sticks applied (a southpaw's walk badge is RS). */
std::string physical_glyph(Ctx &ctx, const std::string &logical) {
    const int idx = bindings::input_index(logical.c_str());
    if (idx < 0) {
        /* an atlas id (dpad, dpad_lr, ls, rs, arrow_*): whole-stick ids follow swap_sticks */
        if (bindings::sticks_swapped(ctx) && logical.size() >= 2 && logical[1] == 's' &&
            (logical[0] == 'l' || logical[0] == 'r') &&
            (logical.size() == 2 || logical.compare(2, std::string::npos, "_click") == 0))
            return (logical[0] == 'l' ? "r" : "l") + logical.substr(1);
        return logical;
    }
    bool right = false;
    const int phys = bindings::physical_input(ctx, idx, &right);
    if (phys < 0)
        return glyph_for_input(logical);
    std::string name = gesture::input_name(phys);
    if (right && name.compare(0, 3, "ls_") == 0)
        name = "rs_" + name.substr(3); /* a left-stick direction made on the right stick */
    return glyph_for_input(name);
}

/* ---- badges -------------------------------------------------------------------------------- */

struct BadgeCtx {
    Painter *p;
    int count = 0;
};

/* Badge for `glyph` placed by anchor; the painter is logical, unit = px * k. Returns the right
 * edge (logical px) of what was drawn, or INT_MIN. */
int badge_at(BadgeCtx &b, const std::string &glyph, focus::Anchor a, const fgp_rect &r, int dx,
             int dy, uint32_t tint, bool hold) {
    Painter &p = *b.p;
    fgp_rect g;
    if (!glyph_rect(*p.ctx, *p.s, glyph, &g))
        return -1;
    const int k = p.s->st.k;
    const fgp_rect at = focus::badge_rect(a, r, g.w * k, g.h * k, dx, dy);
    const int x = at.x, y = at.y;
    /* painter origin 0 and k units: place at logical (x, y) */
    Painter q = p;
    q.ox = x;
    q.oy = y;
    paint_glyph(q, glyph, 0, 0, tint);
    if (hold)
        paint_hold_arc(q, 0, 0, g.w, g.h, tint);
    ++b.count;
    return x + g.w * k;
}

bool hold_slot(Ctx &ctx, const std::string &action) {
    for (int i = 0; i < gesture::kInputCount; ++i) {
        const bindings::Binding *bb = bindings::lookup(ctx, i);
        if (!bb || bb->none)
            continue;
        for (int sl = 0; sl < static_cast<int>(bindings::Slot::Count); ++sl) {
            if (!action_matches(bb->act[sl], action))
                continue;
            const auto slot = static_cast<bindings::Slot>(sl);
            return slot == bindings::Slot::Hold || slot == bindings::Slot::Confirm ||
                   slot == bindings::Slot::Wheel;
        }
    }
    return false;
}

std::string badge_glyph(Ctx &ctx, const focus::Screen &scr, const std::string &action) {
    std::string in = input_for(ctx, action);
    if (in.empty())
        in = screen_input_for(&scr, action);
    return in.empty() ? "" : physical_glyph(ctx, in);
}

/* The engine menu held with A (nav.hold_menu): its highlighted icon wears the glyph of the
 * button that picks it (the release of A). true when one is held on this screen. */
bool paint_hold_menu_badge(Ctx &ctx, State &s, BadgeCtx &b, const focus::LiveView &lv) {
    focus::HoldMenuInfo hm;
    if (!focus::hold_menu(ctx, &hm) || hm.screen != lv.screen)
        return false;
    const focus::Node &n = lv.screen->nodes[static_cast<size_t>(hm.node)];
    const std::string &q = n.hold_menu.highlight;
    if (q.empty() || !ctx.host.query_int)
        return true;
    int32_t v[5] = {0, 0, 0, 0, 0};
    static const char *const kField[5] = {".count", ".x", ".y", ".w", ".h"};
    for (int i = 0; i < 5; ++i)
        if (ctx.host.query_int(ctx.host.user, (q + kField[i]).c_str(), 0, &v[i]) != 1)
            return true;
    if (v[0] <= 0 || v[3] <= 0 || v[4] <= 0)
        return true; /* the engine has not drawn the menu yet */
    const std::string gl = badge_glyph(ctx, *lv.screen, "nav.hold_menu");
    if (!gl.empty())
        badge_at(b, gl, focus::Anchor::RightOuter, fgp_rect{v[1], v[2], v[3], v[4]}, 0, 0,
                 s.st.badge_focus, false);
    return true;
}

/* ---- the focused node's labelled badges ------------------------------------------------- */

/* One badge of the focused node with its word: "[A] Wear". */
struct LegendRow {
    std::string glyph, label, input;
    bool hold = false;
};

/* Crisp raster of `text` at em `em` (output px), cached; nullptr when the font is unavailable. */
const LabelImg *label_raster(State &s, DrawList &dl, const std::string &text, int em,
                             uint32_t rgba) {
    if (text.empty() || !ttf::available(ttf::kSans))
        return nullptr;
    /* never reallocated, so the pointers a legend holds stay valid while it is laid out */
    s.labels.reserve(kLabelImageCount);
    for (LabelImg &l : s.labels)
        if (l.text == text && l.em == em && l.rgba == rgba && dl.has_image(l.id)) {
            l.used = ++s.text_clock;
            return &l;
        }
    std::vector<uint8_t> px;
    int w = 0, h = 0;
    if (!ttf::render(ttf::kSans, static_cast<float>(em), text, rgba, &px, &w, &h))
        return nullptr;
    LabelImg *slot;
    if (static_cast<int>(s.labels.size()) < kLabelImageCount) {
        s.labels.push_back(LabelImg());
        slot = &s.labels.back();
        slot->id = kLabelImageFirst + static_cast<int>(s.labels.size()) - 1;
    } else {
        slot = &*std::min_element(
            s.labels.begin(), s.labels.end(),
            [](const LabelImg &a, const LabelImg &b) { return a.used < b.used; });
    }
    dl.set_image(slot->id, w, h, px.data());
    slot->text = text;
    slot->em = em;
    slot->rgba = rgba;
    slot->w = w;
    slot->h = h;
    slot->used = ++s.text_clock;
    return slot;
}

/* The focused node's badges as a small legend, one "[glyph] word" per row, outside the node on
 * its right (on its left when the screen edge is closer), so it covers no neighbouring list row.
 * Glyphs are drawn in logical px like every badge; words in output px with the overlay's own
 * font, sharp at the window's resolution (the built-in font when that is unavailable). */
void paint_legend(Ctx &ctx, State &s, Painter &p, const fgp_rect &r,
                  const std::vector<LegendRow> &rows) {
    const fgp_host_state &hs = ctx.host_state;
    const float os = hs.output_scale > 0.0f ? hs.output_scale : 1.0f;
    const int vx = hs.output_viewport.w > 0 ? hs.output_viewport.x : 0;
    const int vy = hs.output_viewport.h > 0 ? hs.output_viewport.y : 0;
    const float out_h = hs.output_h > 0 ? static_cast<float>(hs.output_h) : hs.screen_h * os;
    const int em = std::max(
        kMinLabelEm, static_cast<int>(std::lround(s.st.badge_label_px * out_h / kRefOutputH)));
    const int k = s.st.k;
    const ttf::Metrics m = ttf::metrics(ttf::kSans, static_cast<float>(em));
    struct Laid {
        const LabelImg *img = nullptr;
        int gw = 0, gh = 0, tw = 0; /* logical px */
    };
    std::vector<Laid> laid(rows.size());
    int row_h = 0, w = 0;
    for (size_t i = 0; i < rows.size(); ++i) {
        fgp_rect g;
        if (!glyph_rect(ctx, s, rows[i].glyph, &g))
            continue;
        Laid &l = laid[i];
        l.gw = g.w * k;
        l.gh = g.h * k;
        l.img = label_raster(s, *p.dl, rows[i].label, em, fade(s.st.label, 1.0f));
        if (l.img)
            l.tw = static_cast<int>(std::ceil((l.img->w) / os));
        else
            l.tw = static_cast<int>(rows[i].label.size()) * kFontCellW;
        const int th =
            l.img ? static_cast<int>(std::ceil((m.ascent + m.descent) / os)) : kFontCellH;
        row_h = std::max(row_h, std::max(l.gh, th));
        w = std::max(w, l.gw + (rows[i].label.empty() ? 0 : kGap + l.tw));
    }
    if (row_h <= 0)
        return;
    const int pad = 2;
    row_h += 2; /* room for the glyph rim and the hold arc */
    const int box_w = w + 2 * pad, box_h = static_cast<int>(rows.size()) * row_h + 2 * pad;
    int x = r.x + r.w + focus::kBadgeOutside;
    if (x + box_w > hs.screen_w)
        x = r.x - focus::kBadgeOutside - box_w;
    x = std::max(0, x);
    const int y = std::max(0, std::min(r.y, hs.screen_h - box_h));
    p.dl->rect_fill(FGP_SPACE_LOGICAL, {x, y, box_w, box_h},
                    fade(s.st.label_back, p.alpha * 0.85f));
    for (size_t i = 0; i < rows.size(); ++i) {
        const Laid &l = laid[i];
        if (l.gw <= 0)
            continue;
        const int ry = y + pad + static_cast<int>(i) * row_h;
        Painter q = p;
        q.k = static_cast<float>(k);
        q.ox = x + pad;
        q.oy = ry + (row_h - l.gh) / 2;
        paint_glyph(q, rows[i].glyph, 0, 0, s.st.badge_focus);
        fgp_rect g;
        glyph_rect(ctx, s, rows[i].glyph, &g);
        if (rows[i].hold)
            paint_hold_arc(q, 0, 0, g.w, g.h, s.st.badge_focus);
        if (rows[i].label.empty())
            continue;
        const int tx = x + pad + l.gw + kGap;
        if (l.img) {
            const int oh = m.ascent + m.descent;
            const int ox = vx + static_cast<int>(std::lround(tx * os)) - 1;
            const int oy = vy + static_cast<int>(std::lround((ry + row_h / 2.0f) * os)) - oh / 2;
            const fgp_rect src{0, 0, l.img->w, oh};
            const fgp_rect dst{ox, oy, l.img->w, oh};
            if (p.alpha >= 1.0f)
                p.dl->image(FGP_SPACE_OUTPUT, l.img->id, src, dst);
            else
                p.dl->glyph(FGP_SPACE_OUTPUT, l.img->id, src, dst, fade(0xFFFFFFFFu, p.alpha));
        } else {
            p.dl->text(FGP_SPACE_LOGICAL, tx, ry + (row_h - kFontCellH) / 2, rows[i].label.c_str(),
                       fade(s.st.label, p.alpha));
        }
    }
    s.focus_labels.clear();
    for (const LegendRow &row : rows) {
        if (!s.focus_labels.empty())
            s.focus_labels += ", ";
        s.focus_labels +=
            row.input + (row.hold ? "(hold)" : "") + (row.label.empty() ? "" : " " + row.label);
    }
}

void paint_badges(Ctx &ctx, State &s, Painter &p, const focus::LiveView &lv,
                  const focus::FocusInfo &fi) {
    BadgeCtx b{&p};
    const focus::Screen &scr = *lv.screen;
    std::set<int> between_done;
    /* while A holds an engine menu, the glyph sits on its highlighted icon, not on the focus */
    const bool menu_held = paint_hold_menu_badge(ctx, s, b, lv);
    std::vector<LegendRow> legend; /* drawn last, over the other badges */
    fgp_rect legend_rect{0, 0, 0, 0};
    for (const focus::Resolved &r : *lv.res) {
        if (r.disabled || r.node < 0 || r.node >= static_cast<int>(scr.nodes.size()))
            continue;
        const focus::Node &n = scr.nodes[static_cast<size_t>(r.node)];
        const focus::Glyph &g = n.glyph;
        if (g.anchor == focus::Anchor::None || g.anchor == focus::Anchor::Unset)
            continue;
        const bool focused = !menu_held && fi.screen == lv.screen && fi.node == r.node &&
                             (!n.is_list() || fi.item == r.item);
        if (g.anchor == focus::Anchor::Between) {
            /* one RS badge between a list's two scroll controls */
            if (n.bind.kind != focus::BindKind::ScrollControlOf || between_done.count(n.bind.owner))
                continue;
            fgp_rect other = r.rect;
            for (const focus::Resolved &o : *lv.res)
                if (&o != &r && o.node >= 0 &&
                    scr.nodes[static_cast<size_t>(o.node)].bind.kind ==
                        focus::BindKind::ScrollControlOf &&
                    scr.nodes[static_cast<size_t>(o.node)].bind.owner == n.bind.owner)
                    other = o.rect;
            between_done.insert(n.bind.owner);
            const int x0 = std::min(r.rect.x, other.x),
                      x1 = std::max(r.rect.x + r.rect.w, other.x + other.w);
            const int y0 = std::min(r.rect.y, other.y),
                      y1 = std::max(r.rect.y + r.rect.h, other.y + other.h);
            badge_at(b, physical_glyph(ctx, "rs"), focus::Anchor::Center,
                     {x0, y0, x1 - x0, y1 - y0}, g.dx, g.dy, s.st.badge, false);
            continue;
        }
        if (g.anchor == focus::Anchor::Ends) {
            const bool show = !g.always.empty() || (focused && !g.focus.empty());
            if (!show)
                continue;
            const uint32_t tint = focused ? s.st.badge_focus : s.st.badge;
            badge_at(b, "arrow_left", focus::Anchor::LeftOuter, r.rect, g.dx, g.dy, tint, false);
            badge_at(b, "arrow_right", focus::Anchor::RightOuter, r.rect, -g.dx, g.dy, tint, false);
            continue;
        }
        /* focused, a button that only wears its shortcut still shows A beside it (owner rule:
           A next to the focused button) */
        const std::string focus_action = focus::focus_badge_action(n);
        auto worn = [&scr](const char *a) {
            for (const focus::Node &o : scr.nodes)
                if (o.glyph.always == a)
                    return true;
            return false;
        };
        if (focused && !focus_action.empty() && s.st.badge_labels) {
            /* the badges with their words, when the screen gives any word (owner request
               2026-12-21: "I have no idea what each button does") */
            std::vector<LegendRow> rows;
            bool any = false;
            auto add = [&](const std::string &action, const std::string &label, bool hold) {
                const std::string g = badge_glyph(ctx, scr, action);
                if (g.empty())
                    return;
                std::string in = input_for(ctx, action);
                if (in.empty())
                    in = screen_input_for(&scr, action);
                rows.push_back(LegendRow{g, label, in, hold});
                any = any || !label.empty();
            };
            add(focus_action, focus::badge_label(ctx, focus_action), hold_slot(ctx, focus_action));
            if (n.secondary.kind != focus::ActKind::None && !worn("nav.secondary"))
                add("nav.secondary", focus::badge_label(ctx, "nav.secondary"), false);
            if (n.tertiary.kind != focus::ActKind::None && !worn("nav.tertiary"))
                add("nav.tertiary", focus::badge_label(ctx, "nav.tertiary"), false);
            if (n.hold_wheel.on)
                add("radial.open:" + n.hold_wheel.wheel, focus::badge_label(ctx, "hold"), true);
            /* the shortcut the button wears (B on Done, Menu on Offer, X on Take All) joins the
               legend instead of sitting on the button: its own word when it is one of the
               node's activations, else the button's (it does what the button does) */
            if (!g.always.empty() && g.always != focus_action) {
                std::string w = focus::badge_label(ctx, g.always);
                if (w.empty())
                    w = focus::badge_label(ctx, focus_action);
                else if (!rows.empty() && rows.front().label.empty())
                    rows.front().label = w; /* A presses the button that shortcut stands for */
                add(g.always, w, hold_slot(ctx, g.always));
            }
            if (any) {
                legend_rect = r.rect;
                legend = std::move(rows);
                continue;
            }
        }
        int always_right = -1;
        std::string always_gl;
        if (!g.always.empty()) {
            always_gl = badge_glyph(ctx, scr, g.always);
            if (!always_gl.empty())
                always_right = badge_at(b, always_gl, g.anchor, r.rect, g.dx, g.dy, s.st.badge,
                                        hold_slot(ctx, g.always));
        }
        if (focused && !focus_action.empty()) {
            const std::string gl = badge_glyph(ctx, scr, focus_action);
            int right = -1;
            if (!gl.empty() && gl == always_gl) {
                right = always_right; /* the same button: one badge */
            } else if (!gl.empty() && always_right >= 0) {
                /* beside the always badge, not on top of it (Done wears B; focused, also A) */
                fgp_rect ag, fg;
                glyph_rect(ctx, s, always_gl, &ag);
                if (glyph_rect(ctx, s, gl, &fg)) {
                    Painter q = p;
                    q.ox = always_right + focus::kBadgeGap;
                    q.oy = focus::badge_rect(g.anchor, r.rect, ag.w * s.st.k, ag.h * s.st.k, g.dx,
                                             g.dy)
                               .y;
                    paint_glyph(q, gl, 0, 0, s.st.badge_focus);
                    ++b.count;
                    right = q.ox + fg.w * s.st.k;
                }
            } else if (!gl.empty()) {
                right = badge_at(b, gl, g.anchor, r.rect, g.dx, g.dy, s.st.badge_focus,
                                 hold_slot(ctx, focus_action));
            }
            /* X / Y beside it when the element has them and no button of the screen wears them
               (a Barter button wearing X already says what X does) */
            const char *extra[2] = {
                n.secondary.kind != focus::ActKind::None && !worn("nav.secondary") ? "nav.secondary"
                                                                                   : nullptr,
                n.tertiary.kind != focus::ActKind::None && !worn("nav.tertiary") ? "nav.tertiary"
                                                                                 : nullptr};
            for (const char *a : extra) {
                if (!a || right < 0)
                    continue;
                const std::string xg = badge_glyph(ctx, scr, a);
                fgp_rect gr;
                if (xg.empty() || !glyph_rect(ctx, s, xg, &gr))
                    continue;
                Painter q = p;
                q.ox = right + kGap;
                fgp_rect base;
                glyph_rect(ctx, s, gl, &base);
                q.oy = focus::badge_rect(g.anchor, r.rect, base.w * s.st.k, base.h * s.st.k, g.dx,
                                         g.dy)
                           .y;
                paint_glyph(q, xg, 0, 0, s.st.badge_focus);
                ++b.count;
                right = q.ox + gr.w * s.st.k;
            }
        }
    }
    if (!legend.empty()) {
        paint_legend(ctx, s, p, legend_rect, legend);
        b.count += static_cast<int>(legend.size());
    }
    s.badges = b.count;
}

void emit_toast_event(Ctx &ctx, const std::string &text) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddStringToObject(o, "event", "toast");
    cJSON_AddStringToObject(o, "text", text.c_str());
    char *j = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    if (j) {
        emit_event(ctx, j);
        cJSON_free(j);
    }
}

const fgp_ui_window *find_window(std::vector<fgp_ui_window> &wins, const char *tag) {
    for (const fgp_ui_window &w : wins)
        if (w.tag && !std::strcmp(w.tag, tag) && !(w.flags & FGP_WIN_HIDDEN))
            return &w;
    return nullptr;
}

bool interface_bar(Ctx &ctx, fgp_rect *out) {
    if (!ctx.host.enum_windows)
        return false;
    std::vector<fgp_ui_window> wins(32);
    std::memset(wins.data(), 0, wins.size() * sizeof(fgp_ui_window));
    const int n = ctx.host.enum_windows(ctx.host.user, wins.data(), static_cast<int>(wins.size()));
    if (n <= 0)
        return false;
    wins.resize(static_cast<size_t>(std::min(n, static_cast<int>(wins.size()))));
    const fgp_ui_window *w = find_window(wins, "ifacebar");
    if (!w)
        return false;
    *out = w->rect;
    return true;
}

/* The combat destination's tag (world/dest.h): "[A] Walk <n> AP" centred below the hex, where
 * the engine draws its own hex cursor and AP number. While it is shown, A walks there, so the A
 * badge is here and not beside the focus. Nudged by the dest module after a refused step. */
bool paint_dest_badge(Ctx &ctx, State &s, DrawList &dl, float alpha) {
    const world::dest::Info d = world::dest::info(ctx);
    if (!d.shown)
        return false;
    if (wheel::is_open(ctx))
        return true;
    std::string text = "Walk";
    if (d.ap_cost >= 0)
        text += " " + std::to_string(d.ap_cost) + " AP";
    std::string in = input_for(ctx, "world.interact");
    const std::string glyph = physical_glyph(ctx, in.empty() ? "a" : in);
    fgp_rect g;
    if (!glyph_rect(ctx, s, glyph, &g))
        return true;
    const int k = s.st.k;
    const int gw = g.w * k, gh = g.h * k;
    const int vw = static_cast<int>(text.size()) * kFontCellW;
    const int total = gw + kGap + vw + 1;
    const int h = std::max(gh, kFontCellH + 2);
    int x = d.x - total / 2 + d.nudge_dx;
    int y = d.y + kDestTagDy + d.nudge_dy;
    x = std::max(0, std::min(x, ctx.host_state.screen_w - 1 - total));
    y = std::max(0, std::min(y, ctx.host_state.screen_h - 1 - h));
    Painter p{&ctx, &s, &dl};
    p.alpha = alpha;
    p.k = static_cast<float>(k);
    p.ox = x;
    p.oy = y + (h - gh) / 2;
    paint_glyph(p, glyph, 0, 0, s.st.badge_focus);
    const int tx = x + gw + kGap;
    dl.rect_fill(FGP_SPACE_LOGICAL, {tx - 1, y, vw + 2, h}, fade(s.st.label_back, alpha));
    dl.text(FGP_SPACE_LOGICAL, tx, y + (h - kFontCellH) / 2, text.c_str(), fade(s.st.label, alpha));
    s.world_badge = glyph + " " + text;
    ++s.items;
    return true;
}

/* The world badge: "[A] <verb>" beside the focused thing's name label. */
void paint_world_badge(Ctx &ctx, State &s, DrawList &dl, float alpha) {
    if (paint_dest_badge(ctx, s, dl, alpha))
        return;
    fgp_rect lr;
    if (!world::focus::label_rect(ctx, &lr) || wheel::is_open(ctx))
        return;
    const fgp_handle h = world::focus::info(ctx).shown;
    if (h == FGP_HANDLE_NONE || !ctx.host.query_target)
        return;
    /* targeting.use: A applies the skill or item, so the badge names that, not the default */
    std::string verb = world::use::verb(ctx);
    const bool use = !verb.empty();
    if (!use) {
        fgp_target_info ti;
        std::memset(&ti, 0, sizeof ti);
        if (!ctx.host.query_target(ctx.host.user, h, &ti) || !ti.verb[0])
            return;
        verb.assign(ti.verb, strnlen(ti.verb, sizeof ti.verb));
    }
    std::string in = input_for(ctx, use ? "targeting.confirm" : "world.interact");
    const std::string glyph = physical_glyph(ctx, in.empty() ? "a" : in);
    fgp_rect g;
    if (!glyph_rect(ctx, s, glyph, &g))
        return;
    const int k = s.st.k;
    const int gw = g.w * k, gh = g.h * k;
    const int vw = static_cast<int>(verb.size()) * kFontCellW;
    const int total = gw + kGap + vw + 1;
    int x = lr.x + lr.w + kGap;
    if (x + total > ctx.host_state.screen_w - 1)
        x = std::max(0, lr.x - kGap - total);
    Painter p{&ctx, &s, &dl};
    p.alpha = alpha;
    p.k = static_cast<float>(k);
    p.ox = x;
    p.oy = lr.y + lr.h / 2 - gh / 2;
    paint_glyph(p, glyph, 0, 0, s.st.badge_focus);
    const int tx = x + gw + kGap;
    dl.rect_fill(FGP_SPACE_LOGICAL, {tx - 1, lr.y, vw + 2, lr.h}, fade(s.st.label_back, alpha));
    dl.text(FGP_SPACE_LOGICAL, tx, lr.y + (lr.h - kFontCellH) / 2, verb.c_str(),
            fade(s.st.label, alpha));
    s.world_badge = glyph + " " + verb;
    ++s.items;
}

/* The fallback ladder's focused control: the A badge at its top-left corner. */
void paint_fallback_badge(Ctx &ctx, State &s, DrawList &dl, const focus::FocusInfo &fi,
                          float alpha) {
    std::string in = input_for(ctx, "nav.activate");
    const std::string glyph = physical_glyph(ctx, in.empty() ? "a" : in);
    fgp_rect g;
    if (!glyph_rect(ctx, s, glyph, &g))
        return;
    const int k = s.st.k;
    const fgp_rect at = focus::badge_rect(focus::Anchor::TopLeft, fi.rect, g.w * k, g.h * k);
    Painter p{&ctx, &s, &dl};
    p.alpha = alpha;
    p.k = static_cast<float>(k);
    p.ox = std::max(1, at.x);
    p.oy = std::max(1, at.y);
    paint_glyph(p, glyph, 0, 0, s.st.badge_focus);
    s.fallback_badge = true;
    ++s.badges;
}

/* Host notices: the text of a modal box the host skipped for the pad (the character editor's
 * refusal reason). The first answer is only a baseline (a notice from before the library
 * started, or from the mouse path, never toasts); each rise after it toasts the latest text, so
 * several notices in one tick give one toast. While overlay.host_notices is off the counter is
 * still followed, so turning it on later does not toast an old notice. */
void poll_host_notice(Ctx &ctx, State &s) {
    int32_t seq = 0;
    if (!ctx.host.query_int || ctx.host.query_int(ctx.host.user, "notice.seq", 0, &seq) != 1)
        return;
    const bool fresh = s.notice_known && seq > s.notice_seq;
    s.notice_known = true;
    s.notice_seq = seq;
    if (!fresh || !s.st.host_notices || !ctx.host.query_text)
        return;
    char text[256] = {0};
    if (ctx.host.query_text(ctx.host.user, "notice.text", 0, text, sizeof text) != 1)
        return;
    text[sizeof text - 1] = '\0';
    if (text[0] != '\0')
        toast(ctx, text);
}

void h_tick(Ctx &ctx, void *p, uint64_t now) {
    State &s = *static_cast<State *>(p);
    const uint32_t gen = tunables::generation(ctx);
    if (gen != s.tun_gen) {
        s.tun_gen = gen;
        read_style(ctx, s.st);
    }
    const uint32_t dc = device::disconnect_count(ctx);
    if (dc != s.disconnects) {
        if (dc > s.disconnects)
            toast(ctx, "Controller disconnected");
        s.disconnects = dc;
    }
    /* an unmapped pad: shown once a ui or world context is up (a pad found at init waits for
       the main menu, after the intro movies), never while the overlay is suppressed */
    const uint32_t uc = device::unmapped_count(ctx);
    if (uc != s.unmapped && !ctx.host_state.overlay_suppressed && in_ui_or_world(ctx)) {
        if (uc > s.unmapped)
            toast(ctx, kUnmappedToast);
        s.unmapped = uc;
    }
    poll_host_notice(ctx, s);

    s.world_badge.clear();
    s.focus_labels.clear();
    s.fallback_badge = false;
    s.badges = s.cmds = s.items = 0;
    OverlayState *ov = state(ctx);
    if (!ov || ctx.host_state.overlay_suppressed)
        return;
    DrawList &dl = ov->list;
    const int before = dl.pending_count();
    const fgp_host_state &hs = ctx.host_state;
    const int sw = hs.screen_w, sh = hs.screen_h;
    const float oscale = hs.output_scale > 0 ? hs.output_scale : 1.0f;
    const int k = s.st.k;

    /* fade with the input mode; nothing before the pad is used (the game looks original) */
    float alpha = 1.0f;
    if (pointer::input_mode(ctx) == pointer::InputMode::Pad)
        s.pad_seen = true;
    if (!s.pad_seen) {
        alpha = 0.0f;
    } else if (pointer::input_mode(ctx) != pointer::InputMode::Pad) {
        const uint64_t since = pointer::input_mode_since_us(ctx);
        const double t = now > since ? double(now - since) / 1000.0 : 0.0;
        alpha = s.st.fade_ms > 0 ? static_cast<float>(1.0 - t / s.st.fade_ms) : 0.0f;
    }

    ensure_atlas(ctx, s, dl, std::min(3, std::max(1, static_cast<int>(std::ceil(oscale * k)))));

    focus::LiveView lv;
    const bool have_view = focus::live_view(ctx, &lv);
    focus::FocusInfo fi;
    const bool have_focus = focus::current(ctx, &fi);

    if (s.st.badges && alpha > 0.0f) {
        if (have_view && wheel::is_open(ctx)) {
            /* the item wheel on a focus screen draws its own glyphs; the screen's wait under it */
        } else if (have_view) {
            Painter bp{&ctx, &s, &dl};
            bp.alpha = alpha;
            bp.k = static_cast<float>(k);
            paint_badges(ctx, s, bp, lv, fi);
        } else if (have_focus && fi.fallback) {
            paint_fallback_badge(ctx, s, dl, fi, alpha);
        }
        paint_world_badge(ctx, s, dl, alpha);
    }

    /* toast: one line at the screen-height size (2x at 720), +1 with large badges */
    if (!s.toast.empty() && now < s.toast_until) {
        const int kt = std::max(1, (sh + 180) / 360) + (s.st.large ? 1 : 0);
        Painter tp{&ctx, &s, &dl};
        tp.k = static_cast<float>(kt);
        const int tw = text_w(ctx, s, dl, s.toast) + 4;
        int y = sh * 2 / 3;
        fgp_rect ib;
        if (interface_bar(ctx, &ib))
            y = std::min(y, ib.y - 3 * kBarH * kt);
        tp.ox = std::max(0, sw / 2 - tw * kt / 2);
        tp.oy = std::max(0, y);
        tp.fill(0, 0, tw, kBarH, s.st.back);
        paint_text(tp, s.toast, 2, 0, kBarH);
        ++s.items;
    } else if (now >= s.toast_until) {
        s.toast.clear();
    }
    s.cmds = dl.pending_count() - before;
}

bool h_init(Ctx &, void **out) {
    State *s = new (std::nothrow) State();
    if (!s)
        return false;
    *out = s;
    return true;
}

void h_reset(Ctx &, void *, ResetReason) {}

void h_dump(Ctx &, void *p, cJSON *obj) {
    State &s = *static_cast<State *>(p);
    cJSON_AddNumberToObject(obj, "badges", s.badges);
    cJSON_AddStringToObject(obj, "world_badge", s.world_badge.c_str());
    cJSON_AddStringToObject(obj, "focus_labels", s.focus_labels.c_str());
    cJSON_AddBoolToObject(obj, "fallback_badge", s.fallback_badge);
    cJSON_AddStringToObject(obj, "toast", s.toast.c_str());
    cJSON_AddNumberToObject(obj, "notice_seq", s.notice_seq);
    cJSON_AddNumberToObject(obj, "drawn_cmds", s.cmds);
}

void h_shutdown(Ctx &, void *p) {
    delete static_cast<State *>(p);
}

State *st_of(Ctx &ctx) {
    return module_state<State>(ctx, fgp_module_hud);
}

} // namespace

void toast(Ctx &ctx, const std::string &text, bool emit) {
    if (emit)
        emit_toast_event(ctx, text);
    if (State *s = st_of(ctx)) {
        if (s->tun_gen != tunables::generation(ctx)) {
            s->tun_gen = tunables::generation(ctx);
            read_style(ctx, s->st);
        }
        s->toast = text;
        s->toast_until = ctx.now_us + static_cast<uint64_t>(s->st.toast_ms) * 1000u;
    }
}

std::string world_badge(Ctx &ctx) {
    State *s = st_of(ctx);
    return s ? s->world_badge : std::string();
}

int badge_count(Ctx &ctx) {
    State *s = st_of(ctx);
    return s ? s->badges : 0;
}

int drawn_cmds(Ctx &ctx) {
    State *s = st_of(ctx);
    return s ? s->cmds : 0;
}

int drawn_items(Ctx &ctx) {
    State *s = st_of(ctx);
    return s ? s->items : 0;
}

std::string glyph_for(Ctx &ctx, const char *input) {
    return input ? physical_glyph(ctx, input) : std::string();
}

std::string glyph_for_action(Ctx &ctx, const char *action) {
    if (!action)
        return std::string();
    const std::string in = input_for(ctx, action);
    return in.empty() ? std::string() : physical_glyph(ctx, in);
}

bool glyph_size(Ctx &ctx, const std::string &glyph_id, int *w, int *h) {
    State *s = st_of(ctx);
    if (!s)
        return false;
    if (s->tun_gen != tunables::generation(ctx)) {
        s->tun_gen = tunables::generation(ctx);
        read_style(ctx, s->st);
    }
    fgp_rect r;
    if (!glyph_rect(ctx, *s, glyph_id, &r))
        return false;
    *w = r.w * s->st.k;
    *h = r.h * s->st.k;
    return true;
}

int draw_glyph(Ctx &ctx, const std::string &glyph_id, int x, int y, bool focus) {
    State *s = st_of(ctx);
    OverlayState *ov = state(ctx);
    if (!s || !ov)
        return 0;
    if (s->tun_gen != tunables::generation(ctx)) {
        s->tun_gen = tunables::generation(ctx);
        read_style(ctx, s->st);
    }
    const float oscale = ctx.host_state.output_scale > 0 ? ctx.host_state.output_scale : 1.0f;
    ensure_atlas(ctx, *s, ov->list,
                 std::min(3, std::max(1, static_cast<int>(std::ceil(oscale * s->st.k)))));
    Painter p{&ctx, s, &ov->list};
    p.k = static_cast<float>(s->st.k);
    p.ox = x;
    p.oy = y;
    return paint_glyph(p, glyph_id, 0, 0, focus ? s->st.badge_focus : s->st.badge) * s->st.k;
}

} // namespace hud
} // namespace overlay
} // namespace fgp

extern const fgp::Module fgp_module_hud = {"hud",
                                           fgp::overlay::hud::h_init,
                                           nullptr,
                                           fgp::overlay::hud::h_tick,
                                           nullptr,
                                           nullptr,
                                           fgp::overlay::hud::h_reset,
                                           fgp::overlay::hud::h_dump,
                                           fgp::overlay::hud::h_shutdown};
