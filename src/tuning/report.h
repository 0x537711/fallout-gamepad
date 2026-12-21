/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * Session measurement report (architecture §3.15, UX §8.1-§8.2). Task T01.
 *
 * Module `report` (late in the pipeline) keeps the session split into value sets: a new set
 * starts whenever the effective tunable values change (a Tuning-page edit, a preset, a hot
 * reload of the tuning file), so every measurement sits next to the values that were active
 * when it was taken. Measurements come from the library's own events (emit_event feeds
 * on_event) plus what the module samples per tick:
 *
 *   focus.moves, nav.bumps (per screen/node/dir), fallback_ladder (per signature and rung),
 *   contexts (changes, seconds per context), input_mode (pad/mouse switches, seconds each),
 *   soft_locks (recovery chord, release-all by reason), toasts
 *
 * Later tasks add their own metrics with add() (Z04 integrates the full UX §8.1 list).
 *
 * At fgp_destroy (and on demand: the Tuning page's "Write report", the harness `report`
 * command) it writes <user_dir>/reports/<YYYYmmdd-HHMMSS>.json and a short .md summary next to
 * it. Hosts whose write_file does not create directories get the flat fallback
 * <user_dir>/fallout-gamepad-report-<stamp>.json/.md. Wall time is read here only to name the
 * file and stamp it; nothing the library does depends on it.
 *
 * The report holds measurements and values only. No verdicts (UX §8.2).
 */
#ifndef FGP_TUNING_REPORT_H
#define FGP_TUNING_REPORT_H

#include "core/ctx_internal.h"

#include <string>

namespace fgp {
namespace report {

/** One library event (JSON text, as sent to the event sink). */
void on_event(Ctx &ctx, const char *event_json);

/** Add `v` to metric `metric` of measurement group `group` in the current value set. */
void add(Ctx &ctx, const char *group, const char *metric, double v);

/** Write the report now. *json_path gets the path written (relative to user_dir). false with
 *  *err when there is no user_dir or the host cannot write. */
bool write(Ctx &ctx, const char *reason, std::string *json_path, std::string *err);

/** The report JSON as it would be written now (tests, state dumps). */
std::string json_text(Ctx &ctx, const char *reason);

/** Number of value sets so far. */
int value_sets(Ctx &ctx);

/** Override the wall-clock stamp ("20261219-120000") for tests; "" = read the clock. */
void set_stamp_for_tests(Ctx &ctx, const char *stamp);

} // namespace report
} // namespace fgp

extern const fgp::Module fgp_module_report;

#endif
