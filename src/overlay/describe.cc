/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Item description box. See describe.h. */

#include "overlay/describe.h"

#include "focus/runtime.h"
#include "focus/ui.h"
#include "overlay/drawlist.h"
#include "overlay/ttf.h"
#include "pointer/arbiter.h"
#include "tuning/tunables.h"

#include <cJSON.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <new>
#include <string>
#include <vector>

namespace fgp {
namespace overlay {
namespace {

/* Layout, not feel values. Game style: logical px. */
constexpr int kImageBase = 0x1DE500; /* this module's overlay image ids */
constexpr int kMaxLines = 64;        /* image ids reserved; more lines are dropped */
constexpr int kPad = 5;              /* text inset from the box edge */
constexpr int kTitleGap = 3;         /* space above and below the separator */
constexpr int kMinW = 100;           /* narrowest box before it changes side or overlaps */
constexpr int kScreenMargin = 2;     /* kept free at the screen edges (logical px) */
constexpr int kTextCap = 4096;       /* query_text buffer */
constexpr const char *kEllipsis = "...";
/* Crisp styles: output px, in ems of the text size. */
constexpr float kRefOutputH = 1080.0f; /* overlay.describe_text_px is the size at this height */
constexpr int kMinEm = 8;              /* smallest text size, px */
constexpr float kPadEm = 0.6f;         /* text inset */
constexpr float kTitleGapEm = 0.35f;   /* space above and below the separator */
constexpr float kMinWEm = 10.0f;       /* narrowest inner width before changing side */
constexpr float kSepEm = 1.0f / 16.0f; /* separator thickness */

enum Style { kStyleSans = 0, kStyleMono = 1, kStyleGame = 2 };
const char *const kStyleNames[3] = {"sans", "mono", "game"};

struct Line {
    std::string text;
    bool title = false;
    int w = -1, h = 0; /* drawn size; w < 0: not prepared yet */
};

/* Where and how big things are drawn this tick: game style in logical px, crisp styles in
 * output px (1:1 with the window's pixels). */
struct Space {
    int space = FGP_SPACE_LOGICAL;
    float k = 1.0f;     /* space px per logical px */
    int ox = 0, oy = 0; /* where logical (0, 0) is */
    int em = 0;         /* crisp text size (0: game style) */
    int pad = kPad, title_gap = kTitleGap, sep = 1, rim = 1, margin = kScreenMargin;
    int line_h = 0; /* crisp line pitch (game style: each line's raster height) */
    int min_w = kMinW;
    int lx(int x) const { return ox + static_cast<int>(std::lround(x * k)); }
    int ly(int y) const { return oy + static_cast<int>(std::lround(y * k)); }
    int len(int v) const { return static_cast<int>(std::lround(v * k)); }
};

struct State {
    uint32_t tun_gen = 0;
    bool enabled = true;
    int width = 0, gap = 0, side = 0; /* side 0 left, 1 right */
    int style = kStyleSans, text_px = 0, width_em = 0;
    float line_spacing = 1.0f;
    uint32_t text_rgba = 0, title_rgba = 0, back_rgba = 0, rim_rgba = 0;
    bool pad_seen = false;

    /* the last answer and its wrapping */
    std::string text;
    Space sp; /* the space the lines were wrapped for */
    int cur_style = kStyleGame;
    int wrapped_w = -1, wrapped_bottom = -1, wrapped_em = -1, wrapped_style = -1;
    uint32_t wrapped_palette = 0, wrapped_rgba = 0, wrapped_title_rgba = 0;
    std::vector<Line> lines;
    bool cut = false;                  /* lines were dropped to fit */
    std::map<std::string, int> widths; /* measured while wrapping, per answer */

    /* last tick, for the state JSON */
    bool shown = false;
    int32_t arg = -1;
    std::string placement;
    fgp_rect box{0, 0, 0, 0};
};

uint32_t col(Ctx &ctx, const char *key, uint32_t fallback) {
    return static_cast<uint32_t>(tunables::get(ctx, key, fallback));
}

void read_tunables(Ctx &ctx, State &s) {
    s.enabled = tunables::get(ctx, "overlay.describe", 1) != 0;
    s.width = static_cast<int>(tunables::get(ctx, "overlay.describe_width_px", 0));
    s.gap = static_cast<int>(tunables::get(ctx, "overlay.describe_gap_px", 0));
    s.side = static_cast<int>(tunables::get(ctx, "overlay.describe_side", 0));
    s.style = static_cast<int>(tunables::get(ctx, "overlay.describe_font", kStyleSans));
    if (s.style < kStyleSans || s.style > kStyleGame)
        s.style = kStyleSans;
    s.text_px = static_cast<int>(tunables::get(ctx, "overlay.describe_text_px", 0));
    s.width_em = static_cast<int>(tunables::get(ctx, "overlay.describe_width_em", 0));
    s.line_spacing = static_cast<float>(tunables::get(ctx, "overlay.describe_line_spacing", 1));
    s.text_rgba = col(ctx, "overlay.describe_text_color", 0x3CF800FFu);
    s.title_rgba = col(ctx, "overlay.describe_title_color", 0x3CF800FFu);
    s.back_rgba = col(ctx, "overlay.describe_back_color", 0x000000D0u);
    s.rim_rgba = col(ctx, "overlay.describe_rim_color", 0x3CF80060u);
}

bool crisp(const State &s) {
    return s.cur_style != kStyleGame;
}

ttf::Face face(const State &s) {
    return s.cur_style == kStyleMono ? ttf::kMono : ttf::kSans;
}

/* This tick's style (crisp falls back to the game font when the font cannot be parsed) and the
 * space it draws in. */
Space make_space(Ctx &ctx, State &s) {
    Space sp;
    s.cur_style = s.style;
    if (s.cur_style != kStyleGame && !ttf::available(face(s)))
        s.cur_style = kStyleGame;
    if (!crisp(s))
        return sp;
    const fgp_host_state &hs = ctx.host_state;
    sp.space = FGP_SPACE_OUTPUT;
    sp.k = hs.output_scale > 0.0f ? hs.output_scale : 1.0f;
    if (hs.output_viewport.w > 0 && hs.output_viewport.h > 0) {
        sp.ox = hs.output_viewport.x;
        sp.oy = hs.output_viewport.y;
    }
    const float out_h = hs.output_h > 0 ? static_cast<float>(hs.output_h) : hs.screen_h * sp.k;
    sp.em = std::max(kMinEm, static_cast<int>(std::lround(s.text_px * out_h / kRefOutputH)));
    const float em = static_cast<float>(sp.em);
    sp.pad = static_cast<int>(std::lround(em * kPadEm));
    sp.title_gap = static_cast<int>(std::lround(em * kTitleGapEm));
    sp.sep = std::max(1, static_cast<int>(std::lround(em * kSepEm)));
    sp.rim = std::max(1, static_cast<int>(std::lround(sp.k)));
    sp.margin = sp.len(kScreenMargin);
    sp.line_h = std::max(1, static_cast<int>(std::lround(em * s.line_spacing)));
    sp.min_w = static_cast<int>(std::lround(em * kMinWEm)) + 2 * sp.pad;
    return sp;
}

uint32_t fade(uint32_t rgba, float a) {
    if (a >= 1.0f)
        return rgba;
    const uint32_t al = static_cast<uint32_t>(std::lround((rgba & 0xFFu) * std::max(0.0f, a)));
    return (rgba & 0xFFFFFF00u) | al;
}

bool host_font(Ctx &ctx) {
    return ctx.host.rasterize_text && ctx.host.free_buffer;
}

/* Width of `t` in logical px as it will be drawn. */
int measure(Ctx &ctx, State &s, const std::string &t) {
    if (t.empty())
        return 0;
    auto it = s.widths.find(t);
    if (it != s.widths.end())
        return it->second;
    int w = static_cast<int>(t.size()) * kFontCellW;
    if (crisp(s)) {
        w = ttf::measure(face(s), static_cast<float>(s.sp.em), t);
    } else if (host_font(ctx)) {
        void *px = nullptr;
        int32_t pw = 0, ph = 0;
        if (ctx.host.rasterize_text(ctx.host.user, t.c_str(), 0, s.text_rgba, &px, &pw, &ph) && px)
            w = pw;
        if (px)
            ctx.host.free_buffer(ctx.host.user, px);
    }
    s.widths[t] = w;
    return w;
}

/* Greedy word wrap of one paragraph to `max_w`; a word wider than a line is broken between
 * characters. */
void wrap(Ctx &ctx, State &s, const std::string &para, int max_w, bool title,
          std::vector<Line> *out) {
    std::vector<std::string> words;
    size_t i = 0;
    while (i < para.size()) {
        while (i < para.size() && para[i] == ' ')
            ++i;
        size_t j = i;
        while (j < para.size() && para[j] != ' ')
            ++j;
        if (j > i)
            words.push_back(para.substr(i, j - i));
        i = j;
    }
    std::string cur;
    auto flush = [&]() {
        if (!cur.empty())
            out->push_back(Line{cur, title, -1, 0});
        cur.clear();
    };
    for (std::string w : words) {
        const std::string joined = cur.empty() ? w : cur + " " + w;
        if (measure(ctx, s, joined) <= max_w) {
            cur = joined;
            continue;
        }
        flush();
        /* break a word that alone is too wide */
        while (measure(ctx, s, w) > max_w && w.size() > 1) {
            size_t n = 1;
            while (n < w.size() && measure(ctx, s, w.substr(0, n + 1)) <= max_w)
                ++n;
            out->push_back(Line{w.substr(0, n), title, -1, 0});
            w.erase(0, n);
        }
        cur = w;
    }
    flush();
}

void rewrap(Ctx &ctx, State &s, int inner_w) {
    s.lines.clear();
    s.cut = false;
    s.widths.clear();
    size_t start = 0;
    bool first = true;
    while (start <= s.text.size()) {
        size_t nl = s.text.find('\n', start);
        if (nl == std::string::npos)
            nl = s.text.size();
        wrap(ctx, s, s.text.substr(start, nl - start), inner_w, first, &s.lines);
        first = false;
        start = nl + 1;
    }
    s.wrapped_w = inner_w;
    s.wrapped_palette = ctx.host_state.palette_generation;
    s.wrapped_rgba = s.text_rgba;
    s.wrapped_title_rgba = s.title_rgba;
    s.wrapped_em = s.sp.em;
    s.wrapped_style = s.cur_style;
}

/* Raster (or built-in font size) of line i, once per wrapping; registers its image. */
void prepare_line(Ctx &ctx, State &s, DrawList &dl, size_t i) {
    Line &l = s.lines[i];
    if (l.w >= 0)
        return;
    const std::string &t = l.text;
    const uint32_t rgba = l.title ? s.title_rgba : s.text_rgba;
    int w = static_cast<int>(t.size()) * kFontCellW;
    int h = kFontCellH;
    if (crisp(s)) {
        std::vector<uint8_t> px;
        int pw = 0, ph = 0;
        if (ttf::render(face(s), static_cast<float>(s.sp.em), t, rgba, &px, &pw, &ph)) {
            dl.set_image(kImageBase + static_cast<int>(i), pw, ph, px.data());
            w = pw;
        } else {
            w = 0;
        }
        l.w = w;
        l.h = s.sp.line_h;
        return;
    }
    if (host_font(ctx) && !t.empty()) {
        void *px = nullptr;
        int32_t pw = 0, ph = 0;
        if (ctx.host.rasterize_text(ctx.host.user, t.c_str(), 0, rgba, &px, &pw, &ph) && px &&
            pw > 0 && ph > 0) {
            dl.set_image(kImageBase + static_cast<int>(i), pw, ph, px);
            w = pw;
            h = ph;
        }
        if (px)
            ctx.host.free_buffer(ctx.host.user, px);
    }
    l.w = w;
    l.h = h;
}

/* The describe argument of the focused node: list items their identity (slot code or row),
 * single element nodes the code their bind selects. */
bool describe_arg(const focus::Node &n, const focus::Resolved &r, int32_t *arg) {
    if (r.item >= 0) {
        *arg = r.identity;
        return r.identity >= 0;
    }
    for (const focus::CodeMatch &c : n.bind.element.codes)
        if (c.set && c.lo >= 0) {
            *arg = c.lo;
            return true;
        }
    return false;
}

const focus::UiWindow *find_tag(const focus::UiState &ui, const char *tag) {
    for (const focus::UiWindow &w : ui.windows)
        if (w.tag == tag && !w.hidden())
            return &w;
    return nullptr;
}

void d_tick(Ctx &ctx, void *p, uint64_t now) {
    State &s = *static_cast<State *>(p);
    const uint32_t gen = tunables::generation(ctx);
    if (gen != s.tun_gen) {
        s.tun_gen = gen;
        read_tunables(ctx, s);
        s.wrapped_w = -1;
    }
    s.shown = false;
    s.arg = -1;
    s.placement.clear();
    s.box = fgp_rect{0, 0, 0, 0};

    OverlayState *ov = state(ctx);
    if (!ov || ctx.host_state.overlay_suppressed || !s.enabled || !ctx.host.query_text)
        return;

    /* with the pad, like the badges */
    float alpha = 1.0f;
    const pointer::InputMode mode = pointer::input_mode(ctx);
    if (mode == pointer::InputMode::Pad)
        s.pad_seen = true;
    if (!s.pad_seen) {
        return;
    } else if (mode != pointer::InputMode::Pad) {
        const int fade_ms = static_cast<int>(tunables::get(ctx, "overlay.mouse_fade_ms", 0));
        const uint64_t since = pointer::input_mode_since_us(ctx);
        const double t = now > since ? double(now - since) / 1000.0 : 0.0;
        alpha = fade_ms > 0 ? static_cast<float>(1.0 - t / fade_ms) : 0.0f;
        if (alpha <= 0.0f)
            return;
    }

    focus::LiveView lv;
    focus::FocusInfo fi;
    if (!focus::live_view(ctx, &lv) || !focus::current(ctx, &fi) || fi.screen != lv.screen ||
        fi.node < 0 || lv.window < 0)
        return;
    const focus::Node &n = lv.screen->nodes[static_cast<size_t>(fi.node)];
    if (n.describe.empty())
        return;
    const focus::Resolved *res = nullptr;
    for (const focus::Resolved &r : *lv.res)
        if (r.node == fi.node && (!n.is_list() || r.item == fi.item))
            res = &r;
    int32_t arg = -1;
    if (!res || !describe_arg(n, *res, &arg))
        return;
    s.arg = arg;

    char buf[kTextCap];
    buf[0] = '\0';
    if (ctx.host.query_text(ctx.host.user, n.describe.c_str(), arg, buf, kTextCap) != 1 ||
        buf[0] == '\0')
        return;
    buf[kTextCap - 1] = '\0';
    if (s.text != buf) {
        s.text = buf;
        s.wrapped_w = -1;
    }

    /* placement beside the window, in this style's space */
    const Space sp = make_space(ctx, s);
    s.sp = sp;
    const fgp_ui_window &win = lv.ui->windows[static_cast<size_t>(lv.window)].win;
    const int sl = sp.lx(0), sr = sp.lx(ctx.host_state.screen_w);
    const int st = sp.ly(0), sb = sp.ly(ctx.host_state.screen_h);
    const int wl = sp.lx(win.rect.x), wr = sp.lx(win.rect.x + win.rect.w), wt = sp.ly(win.rect.y);
    const int gap = sp.len(s.gap);
    const int room[2] = {wl - sl - gap - sp.margin, sr - wr - gap - sp.margin};
    const int want_w = crisp(s) ? s.width_em * sp.em + 2 * sp.pad : s.width;
    int side = s.side == 1 ? 1 : 0;
    bool over = false;
    if (room[side] < sp.min_w) {
        if (room[1 - side] >= sp.min_w) {
            side = 1 - side;
        } else {
            over = true; /* the preferred side, overlapping the window */
        }
    }
    const int box_w =
        over ? std::min(sp.min_w, sr - sl - 2 * sp.margin) : std::min(want_w, room[side]);
    int box_x = side == 0 ? wl - gap - box_w : wr + gap;
    box_x = std::max(sl + sp.margin, std::min(box_x, sr - sp.margin - box_w));
    const int inner_w = std::max(1, box_w - 2 * sp.pad);

    /* bottom: the interface bar when it is below the window's top, else the screen */
    int bottom = sb - sp.margin;
    if (const focus::UiWindow *bar = find_tag(*lv.ui, "ifacebar"))
        if (bar->win.rect.y > win.rect.y)
            bottom = std::min(bottom, sp.ly(bar->win.rect.y) - sp.margin);

    if (s.wrapped_w != inner_w || s.wrapped_bottom != bottom ||
        s.wrapped_palette != ctx.host_state.palette_generation || s.wrapped_rgba != s.text_rgba ||
        s.wrapped_title_rgba != s.title_rgba || s.wrapped_em != sp.em ||
        s.wrapped_style != s.cur_style) {
        rewrap(ctx, s, inner_w);
        s.wrapped_bottom = bottom;
        if (s.lines.size() > static_cast<size_t>(kMaxLines))
            s.lines.resize(static_cast<size_t>(kMaxLines));
    }

    DrawList &dl = ov->list;
    for (size_t i = 0; i < s.lines.size(); ++i)
        prepare_line(ctx, s, dl, i);
    auto height = [&s, &sp]() {
        bool title = false, body = false;
        int h = 0;
        for (const Line &l : s.lines) {
            h += l.h;
            title = title || l.title;
            body = body || !l.title;
        }
        return h + (title && body ? 2 * sp.title_gap + sp.sep : 0) + 2 * sp.pad;
    };
    int box_h = height();
    int box_y = wt;
    if (box_y + box_h > bottom)
        box_y = std::max(st + sp.margin, bottom - box_h);
    /* drop lines that still do not fit; the last kept one ends in "..." (until the next wrap) */
    if (box_y + box_h > bottom && s.lines.size() > 1) {
        while (s.lines.size() > 1 && box_y + box_h > bottom) {
            s.lines.pop_back();
            box_h = height();
        }
        Line &last = s.lines.back();
        last.text += kEllipsis;
        last.w = -1;
        prepare_line(ctx, s, dl, s.lines.size() - 1);
        box_h = height();
        s.cut = true;
    }

    const fgp_rect box{box_x, box_y, box_w, box_h};
    dl.rect_fill(sp.space, box, fade(s.back_rgba, alpha));
    dl.rect_outline(sp.space, box, fade(s.rim_rgba, alpha), sp.rim);
    int y = box_y + sp.pad;
    const int x = box_x + sp.pad;
    for (size_t i = 0; i < s.lines.size(); ++i) {
        const Line &l = s.lines[i];
        if (i > 0 && s.lines[i - 1].title && !l.title) {
            y += sp.title_gap;
            dl.rect_fill(sp.space, fgp_rect{x, y, inner_w, sp.sep}, fade(s.title_rgba, alpha));
            y += sp.sep + sp.title_gap;
        }
        const int id = kImageBase + static_cast<int>(i);
        const bool raster = crisp(s) ? l.w > 0 : host_font(ctx);
        if (raster && dl.has_image(id)) {
            /* crisp lines: the raster (ascent + descent high, pen at x 1) centred in the line
             * pitch, drawn 1:1 */
            fgp_rect src{0, 0, l.w, l.h};
            fgp_rect dst{x, y, l.w, l.h};
            if (crisp(s)) {
                const ttf::Metrics m = ttf::metrics(face(s), static_cast<float>(sp.em));
                src.h = m.ascent + m.descent;
                dst = fgp_rect{x - 1, y + (l.h - src.h) / 2, l.w, src.h};
            }
            if (alpha >= 1.0f)
                dl.image(sp.space, id, src, dst);
            else
                dl.glyph(sp.space, id, src, dst, fade(0xFFFFFFFFu, alpha));
        } else if (!crisp(s)) {
            dl.text(sp.space, x, y, l.text.c_str(),
                    fade(l.title ? s.title_rgba : s.text_rgba, alpha), 1);
        }
        y += l.h;
    }

    s.shown = true;
    s.box = box;
    s.placement = std::string(side == 0 ? "left" : "right") + (over ? "_over" : "");
}

bool d_init(Ctx &, void **out) {
    State *s = new (std::nothrow) State();
    if (!s)
        return false;
    *out = s;
    return true;
}

void d_dump(Ctx &, void *p, cJSON *obj) {
    State &s = *static_cast<State *>(p);
    cJSON_AddBoolToObject(obj, "shown", s.shown);
    cJSON_AddStringToObject(obj, "text", s.shown ? s.text.c_str() : "");
    cJSON_AddNumberToObject(obj, "arg", s.arg);
    cJSON_AddStringToObject(obj, "placement", s.placement.c_str());
    cJSON *b = cJSON_AddObjectToObject(obj, "box");
    cJSON_AddNumberToObject(b, "x", s.box.x);
    cJSON_AddNumberToObject(b, "y", s.box.y);
    cJSON_AddNumberToObject(b, "w", s.box.w);
    cJSON_AddNumberToObject(b, "h", s.box.h);
    cJSON_AddNumberToObject(obj, "lines", s.shown ? static_cast<double>(s.lines.size()) : 0.0);
    cJSON_AddBoolToObject(obj, "cut", s.shown && s.cut);
    cJSON_AddStringToObject(obj, "style", kStyleNames[s.cur_style]);
    cJSON_AddStringToObject(obj, "space", s.sp.space == FGP_SPACE_OUTPUT ? "output" : "logical");
    cJSON_AddNumberToObject(obj, "text_px", s.sp.em);
    cJSON_AddNumberToObject(obj, "line_px", s.sp.line_h);
}

void d_shutdown(Ctx &, void *p) {
    delete static_cast<State *>(p);
}

} // namespace
} // namespace overlay
} // namespace fgp

extern const fgp::Module fgp_module_describe = {"describe",
                                                fgp::overlay::d_init,
                                                nullptr,
                                                fgp::overlay::d_tick,
                                                nullptr,
                                                nullptr,
                                                nullptr,
                                                fgp::overlay::d_dump,
                                                fgp::overlay::d_shutdown};
