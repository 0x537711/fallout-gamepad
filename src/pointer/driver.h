/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * Pointer driver (architecture 3.4). The pad never steers a cursor: the driver only *places* the
 * engine pointer at a point the library chose (a focused element's hotspot, the combat destination
 * hex) and sequences button presses there, one step per engine poll.
 *
 * A poll is one fgp_tick; the engine reads the result with fgp_get_pointer from its mouse poll.
 * The engine's window manager makes one hover transition per poll and takes a press only on the
 * button it already treats as hovered: when the pointer moves off a button onto another, the
 * first poll only leaves the old one and the next enters the new one. So a click that moves the
 * pointer waits click_leave_polls more before the press. With the default tunables:
 *
 *   poll 0   owned, at (x, y), no button     the engine leaves the button under the old spot
 *   poll 1   owned, at (x, y), no button     (click_leave_polls) it enters the element
 *   poll 2   owned, at (x, y), button down   (after click_hover_polls polls at the spot)
 *   poll 3   owned, at (x, y), button up     (after click_hold_polls polls held)
 *
 * A click on the spot the engine already saw (the cursor rests on the focused element) skips
 * poll 1. "Moved" compares with the last published spot, and an unpublished pointer (first
 * placement after a mouse takeover) always counts as moved: the real mouse may have left the
 * engine on a button.
 *
 * After the release the pointer stays at (x, y) for one poll before any queued move, so the
 * engine sees the release where the press was. hold_click/drag_to/release give press-move-release
 * drags. Requests are queued; they are accepted only in pad mode (see arbiter.h) and dropped by a
 * mouse takeover or a release-all. owned is 0 until the driver has placed the pointer in the
 * current pad-mode stretch, and always 0 in mouse mode.
 *
 * Each published position change is mirrored to the OS cursor with host->warp_os_cursor (logical
 * coordinates), and the arbiter is told so it drops the echo. When the engine moves its cursor by
 * itself while the driver is idle, the driver adopts that position instead of fighting it.
 *
 * Tunables: pointer.click_hover_polls, pointer.click_leave_polls, pointer.click_hold_polls,
 * pointer.world_inset_px.
 *
 * Module `pointer_driver` sits late in the pipeline, after every module that requests clicks.
 */
#ifndef FGP_POINTER_DRIVER_H
#define FGP_POINTER_DRIVER_H

#include "core/ctx_internal.h"

#include <cstdint>

namespace fgp {
namespace pointer {

/** Where a placement lands. World placements stay `world_inset_px` inside the screen so the
 *  engine's exact-border edge scroll never fires; UI placements are clamped to the screen. */
enum class Space { Ui, World };

enum class Button { Left, Right };

/** Move the pointer to (x, y) without clicking (the cursor follows focus). */
bool place(Ctx &ctx, int32_t x, int32_t y, Space space = Space::Ui);

/** Move, wait, press, wait, release. False when refused (mouse mode, a button is held, queue
 *  full, driver not running). */
bool click(Ctx &ctx, int32_t x, int32_t y, Space space = Space::Ui, Button b = Button::Left);
inline bool right_click(Ctx &ctx, int32_t x, int32_t y, Space space = Space::Ui) {
    return click(ctx, x, y, space, Button::Right);
}

/** Move, wait, press and keep the button held (start of a drag). */
bool hold_click(Ctx &ctx, int32_t x, int32_t y, Space space = Space::Ui, Button b = Button::Left);
/** Move while the held button stays down. False when nothing is held. */
bool drag_to(Ctx &ctx, int32_t x, int32_t y, Space space = Space::Ui);
/** Release the held button where the pointer is. False when nothing is held. */
bool release(Ctx &ctx);

/** True while queued steps remain or a button is held. */
bool busy(Ctx &ctx);

/** True while queued steps remain (a held button alone does not count). */
bool queued(Ctx &ctx);

/** Arbiter -> driver: the real mouse took over. Drops queued steps and held buttons and marks the
 *  pointer unowned at once (before the engine's next mouse poll). */
void abandon(Ctx &ctx);

} // namespace pointer
} // namespace fgp

#endif
