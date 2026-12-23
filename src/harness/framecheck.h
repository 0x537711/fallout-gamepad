/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * Composited-vs-raw frame comparison for `frame_check` (T1.6). Pure: two RGBA8 images in, counts
 * out.
 *
 * `raw` is the engine's frame at logical size; `out` the whole renderer output of the same
 * presented frame. Every output pixel inside `vp_out` (where raw is scaled into out) must equal,
 * in RGB, the raw pixel that nearest sampling picks for it:
 *     rx = floor((ox + 0.5 - vp.x) * raw_w / vp.w), and the same for y.
 * Alpha is not compared (raw alpha is forced to 255; readback alpha is backend-defined). At a
 * fractional scale on an axis (vp.w % raw_w != 0) the neighbouring source pixel on that axis is
 * accepted too: SDL backends round nearest sampling differently there. Outside vp_out the
 * letterbox must be black when `check_margins` is set, and is skipped otherwise. Pixels inside an
 * `excluded` rect grown by `margin_px` on every side (what our overlay drew) are not compared.
 */
#ifndef FGP_HARNESS_FRAMECHECK_H
#define FGP_HARNESS_FRAMECHECK_H

#include "fallout_gamepad/fallout_gamepad.h"

#include <cstdint>
#include <vector>

namespace fgp {
namespace harness {

/* Harness constants, not feel values */
constexpr int kFrameCheckMarginPx = 2; /* line rasterisation and blending at a rect's edge */
constexpr int kFirstMismatches = 20;   /* mismatches listed in the report */

struct FrameCheckIn {
    const uint8_t *raw = nullptr; /* RGBA8, logical size */
    int raw_w = 0, raw_h = 0;
    const uint8_t *out = nullptr; /* RGBA8, output size */
    int out_w = 0, out_h = 0;
    fgp_rect vp_out = {0, 0, 0, 0};
    std::vector<fgp_rect> excluded; /* output px */
    int margin_px = kFrameCheckMarginPx;
    bool check_margins = true;
};

struct FrameMismatch {
    int ox = 0, oy = 0;   /* output pixel */
    int rx = -1, ry = -1; /* the raw pixel it was compared with; -1 = letterbox (expects black) */
    uint8_t raw[3] = {0, 0, 0}, out[3] = {0, 0, 0};
};

struct FrameCheckOut {
    uint64_t checked = 0;    /* pixels compared */
    uint64_t excluded = 0;   /* pixels inside the grown excluded rects */
    uint64_t mismatches = 0; /* compared pixels that differ */
    bool integer_scale = true;
    std::vector<FrameMismatch> first; /* the first kFirstMismatches, in row order */
};

FrameCheckOut frame_check(const FrameCheckIn &in);

} // namespace harness
} // namespace fgp

#endif
