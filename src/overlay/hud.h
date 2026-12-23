/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * HUD (G02, redesigned in G02c by owner decision 2026-12-19; UX §6.1-6.4, architecture §3.16):
 * glyph badges next to what the player can act on, and toasts. There is no hint bar: no list
 * of button bindings anywhere, only glyphs on the focused thing and on buttons with a direct
 * shortcut. (The one exception is the Controls help page, which the player opens on purpose:
 * widgets/help.h, libscreens page `help`.) Module `hud` runs after every module that decides what
 * is focused or bound this tick and just before `overlay` publishes the draw list.
 *
 * GLYPHS. Every glyph is a binding input, mapped to the physical button the pad must press
 * (bindings::physical_input, so remaps and the confirm/cancel swap show the right button), drawn
 * from the embedded G01 atlas (overlay/glyphs.h) in the family of overlay.glyph_set (auto = the
 * pad used last) and the style of overlay.glyph_style (mono, tinted; or coloured). The atlas is
 * uploaded at ceil(output_scale x size), 1..3, so glyphs stay sharp. Every glyph gets a 1 px dark
 * rim (overlay.badge_rim_color), drawn as eight offset copies tinted with the rim colour.
 * overlay.large_badges doubles every badge.
 *
 * SCREENS WITH A GRAPH (overlay.badges). For each resolved node of the top frame
 * (focus::live_view) that is not disabled: its glyph.always action as a green badge (buttons
 * with their own shortcut: Y Review, X Barter, B Done, ...), and on the focused node (or list
 * item) its glyph.focus action as an amber badge, plus X / Y badges beside it for secondary /
 * tertiary activations that no node on the screen wears as an always badge. Anchors place the
 * badge against the node's click rect (focus::badge_rect); ends: the arrow pair at both ends;
 * between: one RS badge between a list's two scroll controls.
 *
 * WORDS (owner request 2026-12-21, overlay.badge_labels): when the screen names what the focused
 * node's buttons do (activation labels, followed through `if` for the focused target, and
 * hold_wheel.label; focus::badge_label), its focus badges (A, X / Y, and the held A that opens
 * the item wheel, with the hold arc) are drawn instead as a small legend, one "[glyph] word" per
 * row, outside the node on its right (its left when the screen edge is closer), so it covers no
 * neighbouring list row. Words use the overlay's own font (overlay/ttf.h) at
 * overlay.badge_label_px, sharp at the window's resolution. The shortcut the focused button
 * itself wears (B on Done, Menu on Offer, X on Take All) joins its legend with its own word, or
 * the button's when it has none (it does what the button does; a wordless A takes the shortcut's
 * word); other nodes' always badges stay where they are.
 * State JSON focus_labels: "a Wear, x Wear, y Item 2, a(hold) Actions".
 *
 * A badge whose action comes from a
 * hold-type slot gets the hold arc. While the item wheel is open on such a screen, none of these
 * badges are drawn (the wheel draws its own).
 *
 * FALLBACK SCREENS (F01 ladder): the A badge (amber) at the top-left corner of the focused
 * control or cell.
 *
 * WORLD: with a combat destination shown (world/dest), "[A] Walk <n> AP" below that hex instead.
 * Otherwise beside the focused thing's name label (world/focus), "[A] <verb>": the A glyph and the
 * host's verb for the thing ("Use", "Talk"), for the automatic focus, stepping, LB browse and
 * LT look-around alike. Nothing else in the world. Not while a wheel is open.
 *
 * WHEELS (widgets/wheel): the wheel itself draws its centre glyph and the highlighted wedge's
 * glyph through glyph_for() / glyph_for_action() / draw_glyph().
 *
 * TOASTS (UX §6.3). toast() emits the "toast" event and shows one line for overlay.toast_ms,
 * centred over the world view (never over the interface bar), or near the bottom of a UI
 * screen, at a size that follows the screen height (1x at 480, 2x at 720, 3x at 1080; +1 with
 * large badges). A newer toast replaces the shown one. A pad disconnect toasts "Controller
 * disconnected". A joystick SDL can't map (device::unmapped_count rises) toasts "Controller not
 * recognised: add it to gamecontrollerdb.txt" once a ui or world context is up and the overlay
 * is not suppressed, so a pad found at init is announced at the main menu. Host notices toast
 * too: when query_int("notice.seq") rises past the value first seen, the hud toasts
 * query_text("notice.text"), the text of a modal box the host skipped for the pad (the
 * character editor's skill refusal reason); overlay.host_notices turns this off, and a host that
 * does not answer notice.seq has no notices. Toasts show in every input mode; everything else
 * follows the input mode: in mouse mode it fades out over overlay.mouse_fade_ms, and nothing
 * shows before the pad is used.
 *
 * Text is the game's interface font (host rasterize_text, cached per text, colour and palette
 * generation), else the built-in 6x10 font.
 *
 * State JSON `hud`: badges (count), world_badge ("a Use" or ""), focus_labels, fallback_badge,
 * toast, notice_seq (-1 = the host never answered), drawn_cmds.
 */
#ifndef FGP_OVERLAY_HUD_H
#define FGP_OVERLAY_HUD_H

#include "core/ctx_internal.h"

#include <string>

namespace fgp {
namespace overlay {
namespace hud {

/** Show a toast and, with `emit`, send {"event":"toast","text":...} (callers with a richer
 *  event of their own pass false). Works from modules before the hud in the same poll; without
 *  the hud module only the event is sent. */
void toast(Ctx &ctx, const std::string &text, bool emit = true);

/** The world badge of the last tick as text ("a Use": glyph id, verb), "" when none. */
std::string world_badge(Ctx &ctx);

/** Badges drawn in the last tick, and draw commands the hud emitted in the last tick. Items:
 *  the world badge (1) plus the toast (1). The choosing-things audit adds these to the world
 *  focus' own (its name label). */
int badge_count(Ctx &ctx);
int drawn_cmds(Ctx &ctx);
int drawn_items(Ctx &ctx);

/** Glyph id (atlas) the pad must press for logical input `input` ("a", "dpad_up", ...), after
 *  remapping; "" when there is no art. For other modules that draw a glyph (the wheel centre). */
std::string glyph_for(Ctx &ctx, const char *input);

/** Glyph id for the input bound to `action` in the active context chain ("radial.pick"),
 *  "" when nothing binds it or there is no art. */
std::string glyph_for_action(Ctx &ctx, const char *action);

/** Size (logical px, large badges applied) of an atlas glyph in the current family and style. */
bool glyph_size(Ctx &ctx, const std::string &glyph_id, int *w, int *h);

/** Draw one glyph with its rim at (x, y) (logical, top-left), in the current family and style,
 *  scaled by overlay.large_badges. `focus` picks the amber tint. Returns the drawn width, 0 when
 *  there is no such glyph. The wheel uses it. */
int draw_glyph(Ctx &ctx, const std::string &glyph_id, int x, int y, bool focus);

} // namespace hud
} // namespace overlay
} // namespace fgp

extern const fgp::Module fgp_module_hud;

#endif
