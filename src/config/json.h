/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * Thin cJSON wrapper: parsing with located errors and JSON-path rendering for diagnostics.
 *
 * Every data diagnostic names the origin (file name or fgp_load_data origin) and a JSON path,
 * e.g.   fallout-gamepad-tuning.json: $.tunables["pick.engage"]: expected a number, got string
 * Syntax errors add line and column:
 *        mod.json:3:17: $.tunables["walk.run_on"]: JSON syntax error
 */
#ifndef FGP_CONFIG_JSON_H
#define FGP_CONFIG_JSON_H

#include <cstddef>
#include <string>

struct cJSON;

namespace fgp {
namespace json {

/** Parse one complete document (trailing whitespace allowed, nothing else). Returns nullptr on
 *  failure and sets *err (if given) to "<origin>:<line>:<col>: <path>: <reason>". The caller
 *  owns the result (cJSON_Delete). */
cJSON *parse(const char *text, size_t len, const char *origin, std::string *err);

/** "$.a" / "$[\"a.b\"]" style child paths. `base` is a path such as "$". */
std::string member(const std::string &base, const char *key);
std::string index(const std::string &base, int i);

/** JSON type of a value, for messages ("number", "string", "object", ...). */
const char *type_name(const cJSON *v);

/** "<origin>: <path>: <printf message>" */
std::string where(const char *origin, const std::string &path, const char *fmt, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 3, 4)))
#endif
    ;

/** Path of the innermost value being parsed at byte `off` of `text` (best effort, for syntax
 *  errors), and its 1-based line and column. Exposed for tests. */
std::string path_at(const char *text, size_t len, size_t off, int *line, int *col);

} // namespace json
} // namespace fgp

#endif
