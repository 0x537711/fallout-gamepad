/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#include "harness/framecheck.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace fgp {
namespace harness {
namespace {

bool same_rgb(const uint8_t *a, const uint8_t *b) {
    return a[0] == b[0] && a[1] == b[1] && a[2] == b[2];
}

/* nearest source index of output coordinate o along an axis of `n` source px into [v0, v0+vn) */
int src_index(int o, int v0, int vn, int n) {
    const double s = (double(o) + 0.5 - double(v0)) * double(n) / double(vn);
    const int i = int(std::floor(s));
    return std::min(std::max(i, 0), n - 1);
}

} // namespace

FrameCheckOut frame_check(const FrameCheckIn &in) {
    FrameCheckOut r;
    if (!in.out || in.out_w <= 0 || in.out_h <= 0)
        return r;
    const fgp_rect &vp = in.vp_out;
    const bool have_raw = in.raw && in.raw_w > 0 && in.raw_h > 0 && vp.w > 0 && vp.h > 0;
    const bool frac_x = have_raw && vp.w % in.raw_w != 0;
    const bool frac_y = have_raw && vp.h % in.raw_h != 0;
    r.integer_scale = !frac_x && !frac_y;

    /* excluded pixels: the grown rects, clipped to the output */
    std::vector<uint8_t> mask(size_t(in.out_w) * size_t(in.out_h), 0);
    for (const fgp_rect &e : in.excluded) {
        if (e.w <= 0 || e.h <= 0)
            continue;
        const int x0 = std::max(0, e.x - in.margin_px), y0 = std::max(0, e.y - in.margin_px);
        const int x1 = std::min(in.out_w, e.x + e.w + in.margin_px);
        const int y1 = std::min(in.out_h, e.y + e.h + in.margin_px);
        for (int y = y0; y < y1; ++y)
            std::fill(mask.begin() + long(size_t(y) * in.out_w + x0),
                      mask.begin() + long(size_t(y) * in.out_w + std::max(x0, x1)), uint8_t(1));
    }

    static const uint8_t kBlack[3] = {0, 0, 0};
    for (int oy = 0; oy < in.out_h; ++oy) {
        const bool in_vy = have_raw && oy >= vp.y && oy < vp.y + vp.h;
        const int ry = in_vy ? src_index(oy, vp.y, vp.h, in.raw_h) : -1;
        for (int ox = 0; ox < in.out_w; ++ox) {
            if (mask[size_t(oy) * in.out_w + ox]) {
                ++r.excluded;
                continue;
            }
            const uint8_t *o = in.out + (size_t(oy) * in.out_w + ox) * 4;
            const bool inside = in_vy && ox >= vp.x && ox < vp.x + vp.w;
            int rx = -1;
            const uint8_t *want = kBlack;
            bool ok;
            if (inside) {
                rx = src_index(ox, vp.x, vp.w, in.raw_w);
                want = in.raw + (size_t(ry) * in.raw_w + rx) * 4;
                ok = same_rgb(want, o);
                for (int dy = frac_y ? -1 : 0; !ok && dy <= (frac_y ? 1 : 0); ++dy)
                    for (int dx = frac_x ? -1 : 0; !ok && dx <= (frac_x ? 1 : 0); ++dx) {
                        const int x = rx + dx, y = ry + dy;
                        if (x < 0 || y < 0 || x >= in.raw_w || y >= in.raw_h)
                            continue;
                        ok = same_rgb(in.raw + (size_t(y) * in.raw_w + x) * 4, o);
                    }
            } else {
                if (!in.check_margins)
                    continue;
                ok = same_rgb(kBlack, o);
            }
            ++r.checked;
            if (ok)
                continue;
            ++r.mismatches;
            if (r.first.size() < size_t(kFirstMismatches)) {
                FrameMismatch m;
                m.ox = ox;
                m.oy = oy;
                m.rx = inside ? rx : -1;
                m.ry = inside ? ry : -1;
                for (int k = 0; k < 3; ++k) {
                    m.raw[k] = want[k];
                    m.out[k] = o[k];
                }
                r.first.push_back(m);
            }
        }
    }
    return r;
}

} // namespace harness
} // namespace fgp
