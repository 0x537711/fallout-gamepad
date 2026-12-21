/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * The focus_graph module: compiles the active profile's screens at the first tick and again
 * whenever the config document set changes (fgp_load_data, user files). Sources:
 *   - embedded data/screens/<profile>/<screen>.json (every profile, for "extends")
 *   - a "screens" object in any config document (mod and user layers): screen id -> merge patch
 *     over that screen of the active profile (a new id adds a screen)
 * Screens with errors are dropped and their diagnostics logged; the rest stay usable.
 */
#ifndef FGP_FOCUS_MODULE_H
#define FGP_FOCUS_MODULE_H

#include "core/ctx_internal.h"
#include "focus/graph.h"

#include <vector>

namespace fgp {
namespace focus {

/** Compiled screens of the active profile; nullptr before the first tick or without the
 *  module. The pointer stays valid until the next fgp_tick (a reload may replace the set). */
const GraphSet *graphs(Ctx &ctx);

/** Diagnostics of the last compilation. */
const std::vector<Diag> &graph_diagnostics(Ctx &ctx);

/** Bumped on every recompilation (0 = never compiled). */
uint32_t graph_generation(Ctx &ctx);

/**
 * Leave a screen's graph out (enabled = false) or put it back. The set is recompiled at the
 * module's next tick (like a config reload: the current set stays valid until then); the state
 * JSON lists the left-out ids under modules.focus_graph.disabled. With its graph out, the screen
 * runs the fallback ladder (architecture §3.6) like an unmapped one. Lasts until the context is
 * destroyed or the screen is enabled again. False when disabling an id that is not compiled, or
 * enabling one that is not disabled. Harness only (`graph off|on`).
 */
bool set_screen_enabled(Ctx &ctx, const std::string &id, bool enabled);

/** The screen ids set_screen_enabled has left out. */
std::vector<std::string> disabled_screens(Ctx &ctx);

} // namespace focus
} // namespace fgp

#endif
