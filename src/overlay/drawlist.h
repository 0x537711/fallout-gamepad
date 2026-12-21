/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * Overlay draw-list builder (architecture 3.16). Modules emit commands into the pending list
 * during a tick; the overlay module (last in the pipeline) publishes it into ctx->draw_list.
 * The published list stays valid until the next publish.
 */
#ifndef FGP_OVERLAY_DRAWLIST_H
#define FGP_OVERLAY_DRAWLIST_H

#include "core/ctx_internal.h"
#include "overlay/focusframe.h"

#include <cstdint>
#include <string>
#include <vector>

namespace fgp {
namespace overlay {

/** Image id reserved for the built-in debug font atlas (see font.cc). */
constexpr int kFontImageId = 1;

class DrawList {
public:
    /* ---- building (pending list) ---- */
    void rect_fill(int space, fgp_rect r, uint32_t rgba);
    void rect_outline(int space, fgp_rect r, uint32_t rgba, int thickness);
    void line(int space, int x0, int y0, int x1, int y1, uint32_t rgba, int thickness = 1);
    void polyline(int space, const fgp_point *pts, int n, uint32_t rgba, int thickness = 1);
    void hex_outline(int space, fgp_rect bbox, uint32_t rgba, int thickness = 1);
    /** Fallout tile hexagon: a 32x16 box centred on (cx, cy). */
    void hex_outline_at(int space, int cx, int cy, uint32_t rgba, int thickness = 1);
    /** Ring inscribed in r; start and sweep in millidegrees, clockwise from 12 o'clock. */
    void arc(int space, fgp_rect r, int start_mdeg, int sweep_mdeg, uint32_t rgba, int thickness);
    void glyph(int space, int image_id, fgp_rect src, fgp_rect dst, uint32_t rgba);
    void image(int space, int image_id, fgp_rect src, fgp_rect dst);
    void clip_push(int space, fgp_rect r);
    void clip_pop();
    /** Debug text in the built-in 6x10 font. (x, y) is the top-left; scale >= 1 is an integer
     *  magnification. Returns the width drawn. Non-ASCII characters draw as '?'. */
    int text(int space, int x, int y, const char *s, uint32_t rgba, int scale = 1);

    /* ---- image registry ---- */
    /** Register or replace an RGBA8 image. Its generation is bumped only when w, h or pixels
     *  differ from what is registered. Returns the generation. */
    int set_image(int id, int w, int h, const void *rgba);
    bool has_image(int id) const;

    /* ---- publishing ---- */
    /** Make the pending commands the published list in `out` and clear the pending list. The
     *  list generation increases when commands, points or any image generation changed since the
     *  previous publish. */
    void publish(fgp_draw_list &out);

    int pending_count() const { return static_cast<int>(pending_.size()); }
    void clear_pending();

private:
    struct Image {
        int id, w, h, generation;
        std::vector<uint8_t> rgba;
    };
    fgp_draw_cmd &add(int op, int space);
    std::vector<fgp_draw_cmd> pending_, published_;
    std::vector<fgp_point> pending_pts_, published_pts_;
    std::vector<Image> images_;
    std::vector<int> published_image_gens_; /* pairs: id, generation */
    std::vector<fgp_image_info> infos_;
    uint32_t generation_ = 0;
    int clip_depth_ = 0;
};

/** Debug/golden form of a published list: JSON text, stable key order, one cmd per element. */
std::string to_json(const fgp_draw_list &list);

/** Built-in font (font.cc). */
constexpr int kFontCellW = 6;
constexpr int kFontCellH = 10;
constexpr int kFontCols = 16;
constexpr int kFontRows = 6;
void font_atlas_rgba(std::vector<uint8_t> &out, int *w, int *h);
/** Source rect of c in the atlas (c outside 0x20..0x7E gives '?'). */
fgp_rect font_glyph_src(unsigned char c);

/** Per-context overlay state. */
struct OverlayState {
    DrawList list;
    FocusFrame frame;
    uint32_t tunables_gen = 0; /* frame.style follows the overlay.* tunables */
};

/** The context's overlay state, or nullptr if the overlay module is not in this context. */
OverlayState *state(Ctx &ctx);

} // namespace overlay
} // namespace fgp

extern const fgp::Module fgp_module_overlay;

#endif
