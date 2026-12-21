/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * Layered data model (architecture §3.17). Each layer overrides the previous one:
 *
 *   Embedded      every top-level data/<name>.json compiled in (not with FGP_IF_NO_EMBEDDED_DATA)
 *   Profile       embedded data/profiles/<fgp_init.profile>.json, if present
 *   Mod           each fgp_load_data() document, in call order
 *   UserSettings  <user_dir>/fallout-gamepad.json (bindings and settings diffs)
 *   UserTuning    <user_dir>/fallout-gamepad-tuning.json (tunable diffs; hot-reloaded: polled
 *                 through host->file_mtime once a second)
 *
 * The config module only owns the parsed documents; each consumer (tunables, bindings,
 * contexts, ...) reads its own sections from docs() in order and merges them its own way.
 * Consumers notice changes by comparing generation().
 */
#ifndef FGP_CONFIG_CONFIG_H
#define FGP_CONFIG_CONFIG_H

#include "core/ctx_internal.h"

#include <string>
#include <vector>

struct cJSON;

namespace fgp {
namespace config {

enum class Layer { Embedded, Profile, Mod, UserSettings, UserTuning };

const char *layer_name(Layer l);

struct Doc {
    Layer layer;
    std::string origin; /* file name or fgp_load_data origin; used in every diagnostic */
    cJSON *root;        /* always a JSON object */
};

extern const char kUserSettingsFile[]; /* "fallout-gamepad.json" */
extern const char kUserTuningFile[];   /* "fallout-gamepad-tuning.json" */

/** All documents, lowest precedence first. Empty when the config module is not running. The
 *  vector and the cJSON trees stay valid until the next change (generation() differs). */
const std::vector<Doc> &docs(Ctx &ctx);

/** Changes whenever the document set changes (load, hot reload). Never 0 once initialised. */
uint32_t generation(Ctx &ctx);

/** Read a host file (relative paths are relative to fgp_init.user_dir). false when there is no
 *  user_dir, no read_file callback, or the file is missing. */
bool read_user_file(Ctx &ctx, const char *path, std::string *out);

/** Write a host file (relative to fgp_init.user_dir). false when there is no user_dir, no
 *  write_file callback, or the host failed. */
bool write_user_file(Ctx &ctx, const char *path, const std::string &text);

/** The user settings document (kUserSettingsFile) as loaded, or nullptr. */
const cJSON *user_settings(Ctx &ctx);

/** Replace the user settings layer with `root` (ownership taken; nullptr removes the layer),
 *  as if the file had been re-read. With `write`, the document is also written to
 *  kUserSettingsFile. false when the write failed (the in-memory layer is replaced anyway). */
bool set_user_settings(Ctx &ctx, cJSON *root, bool write);

/** Parse a document and require a top-level object. On failure returns nullptr and sets *err
 *  to a located message (origin, line:col, JSON path). */
cJSON *parse_object(const char *text, size_t len, const char *origin, std::string *err);

} // namespace config
} // namespace fgp

#endif
