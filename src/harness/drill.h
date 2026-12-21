/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * `drill choose SCENE ...`: the choose drill (architecture §6.7, UX §8.4 layer 2, task R03).
 * An owner tool for comparing ways of choosing things (automatic focus, D-pad stepping, hold-LB
 * browse) and sets of tunable values. The drill only records; it never judges.
 *
 * Module `drill`, before `overlay` so its drawing is published in the same tick. Per trial:
 *
 *   1. one random candidate (`interactable`, `targets` in combat; never the previous trial's
 *      target when there is another) gets a flashing arrow above its sprite (the arrow stays on
 *      the thing; nothing moves with a stick). A header line names scene, trial and value set;
 *   2. the player focuses it by any means and presses A. A is intercepted: act.cc issues no
 *      INTERACT and the host is told `intercept_actions(1)`, so nothing happens in the game;
 *      Every trial starts from the automatic focus: a chosen focus is dropped (as B does) when
 *      the previous trial ends, during the gap.
 *   3. A on the arrow's thing ends the trial and records a row; A on anything else (or on
 *      nothing) counts as a wrong A and the trial goes on. A while LB browses does nothing in
 *      the game and is not counted. After kGapUs the next trial starts.
 *
 * Row: set, block, trial, target (name, handle, hex distance), method (the focus source when A
 * went down: auto, step, browse, wheel), ms from the arrow appearing to that A, inputs (button
 * presses other than A), browses (LB browse holds), highlight changes (the outlined thing
 * changed), wrong A (and what they hit), retargets (the thing vanished, a new one was drawn),
 * and whether the focus was already on the target when the arrow appeared. Time stops while a
 * screen is open or off the map.
 *
 * Value sets (`values=A,B`): each is a preset name, `default` (all session overrides dropped),
 * `current` (the values as they were at the start) or `key=val;key=val`. Sets run one block of
 * `block` trials at a time, in order, until each has `trials` trials (default block = trials:
 * A fully, then B; block=1 alternates). The values in force before the drill are restored at the
 * end (or on abort).
 *
 * Summaries: per (set, method) and per set: n, median/mean/min/max ms, median inputs and
 * highlight changes, wrong A. `compare` lines the sets up per method side by side.
 *
 * Report `<report>.json` (format "fgp-drill-choose") and `<report>.md` in the dump dir (default
 * drill-choose-<scene>). Also adds drill.choose_* metrics to the session report.
 */
#ifndef FGP_HARNESS_DRILL_H
#define FGP_HARNESS_DRILL_H

#include "core/ctx_internal.h"
#include "harness/script.h"

#include <cstdint>
#include <string>

namespace fgp {
namespace harness {
namespace drill {

constexpr uint64_t kGapUs = 700000;           /* between a trial and the next arrow */
constexpr uint64_t kFlashHalfUs = 250000;     /* the arrow is on for this long, then off */
constexpr uint64_t kNoCandidateUs = 20000000; /* no candidate this long: the drill fails */

/** Start the drill (intercept on, first value set applied). false with *err when it cannot. */
bool start(Ctx &ctx, const DrillArgs &args, std::string *err);
bool running(Ctx &ctx);
/** All trials done, or aborted/failed (the report is final). */
bool finished(Ctx &ctx);
/** Abort now: intercept off, values restored. */
void stop(Ctx &ctx);
/** The thing the arrow marks now (FGP_HANDLE_NONE between trials) and the trials recorded. */
fgp_handle current_target(Ctx &ctx);
int trials_done(Ctx &ctx);
/** Why the drill failed ("" when it did not). */
std::string failure(Ctx &ctx);

std::string report_name(Ctx &ctx);
char *report_json(Ctx &ctx); /* malloc'd; free with std::free */
std::string report_md(Ctx &ctx);
std::string summary_line(Ctx &ctx);

} // namespace drill
} // namespace harness
} // namespace fgp

extern const fgp::Module fgp_module_drill;

#endif
