/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * Item description box (owner request 2026-12-21). While the pad browses a screen whose focused
 * node has `describe` (data/screens: the inventory's list, Armor, Item 1, Item 2), a text box
 * beside the screen's window shows what the host says about the focused thing: host query_text
 * <describe> with the element code (list items: their slot's code; single nodes: the code their
 * bind selects) or the row (region lists). The host answers with lines separated by '\n'; the
 * first is the title, drawn above a separator, the rest are paragraphs. No answer (an empty slot,
 * a node without `describe`, another screen on top) = no box.
 *
 * Layout, in logical px: the box sits beside the matched window, top-aligned with it, on the side
 * overlay.describe_side asks for (left by default), overlay.describe_gap_px away, and is
 * overlay.describe_width_px wide, narrower if the screen edge is closer. With less than kMinW px
 * on that side it goes to the other side; with less on both (640x480: 62 px each side), it
 * stays on the preferred side at kMinW px, kept on screen, and overlaps the window edge
 * (placement "left_over" / "right_over"). Text is
 * word-wrapped to the inner width (a word wider than a line is broken between characters) and
 * drawn in the game font (host rasterize_text, font 0) at 1 logical px per font px, else in the
 * built-in 6x10 font. The box stays above the interface bar and the screen bottom: it moves up
 * first, then drops lines that do not fit (the last kept line ends in "...").
 *
 * Shows with the pad, like the badges: nothing before the pad was used, a fade over
 * overlay.mouse_fade_ms in mouse mode. overlay.describe off hides it.
 *
 * State JSON `describe`: shown, text (the host's answer), arg, placement, box {x,y,w,h},
 * lines (wrapped line count).
 */
#ifndef FGP_OVERLAY_DESCRIBE_H
#define FGP_OVERLAY_DESCRIBE_H

#include "core/ctx_internal.h"

extern const fgp::Module fgp_module_describe;

#endif
