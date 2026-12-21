/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * Library-drawn screens (architecture §3.14, §3.15; UX §4.22, §7, §8.2): Controller settings
 * (minimal MVP page) and the Tuning page. Task T01.
 *
 * They are ordinary focus graphs driven by the focus runtime, checked by the validator and
 * walked by walk_graph, exactly like engine screens. What makes them "library" screens:
 *
 *   Elements   each open page is a virtual modal window (tag "fgp.<page>", ids from
 *              kWindowBase) whose elements are its rows; enumerate_ui() puts them on top of
 *              the engine's windows. Pages under the top one are reported hidden, so the
 *              runtime keeps their frame and restores focus when the top page closes. An
 *              element reports FGP_EL_HOVERED while the engine cursor is inside it (what GNW
 *              does for its buttons), so the walker's landing check applies unchanged.
 *   Graphs     generated from a page model (for the Tuning page: from the tunables registry)
 *              and handed to the focus-graph compiler with the data screens (add_sources), so
 *              a mod that declares tunables gets them on the page. Screen ids lib_<page>.
 *   Actions    nodes activate with "lib:<verb>" (focus/graph.h ActKind::Lib), run here
 *              synchronously; nothing reaches the engine. Verbs:
 *                open:<page>  back  close  adj:<node>:<+-n>  act:<node>  def:<node>
 *                reset:<section>  save  report  ab  clear
 *              An adjust that cannot change the value (at a limit) returns false, and the
 *              runtime answers it with a declared-edge bump (nudge + nav.bump).
 *   Context    while a page is open the context variable "libscreen" is 1; data/contexts.json
 *              maps it to the `libscreen` context (parent `ui`, so every UX §2.6 menu binding
 *              applies).
 *   Drawing    after the focus module: the panel, then the focus frame again on top of it.
 *              Built-in 6x10 font (the game font via rasterize_text is a later overlay task).
 *
 * Entry points:
 *   in game    Options, Y (binding "libscreen.open:controller" in the `options` context;
 *              the S-xx options graph may use the tertiary activation lib:open:controller
 *              instead), then "Tuning..." on Controller settings.
 *   harness    `open_screen controller|tuning` (harness/script.h).
 *
 * Tuning page (§3.15): one section (region) per tunable group, plus "presets" first. Rows
 * are adjusters (left/right one step, LT/RT ten steps; A flips a bool or cycles an enum; X
 * restores the default); the step is derived from the range (1-2-5 series, about 40 steps).
 * The header row (left/right) and LB/RB change group. Each group's button row: Reset group,
 * Save to file (the user tuning file; hot reload reads it back), Write report, Close. The
 * presets section: Compare A, Compare B (choose a preset; A applies it), Switch A/B, Drop
 * session changes. Changes apply live as session overrides.
 *
 * Controller settings (minimal, UX §4.22): glyph family and style, button badges, large badges
 * (G02), hold time, rumble strength, button layout (binding preset), swap
 * confirm/cancel, Tuning..., Done (it wears B). Its values apply live and are saved when the page
 * closes: its own tunables into the user tuning file, layout and swap into the user settings file.
 */
#ifndef FGP_WIDGETS_LIBSCREENS_H
#define FGP_WIDGETS_LIBSCREENS_H

#include "core/ctx_internal.h"
#include "focus/graph.h"
#include "focus/ui.h"

#include <cstdint>
#include <string>
#include <vector>

namespace fgp {
namespace libscreens {

constexpr int32_t kWindowBase = 0x46470100; /* "FG" + page index; engine windows are small */

/** Page ids, in no particular order. */
const std::vector<std::string> &page_ids();

/** Screen documents of every library page for `profile`, added to `src` (the focus-graph
 *  compiler and fgp-validate call this). Needs the tunables registry of `ctx`. */
void add_sources(Ctx &ctx, focus::SourceSet &src, const std::string &profile);

/** The screen document of one page as JSON text ("" for an unknown page). */
std::string screen_json(Ctx &ctx, const std::string &page);

/** Prepend the open pages' windows (top-most first) to `ui`. No-op when nothing is open. */
void add_windows(Ctx &ctx, focus::UiState *ui);

/** True when at least one page is open. */
bool any_open(Ctx &ctx);

/** The top page id, or "" when none is open. */
std::string top_page(Ctx &ctx);

/** Open a page on top ("controller", "tuning"). false for an unknown page. */
bool open(Ctx &ctx, const char *page);

/** Close every page (no saving). */
void close_all(Ctx &ctx);

/** Run a lib: verb on the top page. false when it changed nothing (adjust at a limit) or
 *  was not understood (logged). */
bool run(Ctx &ctx, const std::string &verb);

/** Value of a "lib:<node>" value query on the top page (adjusters: position in steps from
 *  the low end, or the option index). false when unknown. */
bool query_value(Ctx &ctx, const char *name, int32_t *out);

} // namespace libscreens
} // namespace fgp

extern const fgp::Module fgp_module_libscreens;

#endif
