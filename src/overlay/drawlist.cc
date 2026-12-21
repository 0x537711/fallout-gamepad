/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#include "overlay/drawlist.h"
#include "tuning/tunables.h"

#include <cJSON.h>

#include <cstdlib>
#include <cstring>
#include <new>

namespace fgp {
namespace overlay {

fgp_draw_cmd &DrawList::add(int op, int space) {
    pending_.emplace_back();
    fgp_draw_cmd &c = pending_.back();
    std::memset(&c, 0, sizeof c);
    c.op = op;
    c.space = space;
    return c;
}

void DrawList::rect_fill(int space, fgp_rect r, uint32_t rgba) {
    fgp_draw_cmd &c = add(FGP_DRAW_RECT_FILL, space);
    c.rect = r;
    c.rgba = rgba;
}

void DrawList::rect_outline(int space, fgp_rect r, uint32_t rgba, int thickness) {
    fgp_draw_cmd &c = add(FGP_DRAW_RECT_OUTLINE, space);
    c.rect = r;
    c.rgba = rgba;
    c.thickness = thickness;
}

void DrawList::line(int space, int x0, int y0, int x1, int y1, uint32_t rgba, int thickness) {
    fgp_draw_cmd &c = add(FGP_DRAW_LINE, space);
    c.rect = {x0, y0, x1 - x0, y1 - y0};
    c.rgba = rgba;
    c.thickness = thickness;
}

void DrawList::polyline(int space, const fgp_point *pts, int n, uint32_t rgba, int thickness) {
    if (!pts || n < 2)
        return;
    fgp_draw_cmd &c = add(FGP_DRAW_POLYLINE, space);
    c.rgba = rgba;
    c.thickness = thickness;
    c.a0 = static_cast<int32_t>(pending_pts_.size());
    c.a1 = n;
    pending_pts_.insert(pending_pts_.end(), pts, pts + n);
}

void DrawList::hex_outline(int space, fgp_rect bbox, uint32_t rgba, int thickness) {
    fgp_draw_cmd &c = add(FGP_DRAW_HEX_OUTLINE, space);
    c.rect = bbox;
    c.rgba = rgba;
    c.thickness = thickness;
}

void DrawList::hex_outline_at(int space, int cx, int cy, uint32_t rgba, int thickness) {
    hex_outline(space, {cx - 16, cy - 8, 32, 16}, rgba, thickness);
}

void DrawList::arc(int space, fgp_rect r, int start_mdeg, int sweep_mdeg, uint32_t rgba,
                   int thickness) {
    fgp_draw_cmd &c = add(FGP_DRAW_ARC, space);
    c.rect = r;
    c.rgba = rgba;
    c.thickness = thickness;
    c.a0 = start_mdeg;
    c.a1 = sweep_mdeg;
}

void DrawList::glyph(int space, int image_id, fgp_rect src, fgp_rect dst, uint32_t rgba) {
    fgp_draw_cmd &c = add(FGP_DRAW_GLYPH, space);
    c.image_id = image_id;
    c.src = src;
    c.rect = dst;
    c.rgba = rgba;
}

void DrawList::image(int space, int image_id, fgp_rect src, fgp_rect dst) {
    fgp_draw_cmd &c = add(FGP_DRAW_IMAGE, space);
    c.image_id = image_id;
    c.src = src;
    c.rect = dst;
    c.rgba = 0xFFFFFFFFu;
}

void DrawList::clip_push(int space, fgp_rect r) {
    fgp_draw_cmd &c = add(FGP_DRAW_CLIP_PUSH, space);
    c.rect = r;
    ++clip_depth_;
}

void DrawList::clip_pop() {
    if (clip_depth_ <= 0)
        return; /* unbalanced pop: ignore rather than emit a command the renderer must reject */
    add(FGP_DRAW_CLIP_POP, FGP_SPACE_LOGICAL);
    --clip_depth_;
}

int DrawList::text(int space, int x, int y, const char *s, uint32_t rgba, int scale) {
    if (!s)
        return 0;
    if (scale < 1)
        scale = 1;
    if (!has_image(kFontImageId)) {
        std::vector<uint8_t> px;
        int w = 0, h = 0;
        font_atlas_rgba(px, &w, &h);
        set_image(kFontImageId, w, h, px.data());
    }
    int cx = x;
    for (const unsigned char *p = reinterpret_cast<const unsigned char *>(s); *p; ++p) {
        if (*p != ' ') {
            fgp_rect dst = {cx, y, kFontCellW * scale, kFontCellH * scale};
            glyph(space, kFontImageId, font_glyph_src(*p), dst, rgba);
        }
        cx += kFontCellW * scale;
    }
    return cx - x;
}

bool DrawList::has_image(int id) const {
    for (const Image &i : images_)
        if (i.id == id)
            return true;
    return false;
}

int DrawList::set_image(int id, int w, int h, const void *rgba) {
    size_t n = (w > 0 && h > 0) ? static_cast<size_t>(w) * static_cast<size_t>(h) * 4u : 0;
    for (Image &i : images_) {
        if (i.id != id)
            continue;
        if (i.w != w || i.h != h || i.rgba.size() != n ||
            (n && std::memcmp(i.rgba.data(), rgba, n) != 0)) {
            i.w = w;
            i.h = h;
            i.rgba.assign(static_cast<const uint8_t *>(rgba),
                          static_cast<const uint8_t *>(rgba) + n);
            ++i.generation;
        }
        return i.generation;
    }
    Image img;
    img.id = id;
    img.w = w;
    img.h = h;
    img.generation = 1;
    if (n)
        img.rgba.assign(static_cast<const uint8_t *>(rgba), static_cast<const uint8_t *>(rgba) + n);
    images_.push_back(static_cast<Image &&>(img));
    return 1;
}

void DrawList::clear_pending() {
    pending_.clear();
    pending_pts_.clear();
    clip_depth_ = 0;
}

void DrawList::publish(fgp_draw_list &out) {
    /* close clips left open by an emitter */
    while (clip_depth_ > 0)
        clip_pop();

    std::vector<int> gens;
    for (const Image &i : images_) {
        gens.push_back(i.id);
        gens.push_back(i.generation);
    }
    bool same = pending_.size() == published_.size() &&
                pending_pts_.size() == published_pts_.size() && gens == published_image_gens_ &&
                (pending_.empty() || std::memcmp(pending_.data(), published_.data(),
                                                 pending_.size() * sizeof(fgp_draw_cmd)) == 0) &&
                (pending_pts_.empty() || std::memcmp(pending_pts_.data(), published_pts_.data(),
                                                     pending_pts_.size() * sizeof(fgp_point)) == 0);
    if (!same)
        ++generation_;
    published_.swap(pending_);
    published_pts_.swap(pending_pts_);
    published_image_gens_.swap(gens);
    clear_pending();

    infos_.clear();
    for (const Image &i : images_) {
        fgp_image_info info;
        info.id = i.id;
        info.w = i.w;
        info.h = i.h;
        info.generation = i.generation;
        info.rgba = i.rgba.empty() ? nullptr : i.rgba.data();
        infos_.push_back(info);
    }
    out.struct_size = sizeof(fgp_draw_list);
    out.generation = generation_;
    out.cmds = published_.empty() ? nullptr : published_.data();
    out.cmd_count = static_cast<int32_t>(published_.size());
    out.images = infos_.empty() ? nullptr : infos_.data();
    out.image_count = static_cast<int32_t>(infos_.size());
    out.points = published_pts_.empty() ? nullptr : published_pts_.data();
    out.point_count = static_cast<int32_t>(published_pts_.size());
    out.cmd_stride = sizeof(fgp_draw_cmd);
    out.image_stride = sizeof(fgp_image_info);
}

/* ---- JSON ---- */

static const char *op_name(int op) {
    static const char *const names[] = {"rect_fill",   "rect_outline", "line",  "polyline",
                                        "hex_outline", "arc",          "glyph", "image",
                                        "clip_push",   "clip_pop"};
    return (op >= 0 && op < 10) ? names[op] : "?";
}

static cJSON *rect_json(const fgp_rect &r) {
    cJSON *a = cJSON_CreateArray();
    cJSON_AddItemToArray(a, cJSON_CreateNumber(r.x));
    cJSON_AddItemToArray(a, cJSON_CreateNumber(r.y));
    cJSON_AddItemToArray(a, cJSON_CreateNumber(r.w));
    cJSON_AddItemToArray(a, cJSON_CreateNumber(r.h));
    return a;
}

std::string to_json(const fgp_draw_list &l) {
    cJSON *root = cJSON_CreateObject();
    cJSON *cmds = cJSON_AddArrayToObject(root, "cmds");
    for (int i = 0; i < l.cmd_count; ++i) {
        const fgp_draw_cmd &c = l.cmds[i];
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "op", op_name(c.op));
        cJSON_AddStringToObject(o, "space", c.space == FGP_SPACE_OUTPUT ? "output" : "logical");
        cJSON_AddItemToObject(o, "rect", rect_json(c.rect));
        char col[16];
        std::snprintf(col, sizeof col, "%08X", c.rgba);
        cJSON_AddStringToObject(o, "rgba", col);
        if (c.thickness)
            cJSON_AddNumberToObject(o, "thickness", c.thickness);
        if (c.op == FGP_DRAW_GLYPH || c.op == FGP_DRAW_IMAGE) {
            cJSON_AddNumberToObject(o, "image", c.image_id);
            cJSON_AddItemToObject(o, "src", rect_json(c.src));
        }
        if (c.a0 || c.a1) {
            cJSON_AddNumberToObject(o, "a0", c.a0);
            cJSON_AddNumberToObject(o, "a1", c.a1);
        }
        cJSON_AddItemToArray(cmds, o);
    }
    cJSON *pts = cJSON_AddArrayToObject(root, "points");
    for (int i = 0; i < l.point_count; ++i) {
        cJSON *p = cJSON_CreateArray();
        cJSON_AddItemToArray(p, cJSON_CreateNumber(l.points[i].x));
        cJSON_AddItemToArray(p, cJSON_CreateNumber(l.points[i].y));
        cJSON_AddItemToArray(pts, p);
    }
    cJSON *imgs = cJSON_AddArrayToObject(root, "images");
    for (int i = 0; i < l.image_count; ++i) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddNumberToObject(o, "id", l.images[i].id);
        cJSON_AddNumberToObject(o, "w", l.images[i].w);
        cJSON_AddNumberToObject(o, "h", l.images[i].h);
        cJSON_AddNumberToObject(o, "generation", l.images[i].generation);
        cJSON_AddItemToArray(imgs, o);
    }
    char *txt = cJSON_Print(root);
    std::string s = txt ? txt : "";
    s += "\n";
    cJSON_free(txt);
    cJSON_Delete(root);
    return s;
}

/* ---- overlay module ---- */

namespace {

/* Focus-frame style from the tunables registry; keys that are not declared keep the
 * FocusFrameStyle defaults. */
void apply_style_tunables(Ctx &ctx, FocusFrameStyle &st) {
    struct {
        const char *key;
        uint32_t *u;
        int *i;
    } const map[] = {
        {"overlay.focus_color", &st.frame_rgba, nullptr},
        {"overlay.focus_rim_color", &st.rim_rgba, nullptr},
        {"overlay.focus_width_px", nullptr, &st.frame_px},
        {"overlay.focus_rim_px", nullptr, &st.rim_px},
        {"overlay.nudge_px", nullptr, &st.nudge_px},
        {"overlay.nudge_ms", nullptr, &st.nudge_ms},
    };
    for (const auto &m : map) {
        int idx = tunables::find(ctx, m.key);
        if (idx < 0)
            continue;
        double v = tunables::value(ctx, idx);
        if (m.u)
            *m.u = static_cast<uint32_t>(v);
        else
            *m.i = static_cast<int>(v);
    }
}

bool overlay_init(Ctx &, void **state) {
    OverlayState *s = new (std::nothrow) OverlayState();
    if (!s)
        return false;
    *state = s;
    return true;
}

/* Last in the pipeline: whatever earlier modules emitted this tick becomes the published list. */
void overlay_tick(Ctx &ctx, void *state, uint64_t) {
    OverlayState *s = static_cast<OverlayState *>(state);
    uint32_t gen = tunables::generation(ctx);
    if (gen != s->tunables_gen) {
        s->tunables_gen = gen;
        apply_style_tunables(ctx, s->frame.style);
    }
    s->list.publish(ctx.draw_list);
}

void overlay_shutdown(Ctx &, void *state) {
    delete static_cast<OverlayState *>(state);
}

} // namespace
} // namespace overlay
} // namespace fgp

extern const fgp::Module fgp_module_overlay = {"overlay",
                                               fgp::overlay::overlay_init,
                                               nullptr,
                                               fgp::overlay::overlay_tick,
                                               nullptr,
                                               nullptr,
                                               nullptr,
                                               nullptr,
                                               fgp::overlay::overlay_shutdown};

namespace fgp {
namespace overlay {
OverlayState *state(Ctx &ctx) {
    return module_state<OverlayState>(ctx, fgp_module_overlay);
}
} // namespace overlay
} // namespace fgp
