/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#include "overlay/drawlist.h"

namespace fgp {
namespace overlay {

void FocusFrame::nudge(NudgeDir dir, uint64_t now_us) {
    active_ = true;
    dir_ = dir;
    start_us_ = now_us;
}

bool FocusFrame::nudging(uint64_t now_us) const {
    if (!active_ || now_us < start_us_ || style.nudge_ms <= 0)
        return false;
    return (now_us - start_us_) < static_cast<uint64_t>(style.nudge_ms) * 1000u;
}

int FocusFrame::offset(uint64_t now_us) const {
    if (!nudging(now_us))
        return 0;
    int64_t t = static_cast<int64_t>(now_us - start_us_); /* us */
    int64_t total = static_cast<int64_t>(style.nudge_ms) * 1000;
    int64_t tri = t < total - t ? t : total - t; /* 0 .. total/2 */
    return static_cast<int>((static_cast<int64_t>(style.nudge_px) * tri * 2 + total / 2) / total);
}

void FocusFrame::emit(DrawList &dl, fgp_rect e, uint64_t now_us) const {
    int off = offset(now_us);
    int dx = 0, dy = 0;
    switch (dir_) {
    case NudgeDir::Up:
        dy = -off;
        break;
    case NudgeDir::Down:
        dy = off;
        break;
    case NudgeDir::Left:
        dx = -off;
        break;
    case NudgeDir::Right:
        dx = off;
        break;
    }
    int f = style.frame_px, r = style.rim_px;
    fgp_rect amber = {e.x - f + dx, e.y - f + dy, e.w + 2 * f, e.h + 2 * f};
    fgp_rect rim = {amber.x - r, amber.y - r, amber.w + 2 * r, amber.h + 2 * r};
    dl.rect_outline(FGP_SPACE_LOGICAL, rim, style.rim_rgba, r);
    dl.rect_outline(FGP_SPACE_LOGICAL, amber, style.frame_rgba, f);
}

} // namespace overlay
} // namespace fgp
