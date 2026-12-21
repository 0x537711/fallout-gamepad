/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* The state JSON tree behind fgp_debug_state_json (architecture §6.3). The harness evaluates its
 * predicates against the same tree, so `expect` sees exactly what a `dump` writes. */
#ifndef FGP_CORE_STATE_JSON_H
#define FGP_CORE_STATE_JSON_H

#include "core/ctx_internal.h"

struct cJSON;

namespace fgp {

/** Build the state JSON: core fields, host state, named conditions, the log tail and one
 *  section per module under "modules". nullptr when out of memory. cJSON_Delete it. */
cJSON *state_json_tree(Ctx &ctx);

/** Print a cJSON tree into a malloc'd string (released with fgp_free / free); nullptr on OOM. */
char *print_json_malloc(const cJSON *tree, bool pretty);

} // namespace fgp

#endif
