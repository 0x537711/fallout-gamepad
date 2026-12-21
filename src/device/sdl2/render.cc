/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * SDL2 overlay renderer: draws the context's draw list (architecture 3.16).
 *
 * Textures are cached per image id and re-uploaded when the image generation changes. They
 * belong to the renderer they were created for: the host calls fgp_sdl2_render_reset (or
 * fgp_sdl2_shutdown, fgp_destroy) before destroying that renderer. The pointer alone cannot tell
 * renderers apart: a renderer created after the old one was destroyed often gets the same
 * address, and the cached textures would then be dangling (every image and glyph draws nothing
 * from then on). If a different renderer is passed without a reset, the old textures are
 * forgotten, not destroyed (they die with their renderer).
 */

#include "device/sdl2/render_state.h"

#include "core/ctx_internal.h"

#include <SDL.h>

#include <cmath>
#include <new>
#include <vector>

namespace {

struct Tex {
    int id, gen, w, h;
    SDL_Texture *tex;
};

struct ClipEntry {
    int space;
    SDL_Rect rect;
};

struct RenderState {
    SDL_Renderer *renderer = nullptr;
    std::vector<Tex> textures;

    void drop(bool destroy) {
        if (destroy)
            for (Tex &t : textures)
                if (t.tex)
                    SDL_DestroyTexture(t.tex);
        textures.clear();
    }
    ~RenderState() { drop(true); }
};

void free_state(void *p) {
    delete static_cast<RenderState *>(p);
}

RenderState *get_state(fgp_ctx *ctx) {
    if (!ctx->sdl2_state) {
        RenderState *s = new (std::nothrow) RenderState();
        if (!s)
            return nullptr;
        ctx->sdl2_state = s;
        ctx->sdl2_state_free = free_state;
    }
    return static_cast<RenderState *>(ctx->sdl2_state);
}

SDL_Texture *upload(fgp_ctx *ctx, RenderState &rs, const fgp_image_info &img) {
    ++ctx->sdl2_render.uploads;
    SDL_Texture *n = SDL_CreateTexture(rs.renderer, SDL_PIXELFORMAT_RGBA32,
                                       SDL_TEXTUREACCESS_STATIC, img.w, img.h);
    if (n) {
        SDL_SetTextureBlendMode(n, SDL_BLENDMODE_BLEND);
        SDL_UpdateTexture(n, nullptr, img.rgba, img.w * 4);
    }
    return n;
}

SDL_Texture *texture_for(fgp_ctx *ctx, RenderState &rs, const fgp_image_info &img) {
    if (img.w <= 0 || img.h <= 0 || !img.rgba)
        return nullptr;
    for (Tex &t : rs.textures) {
        if (t.id != img.id)
            continue;
        if (t.gen == img.generation && t.tex)
            return t.tex;
        if (t.tex && t.w == img.w && t.h == img.h) {
            ++ctx->sdl2_render.uploads;
            SDL_UpdateTexture(t.tex, nullptr, img.rgba, img.w * 4);
            t.gen = img.generation;
            return t.tex;
        }
        if (t.tex)
            SDL_DestroyTexture(t.tex);
        t.tex = nullptr;
        SDL_Texture *n = upload(ctx, rs, img);
        t = {img.id, img.generation, img.w, img.h, n};
        return n;
    }
    SDL_Texture *n = upload(ctx, rs, img);
    rs.textures.push_back({img.id, img.generation, img.w, img.h, n});
    return n;
}

SDL_Rect to_sdl(const fgp_rect &r) {
    SDL_Rect s = {r.x, r.y, r.w, r.h};
    return s;
}

SDL_Rect intersect(const SDL_Rect &a, const SDL_Rect &b) {
    int x0 = a.x > b.x ? a.x : b.x, y0 = a.y > b.y ? a.y : b.y;
    int x1 = (a.x + a.w < b.x + b.w) ? a.x + a.w : b.x + b.w;
    int y1 = (a.y + a.h < b.y + b.h) ? a.y + a.h : b.y + b.h;
    SDL_Rect r = {x0, y0, x1 > x0 ? x1 - x0 : 0, y1 > y0 ? y1 - y0 : 0};
    return r;
}

void set_color(SDL_Renderer *r, uint32_t rgba) {
    SDL_SetRenderDrawColor(r, static_cast<Uint8>(rgba >> 24), static_cast<Uint8>(rgba >> 16),
                           static_cast<Uint8>(rgba >> 8), static_cast<Uint8>(rgba));
}

void thick_line(SDL_Renderer *r, int x0, int y0, int x1, int y1, int t) {
    if (t < 1)
        t = 1;
    bool horiz = std::abs(x1 - x0) >= std::abs(y1 - y0);
    for (int i = 0; i < t; ++i) {
        int o = i - (t - 1) / 2;
        if (horiz)
            SDL_RenderDrawLine(r, x0, y0 + o, x1, y1 + o);
        else
            SDL_RenderDrawLine(r, x0 + o, y0, x1 + o, y1);
    }
}

void outline(SDL_Renderer *r, const SDL_Rect &b, int t) {
    if (b.w <= 0 || b.h <= 0)
        return;
    if (t < 1)
        t = 1;
    if (2 * t >= b.w || 2 * t >= b.h) {
        SDL_RenderFillRect(r, &b);
        return;
    }
    SDL_Rect top = {b.x, b.y, b.w, t}, bot = {b.x, b.y + b.h - t, b.w, t};
    SDL_Rect left = {b.x, b.y + t, t, b.h - 2 * t},
             right = {b.x + b.w - t, b.y + t, t, b.h - 2 * t};
    SDL_RenderFillRect(r, &top);
    SDL_RenderFillRect(r, &bot);
    SDL_RenderFillRect(r, &left);
    SDL_RenderFillRect(r, &right);
}

void draw_arc(SDL_Renderer *r, const SDL_Rect &b, int start_mdeg, int sweep_mdeg, int t) {
    if (b.w <= 0 || b.h <= 0 || sweep_mdeg == 0)
        return;
    if (t < 1)
        t = 1;
    const double kPi = 3.14159265358979323846;
    double cx = b.x + b.w / 2.0, cy = b.y + b.h / 2.0;
    double rx = b.w / 2.0, ry = b.h / 2.0;
    double rmax = rx > ry ? rx : ry;
    double a0 = start_mdeg / 1000.0 * kPi / 180.0, sw = sweep_mdeg / 1000.0 * kPi / 180.0;
    int steps = static_cast<int>(std::fabs(sw) * rmax * 2.0) + 1;
    for (int s = 0; s <= steps; ++s) {
        double a = a0 + sw * s / steps;
        double sn = std::sin(a), cs = std::cos(a);
        for (int k = 0; k < t; ++k) {
            double px = cx + (rx - k - 0.5) * sn, py = cy - (ry - k - 0.5) * cs;
            SDL_RenderDrawPoint(r, static_cast<int>(std::floor(px)),
                                static_cast<int>(std::floor(py)));
        }
    }
}

} // namespace

void fgp_sdl2_render_release(fgp_ctx *ctx) {
    if (ctx && ctx->sdl2_state) {
        free_state(ctx->sdl2_state);
        ctx->sdl2_state = nullptr;
        ctx->sdl2_state_free = nullptr;
    }
}

extern "C" void fgp_sdl2_render_reset(fgp_ctx *ctx) {
    if (!ctx)
        return;
    ++ctx->sdl2_render.resets;
    if (ctx->sdl2_state) {
        RenderState *rs = static_cast<RenderState *>(ctx->sdl2_state);
        rs->drop(true);
        rs->renderer = nullptr;
    }
}

extern "C" int fgp_sdl2_render_overlay(fgp_ctx *ctx, struct SDL_Renderer *renderer) {
    if (!ctx || !renderer)
        return FGP_E_INVALID_ARG;
    const fgp_draw_list &dl = ctx->draw_list;
    if (dl.cmd_stride != sizeof(fgp_draw_cmd) || dl.image_stride != sizeof(fgp_image_info))
        return fgp::fail(*ctx, FGP_E_STATE, "fgp_sdl2_render_overlay: draw list stride mismatch");
    ++ctx->sdl2_render.frames;
    ctx->sdl2_render.images_drawn = 0;
    if (dl.cmd_count <= 0)
        return FGP_OK;
    RenderState *rs = get_state(ctx);
    if (!rs)
        return FGP_E_NO_MEMORY;
    if (rs->renderer != renderer) {
        rs->drop(false);
        rs->renderer = renderer;
    }

    /* save renderer state */
    int lw = 0, lh = 0;
    SDL_RenderGetLogicalSize(renderer, &lw, &lh);
    SDL_Rect saved_clip = {0, 0, 0, 0};
    SDL_bool clip_was_on = SDL_RenderIsClipEnabled(renderer);
    SDL_RenderGetClipRect(renderer, &saved_clip);
    SDL_Rect saved_vp;
    SDL_RenderGetViewport(renderer, &saved_vp);
    SDL_BlendMode saved_blend;
    SDL_GetRenderDrawBlendMode(renderer, &saved_blend);
    Uint8 sr, sg, sb, sa;
    SDL_GetRenderDrawColor(renderer, &sr, &sg, &sb, &sa);

    SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
    std::vector<ClipEntry> clips;
    int cur_space = FGP_SPACE_LOGICAL;
    SDL_RenderSetClipRect(renderer, nullptr);

    auto apply_clip = [&]() {
        for (size_t i = clips.size(); i-- > 0;)
            if (clips[i].space == cur_space) {
                SDL_RenderSetClipRect(renderer, &clips[i].rect);
                return;
            }
        SDL_RenderSetClipRect(renderer, nullptr);
    };
    auto enter_space = [&](int space) {
        if (space == cur_space)
            return;
        cur_space = space;
        if (lw > 0 && lh > 0) {
            if (space == FGP_SPACE_OUTPUT) {
                SDL_RenderSetClipRect(renderer, nullptr);
                SDL_RenderSetLogicalSize(renderer, 0, 0);
            } else {
                SDL_RenderSetLogicalSize(renderer, lw, lh);
            }
        }
        apply_clip();
    };

    for (int i = 0; i < dl.cmd_count; ++i) {
        const fgp_draw_cmd &c = dl.cmds[i];
        if (c.op == FGP_DRAW_CLIP_POP) {
            if (!clips.empty()) {
                clips.pop_back();
                apply_clip();
            }
            continue;
        }
        enter_space(c.space == FGP_SPACE_OUTPUT ? FGP_SPACE_OUTPUT : FGP_SPACE_LOGICAL);
        SDL_Rect r = to_sdl(c.rect);
        switch (c.op) {
        case FGP_DRAW_CLIP_PUSH: {
            ClipEntry e = {cur_space, r};
            for (size_t k = clips.size(); k-- > 0;)
                if (clips[k].space == cur_space) {
                    e.rect = intersect(r, clips[k].rect);
                    break;
                }
            clips.push_back(e);
            apply_clip();
            break;
        }
        case FGP_DRAW_RECT_FILL:
            set_color(renderer, c.rgba);
            SDL_RenderFillRect(renderer, &r);
            break;
        case FGP_DRAW_RECT_OUTLINE:
            set_color(renderer, c.rgba);
            outline(renderer, r, c.thickness);
            break;
        case FGP_DRAW_LINE:
            set_color(renderer, c.rgba);
            thick_line(renderer, c.rect.x, c.rect.y, c.rect.x + c.rect.w, c.rect.y + c.rect.h,
                       c.thickness);
            break;
        case FGP_DRAW_POLYLINE:
            set_color(renderer, c.rgba);
            if (c.a0 >= 0 && c.a1 >= 2 && c.a0 + c.a1 <= dl.point_count)
                for (int k = 0; k + 1 < c.a1; ++k) {
                    const fgp_point &p = dl.points[c.a0 + k], &q = dl.points[c.a0 + k + 1];
                    thick_line(renderer, p.x, p.y, q.x, q.y, c.thickness);
                }
            break;
        case FGP_DRAW_HEX_OUTLINE: {
            /* Fallout's pointy-top tile hexagon; for 32x16 this is (16,0) (31,4) (31,12) (16,15)
             * (0,12) (0,4) relative to the box */
            int x = r.x, y = r.y, w = r.w, h = r.h;
            int px[6] = {x + w / 2, x + w - 1, x + w - 1, x + w / 2, x, x};
            int py[6] = {y, y + h / 4, y + 3 * h / 4, y + h - 1, y + 3 * h / 4, y + h / 4};
            set_color(renderer, c.rgba);
            for (int k = 0; k < 6; ++k)
                thick_line(renderer, px[k], py[k], px[(k + 1) % 6], py[(k + 1) % 6], c.thickness);
            break;
        }
        case FGP_DRAW_ARC:
            set_color(renderer, c.rgba);
            draw_arc(renderer, r, c.a0, c.a1, c.thickness);
            break;
        case FGP_DRAW_GLYPH:
        case FGP_DRAW_IMAGE: {
            const fgp_image_info *img = nullptr;
            for (int k = 0; k < dl.image_count; ++k)
                if (dl.images[k].id == c.image_id)
                    img = &dl.images[k];
            SDL_Texture *t = img ? texture_for(ctx, *rs, *img) : nullptr;
            if (!t) {
                ++ctx->sdl2_render.image_failures;
                break;
            }
            SDL_Rect src = to_sdl(c.src);
            if (src.w <= 0 || src.h <= 0)
                src = {0, 0, img->w, img->h};
            if (c.op == FGP_DRAW_GLYPH) {
                SDL_SetTextureColorMod(t, static_cast<Uint8>(c.rgba >> 24),
                                       static_cast<Uint8>(c.rgba >> 16),
                                       static_cast<Uint8>(c.rgba >> 8));
                SDL_SetTextureAlphaMod(t, static_cast<Uint8>(c.rgba));
            } else {
                SDL_SetTextureColorMod(t, 255, 255, 255);
                SDL_SetTextureAlphaMod(t, 255);
            }
            if (SDL_RenderCopy(renderer, t, &src, &r) == 0)
                ++ctx->sdl2_render.images_drawn;
            else
                ++ctx->sdl2_render.image_failures;
            break;
        }
        default:
            break;
        }
    }

    /* restore renderer state */
    SDL_RenderSetClipRect(renderer, nullptr);
    if (lw > 0 && lh > 0) {
        if (cur_space == FGP_SPACE_OUTPUT)
            SDL_RenderSetLogicalSize(renderer, lw, lh);
    } else {
        SDL_RenderSetViewport(renderer, &saved_vp);
    }
    if (clip_was_on)
        SDL_RenderSetClipRect(renderer, &saved_clip);
    SDL_SetRenderDrawBlendMode(renderer, saved_blend);
    SDL_SetRenderDrawColor(renderer, sr, sg, sb, sa);
    return FGP_OK;
}
