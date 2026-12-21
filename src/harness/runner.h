/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * Harness runner (architecture §6.3-6.4): module `harness`, last in the pipeline, so every
 * predicate sees the fully processed tick and scheduled pad input takes effect on the next poll.
 *
 * Lifecycle
 *   init    reads and parses fgp_init.script_path (host->read_file). Nothing happens without it.
 *   start   (first tick) a parse error or an unknown condition name ends the script with exit 2;
 *           otherwise the script device starts (real devices are gated out) and the script runs.
 *   tick    executes commands until one blocks (wait_until, wait, step, pad input, host).
 *   safe_point  performs a queued `host` action.
 *   end     writes <dump_dir>/result.json (data/schema/result.schema.json), stops the script
 *           device and, with FGP_IF_HARNESS_EXIT, calls host->request_exit(code).
 *
 * Exit codes: 0 pass, 1 expectation failures, 2 script error (syntax, unknown name, refused
 * preset, wrong profile), 3 timeout or watchdog (whole-script `timeout`, a `wait_until` bound,
 * pad input or a host action that never completes, or the context destroyed mid-script).
 *
 * Synchronisation is on the fgp_tick clock and on poll counts only: the runner never reads a
 * clock, so a script replays identically against the same host.
 */
#ifndef FGP_HARNESS_RUNNER_H
#define FGP_HARNESS_RUNNER_H

#include "core/ctx_internal.h"

namespace fgp {
namespace harness {

/** A script was given and has not finished. */
bool running(Ctx &ctx);

/** The script's exit code once it finished, else -1. */
int exit_code(Ctx &ctx);

/** "idle", "running", "pass", "fail", "error", "timeout" or "aborted". */
const char *status(Ctx &ctx);

} // namespace harness
} // namespace fgp

#endif
