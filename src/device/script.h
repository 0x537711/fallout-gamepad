/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * Script device (architecture 6.2): a backend, below the device layer, that the harness runner
 * feeds with timelines. It produces an fgp_device_state, so everything above it is the real
 * pipeline, and it needs no window focus and no SDL background hint.
 *
 * While active it gates out real devices: each tick the device module clears every real slot and
 * writes the script's state into slot 0. (FGP_IF_DISABLE_REAL_DEVICES additionally makes
 * fgp_feed_device ignore real input at the source.)
 *
 * Timelines are in microseconds on the fgp_tick clock. An entry starts `delay_us` after the next
 * poll (0 = the next poll) and lasts `hold_us`. An entry is always applied for at least one poll,
 * so a duration of 0 is a one-poll tap. Overlapping entries: buttons OR, triggers take the larger
 * value, sticks take the most recently started entry.
 *
 * begin()/end() are script boundaries: both run the reset hooks (ResetReason::ScriptBoundary).
 */
#ifndef FGP_DEVICE_SCRIPT_H
#define FGP_DEVICE_SCRIPT_H

#include "core/ctx_internal.h"

#include <cstdint>

namespace fgp {
namespace device {

enum class ScriptKind : uint8_t { Button, Stick, Trigger };

struct ScriptEntry {
    ScriptKind kind;
    uint8_t which; /* fgp_button, or 0 = left / 1 = right for sticks and triggers */
    bool observed; /* applied for at least one poll */
    bool anchored; /* start/end are absolute (else relative to the first poll that sees it) */
    float x, y;    /* stick deflection; x is the trigger value */
    uint64_t start_us, end_us;
};

constexpr int kScriptMaxEntries = 64;

struct ScriptState {
    bool active = false;
    int32_t family = FGP_FAMILY_XBOX;
    ScriptEntry entries[kScriptMaxEntries];
    int count = 0;
    fgp_device_state out{}; /* the state produced by the last step() */
    uint32_t polls = 0;     /* polls produced since begin() */
};

/** Evaluate the timelines at `now_us`, retire finished entries, fill st.out. */
void script_step(ScriptState &st, uint64_t now_us);

namespace script {

bool active(Ctx &ctx);

/** Start a script: real devices are gated out, release-all runs. `family` is an fgp_family. */
void begin(Ctx &ctx, int32_t family = FGP_FAMILY_XBOX);

/** End the script: the script pad disconnects (release-all) and real devices count again. */
void end(Ctx &ctx);

/** Drop all pending timeline entries without ending the script. */
void clear(Ctx &ctx);

/** Entries still pending (not yet finished). */
int pending(Ctx &ctx);

/* Timeline feeders. Each returns false (and schedules nothing) when no script is active, the
 * arguments are invalid, or the queue is full. */
bool press(Ctx &ctx, fgp_button b, uint64_t delay_us = 0); /* one-poll tap */
bool hold(Ctx &ctx, fgp_button b, uint64_t hold_us, uint64_t delay_us = 0);
bool stick(Ctx &ctx, int which, float x, float y, uint64_t hold_us, uint64_t delay_us = 0);
bool trigger(Ctx &ctx, int which, float value, uint64_t hold_us, uint64_t delay_us = 0);

} // namespace script
} // namespace device
} // namespace fgp

#endif
