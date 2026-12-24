/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * Tunables registry (architecture §3.15). Every feel value is declared in data
 * (`tunable_defs` arrays, normally data/tunables.json) with type, default, range, unit, group
 * and UX reference. Code reads values only through this registry, never from constants.
 *
 * Effective value of a key, lowest precedence first:
 *   default -> `tunables` diffs of each config layer (embedded, profile, mod, user settings,
 *   user tuning file) -> session override (fgp_tunable_set, presets).
 * The result is clamped to the range (bounds may name an earlier tunable, e.g. pick.rearm <=
 * pick.engage); every clamp is logged once per requested value.
 *
 * When the hot-reloaded tuning file changes a key, a session override of that key is dropped,
 * so the most recent edit wins.
 *
 * Values travel as double: int is rounded, bool is 0/1, enum is the index into `values`,
 * color is 0xRRGGBBAA.
 *
 * Usage from a module: cache an index once (find), then read value(ctx, idx) when needed;
 * compare generation() to notice changes.
 */
#ifndef FGP_TUNING_TUNABLES_H
#define FGP_TUNING_TUNABLES_H

#include "core/ctx_internal.h"

#include <string>
#include <vector>

namespace fgp {
namespace tunables {

enum class Type { Float, Int, Bool, Enum, Color };

const char *type_name(Type t);

struct Def {
    std::string key;
    Type type;
    double def;
    double lo, hi;      /* static bounds (also used when a ref is unresolved) */
    std::string lo_ref; /* bound taken from another tunable's current value; empty = none */
    std::string hi_ref;
    std::string unit, group, ux, doc, origin;
    std::vector<std::string> aliases;
    std::vector<std::string> values; /* enum value names */
};

/** Index of a key (or alias), or -1. Indices stay valid until the definitions change, which
 *  only happens when data declaring tunables is loaded; re-find when generation() moves if you
 *  load such data at run time. */
int find(Ctx &ctx, const char *key);

/** Number of declared tunables (declaration order). */
int count(Ctx &ctx);

/** Definition of index i (0 <= i < count), or nullptr. */
const Def *def(Ctx &ctx, int i);

/** Current effective value of index i; 0 for an invalid index. */
double value(Ctx &ctx, int i);

/** Current value of a key, or `fallback` (logged once per call site's key) if unknown. */
double get(Ctx &ctx, const char *key, double fallback);

/** Changes whenever any effective value or definition changes. */
uint32_t generation(Ctx &ctx);

/** Name of the last applied preset ("" if none). */
const char *active_preset(Ctx &ctx);

/* ---- editing (Tuning page, Controller settings; task T01) ---- */

/** Bounds of index i right now: the static range with range references resolved, the way
 *  values are clamped. false for an invalid index. */
bool bounds(Ctx &ctx, int i, double *lo, double *hi);

/** Session override of index i (as fgp_tunable_set); the value is clamped. FGP_OK or an
 *  error code. */
int set(Ctx &ctx, int i, double v);

/** Where the effective value of i comes from: "session", a config origin, or "default". */
std::string source(Ctx &ctx, int i);

/** Value of i from the layers below the user tuning file (defaults, profile, mod, user
 *  settings): what the user tuning file is a diff against. */
double base_value(Ctx &ctx, int i);

/** Drop every session override (presets included) and forget the active preset. */
void clear_overrides(Ctx &ctx);

/** Apply a preset (same as fgp_preset_apply). */
int apply_preset(Ctx &ctx, const char *name);

/** Preset names known now: <user_dir>/presets is not listable, so the embedded
 *  data/presets/<name>.json files, sorted. */
std::vector<std::string> preset_names();

/** Display / file text of a value: "4", "0.35", "true", "hold", "#FFB000FF". */
std::string format(const Def &d, double v);

/** Write the user tuning file (config::kUserTuningFile): every key of `only` (all keys when
 *  null) whose effective value differs from base_value() is written, the others are removed
 *  from the file; keys outside `only` and other members of an existing file are kept. The
 *  hot reload then reads it back (the written keys' session overrides are dropped, the values
 *  stay). false with *err when the host cannot write; `why`, when given, says which return
 *  point failed (None on success).
 *  `if_changed` (F5): when no key of `only` would change in the file (same value, or absent
 *  and at base_value()), skip the write and return true; *skipped, when given, says so. A
 *  missing or unparsable file counts as holding no keys, so with nothing to write it is not
 *  touched and no error is reported. Without `if_changed` the file is always written. */
// Why save_user_file() failed, for callers that pick a player-facing message (T1.2).
enum class SaveFail { None, NoModule, Unparsable, OutOfMemory, Write };
bool save_user_file(Ctx &ctx, const std::vector<int> *only, std::string *err,
                    SaveFail *why = nullptr, bool if_changed = false, bool *skipped = nullptr);

} // namespace tunables
} // namespace fgp

#endif
