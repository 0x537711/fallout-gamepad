/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * Wheels (architecture §3.14, UX §2.4, §2.5; task Q01). One widget, two wheels:
 *
 *   object     the action wheel on the focused thing (with no focus: on the player). Opened by
 *              `radial.open:object`: hold A (the left stick steers) or hold RB (the right stick
 *              steers), the same slots either way; the x-wheel preset opens it on tap X.
 *   shortcuts  the shortcuts wheel around the player (hold Menu), steered by `wheel.steer`.
 *   item       the item wheel on a focus screen (hold A on an inventory item or slot,
 *              `radial.open:item`, the left stick steers): its wedges are the focused node's
 *              hold_wheel verbs (focus::wheel_target) placed by data/wheels/item.json; a pick
 *              hands the verb back to the focus runtime (focus::run_wheel_verb), which runs it
 *              on the target the wheel opened on. A node without hold_wheel opens nothing: the
 *              hold runs its A activation instead (focus::request_activate). Centred on the
 *              target's click rect.
 *
 * Opening, closing and the left-stick gate belong to the binding layer (bindings.cc pushes and
 * pops the radial.object / radial.shortcuts overlays). This module follows those events:
 *
 *   radial.open:<w> Open     the opening button passed its hold threshold: the wheel opens,
 *                            steered by that binding's aim stick while the button is held
 *   radial.open:<w> Tap      (a tap-to-open binding, x-wheel) opens it already released
 *   radial.open:<w> Release  aimed: the highlighted wedge is picked (the gesture's latched
 *                            direction, so stick and button let go together still pick).
 *                            Not aimed: the binding layer either closed the overlay (the action
 *                            wheel; nothing is done) or kept it (wheel.action_stay_open, the
 *                            shortcuts wheel's wheel.stay_open): it stays open, either stick
 *                            (shortcuts: wheel.steer) steers and A picks
 *   radial.open:<w> Cancel   release-all and friends: closed, nothing done
 *   radial.pick (A)          picks the highlighted wedge (nothing highlighted: closes)
 *   radial.close (B)         closes; nothing falls through to the world
 * The overlay disappearing for any other reason closes the wheel too. In toggle mode
 * (hold.radial_mode) there is no Release: the wheel stays open and A picks.
 *
 * Slots are data: data/wheels/object.json places the verbs of query_object_actions
 * (fgp_radial_item.slot, FGP_RADIAL_*) by verb; data/wheels/shortcuts.json gives each direction a
 * host action (resolve_action). Entries an object does not offer, host actions the host does not
 * know and shortcuts marked `"combat": false` while in combat are dimmed, never removed; picking
 * a dimmed wedge closes the wheel with nothing done. Without query_object_actions the default
 * action and Look still work (FGP_CMD_INTERACT / FGP_CMD_LOOK).
 *
 * Steering: the deflection `radial.deadzone` highlights the wedge nearest the stick direction;
 * a highlighted wedge keeps the highlight until the stick points `wheel.hysteresis_deg` past its
 * edge; the highlight latches `radial.latch_ms` after the stick drops.
 *
 * Output at the next safe point (phases WORLD | COMBAT_TURN): FGP_CMD_RADIAL_PICK on the target
 * (arg = item command, arg2 = item arg), or FGP_CMD_HOST_ACTION. A pick or close emits
 * {"event":"wheel",...} with the drill-verb measurements of that opening (which stick, one motion
 * or two steps, wedges passed through, time open); a shortcut with a "toast" emits a toast event.
 *
 * Drawn (overlay draw list, logical space): the labelled wedges round the centre at
 * `wheel.radius_px` or further out when their boxes would touch (layout()), each the host's icon
 * (fetch_icon; a plain box without one) and a word in the engine font (rasterize_text; built-in
 * font without it), the highlighted one amber (overlay.focus_color), dimmed ones darkened; the
 * target's name and the opening button's glyph in the centre (overlay/hud.h; center_glyph()'s
 * text where there is no art); the highlighted wedge wears the glyph of the button that picks it
 * (letting go of the opening button while held, else radial.pick's button) in its top-right
 * corner. No hint text. Toasts are drawn by the hud. The wheel is kept inside the screen,
 * above the interface bar.
 *
 * Module `wheel`, after `world_act` (it reads bindings actions and the world focus). State JSON
 * `wheel`: {open, kind, phase, target, name, opener, highlight, slots[], opens, picks,
 * cancels, last{...}}.
 */
#ifndef FGP_WIDGETS_WHEEL_H
#define FGP_WIDGETS_WHEEL_H

#include "core/ctx_internal.h"

#include <string>
#include <vector>

namespace fgp {
namespace wheel {

enum class Kind { None, Object, Shortcuts, Item };

/** The eight directions, clockwise from up; slot i points at i * 45 degrees. */
constexpr int kSlots = 8;

struct SlotView {
    std::string label;
    bool enabled = false;
    bool badge = false;
    std::string reason; /* a dimmed wedge's why (the data's reason; "" when enabled) */
    std::string icon;   /* what the last draw showed: "host" (fetch_icon), "lib" (our atlas art),
                           "box" (the plain fallback box); "" before the first draw */
};

struct View {
    Kind kind = Kind::None;
    bool held = false; /* the opening button is still down (it picks on release) */
    fgp_handle target = FGP_HANDLE_NONE;
    std::string name;
    int opener = -1;    /* logical input that opened it, -1 = none (tap-opened) */
    int highlight = -1; /* 0..7 or -1 */
    SlotView slots[kSlots];
};

View view(Ctx &ctx);

/** Measured size of one wedge: its host icon (0 = none) and its word. */
struct CellSize {
    bool present = false; /* the slot has a label */
    int iw = 0, ih = 0, lw = 0, lh = 0;
};
struct SlotRects {
    bool present = false;
    fgp_rect cell = {0, 0, 0, 0}, icon = {0, 0, 0, 0}, label = {0, 0, 0, 0};
};
struct Layout {
    int radius = 0;
    int cell_w = 0, cell_h = 0; /* every present wedge has the same box */
    SlotRects slots[kSlots];
    fgp_rect centre = {0, 0, 0, 0};
    std::string pick_glyph; /* drawn: the glyph on the highlighted wedge ("" when none) */
};

/** Wedge layout round (0, 0): every present wedge gets the same box (the largest icon area,
 *  a fallback box where the host has no icon, and the longest word under it). The radius starts
 *  at `base_radius` (wheel.radius_px) and grows until no two wedges, and no wedge and the
 *  centre box, come closer than 2 px. */
Layout layout(const CellSize cells[kSlots], int base_radius, int centre_w, int centre_h);

/** The layout of the last drawn frame, in logical screen coordinates (empty when closed). */
Layout last_layout(Ctx &ctx);
bool is_open(Ctx &ctx);

/** Text for a button ("A", "RB", "Menu"): the state JSON and the wheel centre
 *  when the glyph atlas has no art for it (the centre draws the glyph otherwise, G02). */
std::string center_glyph(int input);

/** Slot index of a direction name ("up", "up_right", ... "up_left"), -1 if unknown. */
int dir_index(const char *name);

} // namespace wheel
} // namespace fgp

extern const fgp::Module fgp_module_wheel;

#endif
