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
 * Font (overlay.describe_font): "sans" (default) or "mono" draw the overlay's own font
 * (overlay/ttf.h: Go Regular / Go Mono) rasterised at the window's real resolution and drawn 1:1
 * in FGP_SPACE_OUTPUT, so the text stays sharp however the game is scaled. Its size is
 * overlay.describe_text_px at a 1080-line window, scaled with the window height (output_h), at
 * least kMinEm px; every other crisp measure is in ems of that size: line pitch
 * overlay.describe_line_spacing, text width overlay.describe_width_em, padding kPadEm, the
 * separator gaps kTitleGapEm. "game" is the original look: the game font (host rasterize_text,
 * font 0) at 1 logical px per font px in FGP_SPACE_LOGICAL (scaled with the game), else the
 * built-in 6x10 font, with the logical-px measures below. Both styles use the same colours: the
 * title (first line) and separator in overlay.describe_title_color, the rest in
 * overlay.describe_text_color, on overlay.describe_back_color with a overlay.describe_rim_color
 * border. If the embedded font cannot be parsed the crisp styles fall back to "game".
 *
 * Layout (game style in logical px; crisp styles in output px with the logical rects mapped
 * through the output viewport and scale): the box sits beside the matched window, top-aligned
 * with it, on the side overlay.describe_side asks for (left by default),
 * overlay.describe_gap_px logical px away, and is overlay.describe_width_px wide (crisp: the
 * em width plus padding), narrower if the screen edge is closer. With less than kMinW px (crisp:
 * kMinWEm ems plus padding) on that side it goes to the other side; with less on both (game
 * style at 640x480: 62 px each side), it stays on the preferred side at that minimum width, kept
 * on screen, and overlaps the window edge (placement "left_over" / "right_over"). Text is
 * word-wrapped to the inner width (a word wider than a line is broken between characters). The
 * box stays above the interface bar and the screen bottom: it moves up first, then drops lines
 * that do not fit (the last kept line ends in "...").
 *
 * Shows with the pad, like the badges: nothing before the pad was used, a fade over
 * overlay.mouse_fade_ms in mouse mode. overlay.describe off hides it.
 *
 * State JSON `describe`: shown, text (the host's answer), arg, placement, box {x,y,w,h} (in
 * `space`), lines (wrapped line count), cut, style (sans / mono / game, after the fallback),
 * space (logical / output), text_px (crisp em size in output px, 0 for game), line_px (crisp
 * line pitch).
 */
#ifndef FGP_OVERLAY_DESCRIBE_H
#define FGP_OVERLAY_DESCRIBE_H

#include "core/ctx_internal.h"

extern const fgp::Module fgp_module_describe;

#endif
