/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * Input-mode arbiter (architecture 3.4, UX 6.4/6.5): decides per event whether the pad or the
 * real mouse/touch/keyboard owns the engine pointer. "Whoever touched input last owns it."
 *
 *   mouse mode  <- physical mouse motion accumulating past `mouse_motion_px` (unless a stick is
 *                  deflected: Steam desktop-layout double input), a mouse button, a key, a touch
 *   pad mode    <- a pad button or trigger press, or a stick above the deadzone
 *
 * Motion events that echo our own warp_os_cursor are dropped. The context starts in mouse mode:
 * the game looks original until the pad is used.
 *
 * Tunables: stick.l.deadzone, stick.r.deadzone, trigger.engage, pointer.mouse_motion_px,
 * pointer.mouse_motion_window_ms, pointer.warp_echo_polls.
 *
 * Module `pointer_arbiter` sits early in the pipeline (after the device layer) so that pad input
 * seen this tick already counts when later modules ask the driver for a click.
 */
#ifndef FGP_POINTER_ARBITER_H
#define FGP_POINTER_ARBITER_H

#include "core/ctx_internal.h"

#include <cstdint>

namespace fgp {
namespace pointer {

enum class InputMode { Mouse, Pad };

const char *input_mode_name(InputMode m);

/** Current mode. Mouse when the arbiter module is not running. */
InputMode input_mode(Ctx &ctx);

/** now_us of the tick (or of the last tick before the event) that set the current mode. */
uint64_t input_mode_since_us(Ctx &ctx);

/** True while a pad stick is above the deadzone (as of the last tick). */
bool stick_deflected(Ctx &ctx);

/**
 * Resume-from-mouse hook for the focus runtime. After a mouse -> pad switch this returns true
 * once, with the engine cursor position (logical) at the moment the pad took over. The runtime
 * resumes focus from the element under that point if one is bound, else from its memory.
 * Returns false when no switch is pending.
 */
bool take_resume_point(Ctx &ctx, int32_t *x, int32_t *y);

/** Called by the driver right after it warps the OS cursor: motion events during the next
 *  warp_echo_polls polls are treated as the warp's echo. */
void note_warp(Ctx &ctx);

} // namespace pointer
} // namespace fgp

#endif
