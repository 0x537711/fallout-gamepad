/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * Camera (architecture §3.9, UX §4.3 "Camera rules"). The engine does not follow the player, so
 * every camera move is ours: FGP_CMD_SCROLL_MAP (tile steps, 32 px in x and 24 px in y, the
 * engine's own scroll step and limits) and FGP_CMD_CENTER_ON, performed in this module's
 * safe_point hook (WORLD and COMBAT_TURN phases).
 *
 * States (state JSON modules.camera.state):
 *   follow   Keep the subject inside camera.dead_box_w x camera.dead_box_h (given at 640x480,
 *            scaled per axis to the logical screen), scrolling just enough when it leaves.
 *            The subject is the player, or in combat the destination hex when one is set
 *            (set_subject_tile, M02). camera.follow = false turns following off.
 *   look     The world.look overlay is up (LT held; or toggled, hold.camera_mode = toggle).
 *            Following is suspended; the stick with role `pan` scrolls at camera.pan_speed
 *            screen heights per second at full deflection (camera.invert_x / _y), accumulated
 *            from sub-step velocity. Survey (camera.look_survey): every candidate (Interactable;
 *            in combat Targets) gets FGP_HL_FAINT and a small name label; a thing whose outline
 *            is FGP_HL_FOCUS keeps it and gets no Survey label (the focus has its own).
 *   parked   After look ends the camera stays. With camera.return_mode = next_step, the
 *            subject's next move (a new player tile, or FGP_PF_MOVING) starts the return; if the
 *            player is already walking when look ends, the return starts at once.
 *   return   Eases the subject back to the view centre as tile-step scrolls spread over
 *            camera.recenter_ms (0 = one cut), then follow. Done when the subject is within half a
 *            step of the centre; a refused scroll (map limit), or a second ease time passing,
 *            ends it early.
 * Tap LT (camera.center), a double tap in toggle mode, and (camera.recenter_on_turn) combat
 * start or the start of the player's turn centre on the player at once (FGP_CMD_CENTER_ON -1)
 * and go to follow. A turn start is a combat.turn tick after a tick out of it, or the first
 * combat.turn tick after the host reported a turn boundary (context::turn_generation, B3). A pan
 * step marks the LT hold as used, so its release is not a tap.
 *
 * Someone else's turn (combat.wait, F1: the host ticks while the others act): look, pan, follow
 * and return work, and their scrolls carry FGP_PHASE_COMBAT_WAIT (the engine's edge scroll works
 * then). Tap LT and the double tap centre nothing there (counters.wait_ignored); an automatic
 * recentre (combat start seen in an enemy turn) is never performed at a COMBAT_WAIT safe point and
 * waits for the player's turn.
 *
 * Always, on the map: when the subject's point is outside the view, an arrow at the view edge
 * points to it. The view is derived from the camera's centre tile (query_tile): its width is the
 * logical screen and its height twice the centre's y (the engine centres the view tile in the
 * iso window, which ends at the interface bar).
 *
 * Off the hex map (player_tile < 0, a screen tag, or a non-world context) nothing scrolls and
 * nothing is drawn; a map change goes back to follow.
 *
 * Pixel scrolling (docs/design/smooth-camera.md): when the host answers query_int
 * "camera.scroll_px" = 1 (asked once per map; one log line the first time it does not), follow
 * moves the view in px with FGP_CMD_SCROLL_PX (same phases as SCROLL_MAP; 0 = nothing moved, a
 * refusal). The view centre is then the centre tile's point minus host_state.map_offset. The
 * camera works on camera-free positions, px from an anchor tile (the first camera_center_tile of
 * the map, re-read every tick; a new one when it stops being valid): the view centre C and the
 * subject S. S is low-passed by a critically damped spring with time constant camera.smooth_ms
 * (0 = raw), snapped on a map change, a new anchor, CENTER_ON, and a jump of more than half the
 * screen height. Follow moves the view by exactly the part of S - C outside the dead box, whole
 * px towards zero (no rounding up, so no overshoot). Look sends the pan accumulators as whole px
 * every tick (the fraction carries; no tile-step extraction). Return eases S - C to 0 over
 * camera.recenter_ms with smoothstep (3t^2 - 2t^3) on the offset it started from, tracking the
 * subject as it moves; done within 1 px, or after a second ease time. Tap LT, the double tap
 * and the turn recentres use that ease towards the player, the cut's target, even when the
 * combat destination is the subject (camera.recenter_ms 0: the CENTER_ON cut, as above). Such a
 * recentre ease that ends short (a SCROLL_PX refused, or the second ease time passing with the
 * player still outside the view) falls back to the CENTER_ON cut, so a tap always brings the
 * player on screen.
 * Rest is the host's signal, not the reported point (the idle animation moves the point by
 * its frame offsets, by any amount): the player tile, FGP_PF_MOVING and the combat subject tile
 * (M02) unchanged. Settle (follow and parked): after camera.settle_delay_ms of rest with the
 * camera still (no move but the settle's own), the filtered subject within 1 px of the reported
 * point on both axes (the filter has arrived: no tail to push past the box), and follow with
 * nothing to do, the view eases over camera.settle_ms (smoothstep, whole px) to residual 0: the
 * move (map_offset_x + k*32, map_offset_y + j*24), k, j in {-1, 0, 1}, smallest |dx| + |dy|.
 * Follow takes the smallest that keeps S in the dead box, else (a box under a step, e.g.
 * camera.dead_box_w < 32) the smallest, and follow waits for that settle. Parked (LT released:
 * the camera stays put) takes the nearest only (at most half a step per axis), wherever S is.
 * Then the view holds: follow and the settle send nothing until the rest ends (a new tile,
 * walking, a new destination), or look, a return, a map change or CENTER_ON, or the view moves
 * by something else (then it settles again). Once per rest, and again after any other camera move.
 * The end of the rest stops a running settle (follow takes over). The view moving other than by the
 * camera's own SCROLL_PX (a mouse or keyboard scroll, a new anchor) stops a settle and ends a hold,
 * and the settle starts again after camera.settle_delay_ms with the view still (a mouse that keeps
 * scrolling is never fought); a settle step refused at a map limit keeps that axis where it got and
 * finishes the other, and is not retried until the subject moves or a combat turn boundary
 * (the turn generation changes, or the base switches between combat.turn and combat.wait) finds
 * the view off the grid; a boundary also forgets the refused follow directions, since a refusal
 * in an enemy turn may be the host's gate (no scroll while the engine's own is off). Hosts:
 * see FGP_CMD_SCROLL_PX for the contract this relies on. camera.settle_ms 0 never
 * settles. Refusals (SCROLL_PX 0, nothing moved): follow holds only the refused direction at that
 * (centre, player) pair, the other axis keeps following (a move clamped on one axis that moved the
 * other is not a refusal); a return goes to follow; look clears its accumulators. Positions are
 * re-read from the host every tick. Without the capability everything above is the tile-step
 * camera, unchanged.
 */
#ifndef FGP_WORLD_CAMERA_H
#define FGP_WORLD_CAMERA_H

#include "core/ctx_internal.h"

#include <cstdint>

namespace fgp {
namespace camera {

enum class Mode { Follow, Look, Parked, Return };

const char *mode_name(Mode m);

/** Current state (Follow when the module is absent). */
Mode mode(Ctx &ctx);

/** Read-only view of the module's counters for measurement (harness/trace.h, T1.1). */
struct Probe {
    Mode mode = Mode::Follow;
    uint64_t scrolls = 0, scroll_steps = 0, refused = 0, centers = 0;
    int last_dx = 0, last_dy = 0, last_result = -1;
    bool on_map = false;
    bool px = false;           /* the host scrolls in px (camera.scroll_px) on this map */
    uint64_t settle_moves = 0; /* SCROLL_PX commands performed for the settle to the grid */
    int64_t settle_px_x = 0, settle_px_y = 0; /* the px those commands asked for, summed */
};
/** The counters as they are (a default Probe when the module is absent). */
Probe probe(Ctx &ctx);

/** Combat subject: the destination hex (M02) while one is shown, -1 = the player. */
void set_subject_tile(Ctx &ctx, int32_t tile);

/* ---- pure helpers (unit-tested) ---- */

/** Whole steps nearest to an offset, ties towards zero (|offset| <= step/2 gives 0). */
int nearest_steps(int offset_px, int step_px);

/** Tile steps that bring an offset back inside +-half (0 when already inside). */
int follow_steps(int offset_px, int half_px, int step_px);

/** Steps to issue this tick of `remaining` when `left_us` of the ease are left and the tick took
 *  `dt_us`: all of it when the time is up, else the proportional share, with the fraction carried
 *  to the next tick in *carry (may be nullptr). */
int ease_steps(int remaining, uint64_t left_us, uint64_t dt_us, double *carry);

/** Point on the border of `view` inset by `inset` where the ray from the view centre towards
 *  (px, py) leaves it. */
void edge_point(const fgp_rect &view, int inset, int px, int py, int *ex, int *ey);

} // namespace camera
} // namespace fgp

extern const fgp::Module fgp_module_camera;

#endif
