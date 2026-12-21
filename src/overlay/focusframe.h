/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Focus-frame widget (UX 6): 2 px amber frame, 1 px dark outer rim, edge nudge. */
#ifndef FGP_OVERLAY_FOCUSFRAME_H
#define FGP_OVERLAY_FOCUSFRAME_H

#include "fallout_gamepad/fallout_gamepad.h"

#include <cstdint>

namespace fgp {
namespace overlay {

class DrawList;

enum class NudgeDir { Up, Down, Left, Right };

/* Defaults; in a context the overlay module refreshes them from the overlay.* tunables
 * (data/tunables.json) whenever the tunables change. */
struct FocusFrameStyle {
    uint32_t frame_rgba = 0xFFB000FF; /* amber */
    uint32_t rim_rgba = 0x101010FF;   /* dark */
    int frame_px = 2;
    int rim_px = 1;
    int nudge_px = 2;
    int nudge_ms = 120;
};

class FocusFrame {
public:
    FocusFrameStyle style;

    /** Start a nudge toward `dir` at now_us (restarts a running one). */
    void nudge(NudgeDir dir, uint64_t now_us);
    /** Nudge offset in px along the nudge direction at now_us: 0 -> nudge_px at half time ->
     *  0 at nudge_ms. 0 when no nudge is running. */
    int offset(uint64_t now_us) const;
    bool nudging(uint64_t now_us) const;
    /** Emit the frame around `element` (logical space): amber just outside the rectangle, the
     *  rim outside that. */
    void emit(DrawList &dl, fgp_rect element, uint64_t now_us) const;

private:
    bool active_ = false;
    NudgeDir dir_ = NudgeDir::Up;
    uint64_t start_us_ = 0;
};

} // namespace overlay
} // namespace fgp

#endif
