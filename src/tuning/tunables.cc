/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Tunables module: registry, layering, clamping, presets, fgp_tunable_* (see tunables.h). */

#include "tuning/tunables.h"

#include "config/config.h"
#include "config/embedded.h"
#include "config/json.h"

#include "cJSON.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <new>

extern const fgp::Module fgp_module_tunables;

namespace fgp {
namespace tunables {

namespace {

constexpr double kInf = std::numeric_limits<double>::infinity();
constexpr double kColorMax = 4294967295.0;
constexpr int kNameMax = 63;

struct Entry {
    Def d;
    int lo_idx = -1, hi_idx = -1;
    double layered = 0;
    double base = 0; /* layered value without the user tuning file */
    std::string source = "default";
    bool has_override = false;
    double override_v = 0;
    double value = 0;
    /* last value seen in the user tuning file, to drop overrides when the file changes it */
    bool has_user = false;
    double user_v = 0;
    /* clamp logging: log once per requested value */
    bool clamp_logged = false;
    double clamp_req = 0;
};

struct State {
    std::vector<Entry> e;
    uint32_t config_gen = 0; /* 0 = never built */
    uint32_t generation = 1;
    std::string preset;
    std::vector<std::string> unknown_logged;
};

State *state_of(Ctx &ctx) {
    return module_state<State>(ctx, fgp_module_tunables);
}

bool parse_type(const char *s, Type *t) {
    static const struct {
        const char *name;
        Type type;
    } kTypes[] = {{"float", Type::Float},
                  {"int", Type::Int},
                  {"bool", Type::Bool},
                  {"enum", Type::Enum},
                  {"color", Type::Color}};
    for (const auto &k : kTypes) {
        if (std::strcmp(s, k.name) == 0) {
            *t = k.type;
            return true;
        }
    }
    return false;
}

bool valid_key(const char *k) {
    size_t n = std::strlen(k);
    if (n == 0 || n > static_cast<size_t>(kNameMax) || !(k[0] >= 'a' && k[0] <= 'z'))
        return false;
    bool dot = false;
    for (const char *p = k; *p; ++p) {
        char c = *p;
        if (c == '.') {
            if (p[1] == '\0' || p[1] == '.')
                return false;
            dot = true;
        } else if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) {
            return false;
        }
    }
    return dot;
}

int hexval(char c) {
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

/* "#RRGGBB" or "#RRGGBBAA" -> 0xRRGGBBAA */
bool parse_color(const char *s, double *out) {
    size_t n = std::strlen(s);
    if (s[0] != '#' || (n != 7 && n != 9))
        return false;
    uint32_t v = 0;
    for (size_t i = 1; i < n; ++i) {
        int h = hexval(s[i]);
        if (h < 0)
            return false;
        v = (v << 4) | static_cast<uint32_t>(h);
    }
    if (n == 7)
        v = (v << 8) | 0xFFu;
    *out = static_cast<double>(v);
    return true;
}

/* Parse a JSON value for a tunable of definition d. On failure returns false and sets *why. */
bool parse_value(const Def &d, const cJSON *v, double *out, std::string *why) {
    char buf[160];
    switch (d.type) {
    case Type::Float:
    case Type::Int:
        if (cJSON_IsNumber(v) && std::isfinite(v->valuedouble)) {
            *out = v->valuedouble;
            return true;
        }
        break;
    case Type::Bool:
        if (cJSON_IsBool(v)) {
            *out = cJSON_IsTrue(v) ? 1 : 0;
            return true;
        }
        break;
    case Type::Enum:
        if (cJSON_IsString(v)) {
            for (size_t i = 0; i < d.values.size(); ++i) {
                if (d.values[i] == v->valuestring) {
                    *out = static_cast<double>(i);
                    return true;
                }
            }
            std::string list;
            for (const std::string &s : d.values)
                list += (list.empty() ? "" : ", ") + s;
            std::snprintf(buf, sizeof buf, "'%s' is not one of: %s", v->valuestring, list.c_str());
            *why = buf;
            return false;
        }
        if (cJSON_IsNumber(v) && v->valuedouble >= 0 &&
            v->valuedouble < static_cast<double>(d.values.size()) &&
            v->valuedouble == std::floor(v->valuedouble)) {
            *out = v->valuedouble;
            return true;
        }
        break;
    case Type::Color:
        if (cJSON_IsString(v)) {
            if (parse_color(v->valuestring, out))
                return true;
            std::snprintf(buf, sizeof buf, "'%s' is not a #RRGGBB or #RRGGBBAA colour",
                          v->valuestring);
            *why = buf;
            return false;
        }
        break;
    }
    static const char *const kWant[] = {"a number", "a number", "true or false",
                                        "a value name or index", "a \"#RRGGBB[AA]\" string"};
    std::snprintf(buf, sizeof buf, "expected %s for %s tunable, got %s",
                  kWant[static_cast<int>(d.type)], type_name(d.type), json::type_name(v));
    *why = buf;
    return false;
}

std::string fmt_value(const Def &d, double v) {
    char buf[64];
    switch (d.type) {
    case Type::Bool:
        return v != 0 ? "true" : "false";
    case Type::Enum: {
        size_t i = static_cast<size_t>(v);
        return i < d.values.size() ? d.values[i] : "?";
    }
    case Type::Color:
        std::snprintf(buf, sizeof buf, "#%08lX", static_cast<unsigned long>(v));
        return buf;
    default:
        std::snprintf(buf, sizeof buf, "%g", v);
        return buf;
    }
}

/* Read one definition. false (after logging) when it is unusable. */
bool parse_def(Ctx &ctx, const char *origin, const std::string &path, const cJSON *o, Def *d) {
    if (!cJSON_IsObject(o)) {
        logf(ctx, FGP_LOG_ERROR, "%s",
             json::where(origin, path, "expected an object, got %s", json::type_name(o)).c_str());
        return false;
    }
    auto str = [&](const char *name, std::string *out, bool required) {
        const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, name);
        if (!v) {
            if (required)
                logf(ctx, FGP_LOG_ERROR, "%s",
                     json::where(origin, json::member(path, name), "missing").c_str());
            return !required;
        }
        if (!cJSON_IsString(v)) {
            logf(ctx, FGP_LOG_ERROR, "%s",
                 json::where(origin, json::member(path, name), "expected a string, got %s",
                             json::type_name(v))
                     .c_str());
            return false;
        }
        *out = v->valuestring;
        return true;
    };
    std::string type;
    if (!str("key", &d->key, true) || !str("type", &type, true) || !str("unit", &d->unit, true) ||
        !str("group", &d->group, true) || !str("ux", &d->ux, true) || !str("doc", &d->doc, false))
        return false;
    if (!valid_key(d->key.c_str())) {
        logf(ctx, FGP_LOG_ERROR, "%s",
             json::where(origin, json::member(path, "key"),
                         "'%s' is not a valid key (dotted, [a-z0-9_], at most %d chars)",
                         d->key.c_str(), kNameMax)
                 .c_str());
        return false;
    }
    if (!parse_type(type.c_str(), &d->type)) {
        logf(ctx, FGP_LOG_ERROR, "%s",
             json::where(origin, json::member(path, "type"),
                         "unknown type '%s' (float, int, bool, enum, color)", type.c_str())
                 .c_str());
        return false;
    }
    d->origin = origin;

    const cJSON *vals = cJSON_GetObjectItemCaseSensitive(o, "values");
    if (d->type == Type::Enum) {
        if (!cJSON_IsArray(vals) || cJSON_GetArraySize(vals) < 2) {
            logf(ctx, FGP_LOG_ERROR, "%s",
                 json::where(origin, json::member(path, "values"),
                             "an enum needs an array of at least 2 names")
                     .c_str());
            return false;
        }
        int i = 0;
        for (const cJSON *v = vals->child; v; v = v->next, ++i) {
            if (!cJSON_IsString(v)) {
                logf(ctx, FGP_LOG_ERROR, "%s",
                     json::where(origin, json::index(json::member(path, "values"), i),
                                 "expected a string")
                         .c_str());
                return false;
            }
            d->values.push_back(v->valuestring);
        }
    }

    const cJSON *aliases = cJSON_GetObjectItemCaseSensitive(o, "aliases");
    if (aliases) {
        int i = 0;
        for (const cJSON *v = cJSON_IsArray(aliases) ? aliases->child : nullptr; v;
             v = v->next, ++i) {
            if (!cJSON_IsString(v) || !valid_key(v->valuestring)) {
                logf(ctx, FGP_LOG_ERROR, "%s",
                     json::where(origin, json::index(json::member(path, "aliases"), i),
                                 "expected a tunable key")
                         .c_str());
                return false;
            }
            d->aliases.push_back(v->valuestring);
        }
    }

    /* bounds */
    d->lo = -kInf;
    d->hi = kInf;
    bool numeric = d->type == Type::Float || d->type == Type::Int;
    for (int b = 0; b < 2; ++b) {
        const char *name = b == 0 ? "min" : "max";
        const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, name);
        std::string p = json::member(path, name);
        if (!v) {
            if (numeric) {
                logf(ctx, FGP_LOG_ERROR, "%s",
                     json::where(origin, p, "a %s tunable needs a range", type.c_str()).c_str());
                return false;
            }
            continue;
        }
        if (!numeric) {
            logf(ctx, FGP_LOG_ERROR, "%s",
                 json::where(origin, p, "a %s tunable has no range", type.c_str()).c_str());
            return false;
        }
        if (cJSON_IsNumber(v)) {
            (b == 0 ? d->lo : d->hi) = v->valuedouble;
        } else if (cJSON_IsString(v)) {
            (b == 0 ? d->lo_ref : d->hi_ref) = v->valuestring;
        } else {
            logf(ctx, FGP_LOG_ERROR, "%s",
                 json::where(origin, p, "expected a number or a tunable key, got %s",
                             json::type_name(v))
                     .c_str());
            return false;
        }
    }
    if (d->lo > d->hi) {
        logf(ctx, FGP_LOG_ERROR, "%s",
             json::where(origin, path, "min %g is above max %g", d->lo, d->hi).c_str());
        return false;
    }

    const cJSON *dv = cJSON_GetObjectItemCaseSensitive(o, "default");
    std::string why;
    if (!dv) {
        logf(ctx, FGP_LOG_ERROR, "%s",
             json::where(origin, json::member(path, "default"), "missing").c_str());
        return false;
    }
    if (!parse_value(*d, dv, &d->def, &why)) {
        logf(ctx, FGP_LOG_ERROR, "%s",
             json::where(origin, json::member(path, "default"), "%s", why.c_str()).c_str());
        return false;
    }
    if (d->def < d->lo || d->def > d->hi) {
        logf(ctx, FGP_LOG_ERROR, "%s",
             json::where(origin, json::member(path, "default"), "%g is outside [%g, %g]", d->def,
                         d->lo, d->hi)
                 .c_str());
        return false;
    }
    return true;
}

int find_in(const std::vector<Entry> &e, const char *key) {
    for (size_t i = 0; i < e.size(); ++i)
        if (e[i].d.key == key)
            return static_cast<int>(i);
    for (size_t i = 0; i < e.size(); ++i)
        for (const std::string &a : e[i].d.aliases)
            if (a == key)
                return static_cast<int>(i);
    return -1;
}

/* Rank of the name a document used for tunable `d`: 0 the key, 1 + position for an alias. In one
 * document a better-ranked name wins whatever its place in the file (F3: an old file with both
 * stick.l.curve and stick.r.curve maps to stick.curve from stick.l.curve). */
int name_rank(const Def &d, const char *name) {
    if (d.key == name)
        return 0;
    for (size_t i = 0; i < d.aliases.size(); ++i)
        if (d.aliases[i] == name)
            return static_cast<int>(i) + 1;
    return 0;
}

/* Per-document name arbitration: true when `name` may set entry `idx` (no better-ranked name of it
 * came earlier in this document); logs the loser of a clash. */
bool name_wins(Ctx &ctx, const char *origin, const Def &d, const char *name, size_t idx,
               std::vector<int> *best, std::vector<std::string> *best_name) {
    const int r = name_rank(d, name);
    if (best->size() <= idx) {
        best->resize(idx + 1, -1);
        best_name->resize(idx + 1);
    }
    int &b = (*best)[idx];
    if (b >= 0 && r > b) {
        logf(ctx, FGP_LOG_WARN, "%s: '%s' ignored: '%s' in the same file sets '%s'", origin, name,
             (*best_name)[idx].c_str(), d.key.c_str());
        return false;
    }
    if (b >= 0 && r < b)
        logf(ctx, FGP_LOG_WARN, "%s: '%s' ignored: '%s' in the same file sets '%s'", origin,
             (*best_name)[idx].c_str(), name, d.key.c_str());
    b = r;
    (*best_name)[idx] = name;
    return true;
}

/* Implicit bounds of non-numeric types. */
void type_bounds(const Entry &en, double *lo, double *hi) {
    switch (en.d.type) {
    case Type::Bool:
        *lo = 0;
        *hi = 1;
        break;
    case Type::Enum:
        *lo = 0;
        *hi = static_cast<double>(en.d.values.size()) - 1;
        break;
    case Type::Color:
        *lo = 0;
        *hi = kColorMax;
        break;
    default:
        *lo = en.d.lo;
        *hi = en.d.hi;
        break;
    }
}

/* Recompute effective values from layered values and overrides; clamp and log. Returns true if
 * any value changed. */
bool apply_values(Ctx &ctx, State &st) {
    bool changed = false;
    for (Entry &en : st.e) {
        double req = en.has_override ? en.override_v : en.layered;
        double v = req;
        if (en.d.type == Type::Int || en.d.type == Type::Enum || en.d.type == Type::Color)
            v = std::round(v);
        else if (en.d.type == Type::Bool)
            v = v != 0 ? 1 : 0;
        double lo, hi;
        type_bounds(en, &lo, &hi);
        if (en.lo_idx >= 0)
            lo = st.e[static_cast<size_t>(en.lo_idx)].value;
        if (en.hi_idx >= 0)
            hi = st.e[static_cast<size_t>(en.hi_idx)].value;
        if (hi < lo)
            hi = lo; /* inconsistent referenced bounds: lo wins */
        double clamped = v < lo ? lo : (v > hi ? hi : v);
        if (clamped != v) {
            if (!en.clamp_logged || en.clamp_req != req) {
                const char *src = en.has_override ? "session override" : en.source.c_str();
                logf(ctx, FGP_LOG_WARN,
                     "tunable '%s': %g (from %s) is outside [%g, %g]; clamped to %g",
                     en.d.key.c_str(), req, src, lo, hi, clamped);
                en.clamp_logged = true;
                en.clamp_req = req;
            }
        } else {
            en.clamp_logged = false;
        }
        if (clamped != en.value) {
            en.value = clamped;
            changed = true;
        }
    }
    if (changed)
        ++st.generation;
    return changed;
}

/* Rebuild definitions and layered values from the config documents. */
void rebuild(Ctx &ctx, State &st) {
    const std::vector<config::Doc> &docs = config::docs(ctx);
    std::vector<Entry> next;

    /* 1. definitions, in document order; a later declaration of a key replaces the earlier */
    for (const config::Doc &doc : docs) {
        const cJSON *defs = cJSON_GetObjectItemCaseSensitive(doc.root, "tunable_defs");
        if (!defs)
            continue;
        const char *origin = doc.origin.c_str();
        if (!cJSON_IsArray(defs)) {
            logf(ctx, FGP_LOG_ERROR, "%s",
                 json::where(origin, "$.tunable_defs", "expected an array, got %s",
                             json::type_name(defs))
                     .c_str());
            continue;
        }
        int i = 0;
        for (const cJSON *o = defs->child; o; o = o->next, ++i) {
            Entry en;
            if (!parse_def(ctx, origin, json::index("$.tunable_defs", i), o, &en.d))
                continue;
            int dup = find_in(next, en.d.key.c_str());
            if (dup >= 0 && next[static_cast<size_t>(dup)].d.key == en.d.key) {
                logf(ctx, FGP_LOG_INFO, "tunable '%s' redeclared by %s", en.d.key.c_str(), origin);
                next[static_cast<size_t>(dup)] = en;
            } else if (dup >= 0) {
                logf(ctx, FGP_LOG_ERROR, "%s",
                     json::where(origin, json::index("$.tunable_defs", i),
                                 "key '%s' is already an alias of '%s'", en.d.key.c_str(),
                                 next[static_cast<size_t>(dup)].d.key.c_str())
                         .c_str());
            } else {
                next.push_back(en);
            }
        }
    }

    /* 2. resolve range references (must name an earlier numeric tunable) */
    for (size_t i = 0; i < next.size(); ++i) {
        Entry &en = next[i];
        for (int b = 0; b < 2; ++b) {
            const std::string &ref = b == 0 ? en.d.lo_ref : en.d.hi_ref;
            if (ref.empty())
                continue;
            int r = find_in(next, ref.c_str());
            bool ok = r >= 0 && static_cast<size_t>(r) < i &&
                      (next[static_cast<size_t>(r)].d.type == Type::Float ||
                       next[static_cast<size_t>(r)].d.type == Type::Int);
            if (ok)
                (b == 0 ? en.lo_idx : en.hi_idx) = r;
            else
                logf(ctx, FGP_LOG_ERROR,
                     "%s: tunable '%s': %s '%s' must name an earlier numeric tunable; ignored",
                     en.d.origin.c_str(), en.d.key.c_str(), b == 0 ? "min" : "max", ref.c_str());
        }
    }

    /* 3. carry session state over from the previous build */
    for (Entry &en : next) {
        en.layered = en.d.def;
        en.base = en.d.def;
        int old = find_in(st.e, en.d.key.c_str());
        if (old >= 0) {
            const Entry &o = st.e[static_cast<size_t>(old)];
            en.has_override = o.has_override;
            en.override_v = o.override_v;
            en.has_user = o.has_user;
            en.user_v = o.user_v;
            en.clamp_logged = o.clamp_logged;
            en.clamp_req = o.clamp_req;
            en.value = o.value;
        } else {
            en.value = std::numeric_limits<double>::quiet_NaN(); /* forces "changed" */
        }
    }

    /* 4. layered values */
    std::vector<char> seen_user(next.size(), 0);
    std::vector<double> user_v(next.size(), 0);
    for (const config::Doc &doc : docs) {
        const cJSON *vals = cJSON_GetObjectItemCaseSensitive(doc.root, "tunables");
        if (!vals)
            continue;
        const char *origin = doc.origin.c_str();
        if (!cJSON_IsObject(vals)) {
            logf(ctx, FGP_LOG_ERROR, "%s",
                 json::where(origin, "$.tunables", "expected an object, got %s",
                             json::type_name(vals))
                     .c_str());
            continue;
        }
        std::vector<int> best;
        std::vector<std::string> best_name;
        for (const cJSON *v = vals->child; v; v = v->next) {
            std::string path = json::member("$.tunables", v->string);
            int idx = find_in(next, v->string);
            if (idx < 0) {
                logf(ctx, FGP_LOG_WARN, "%s",
                     json::where(origin, path, "unknown tunable (ignored)").c_str());
                continue;
            }
            Entry &en = next[static_cast<size_t>(idx)];
            double x = 0;
            std::string why;
            if (!parse_value(en.d, v, &x, &why)) {
                logf(ctx, FGP_LOG_ERROR, "%s",
                     json::where(origin, path, "%s", why.c_str()).c_str());
                continue;
            }
            if (!name_wins(ctx, origin, en.d, v->string, static_cast<size_t>(idx), &best,
                           &best_name))
                continue;
            en.layered = x;
            en.source = doc.origin;
            if (doc.layer != config::Layer::UserTuning)
                en.base = x;
            if (doc.layer == config::Layer::UserTuning) {
                seen_user[static_cast<size_t>(idx)] = 1;
                user_v[static_cast<size_t>(idx)] = x;
            }
        }
    }

    /* 5. a tuning-file edit of a key beats an earlier session override of it */
    for (size_t i = 0; i < next.size(); ++i) {
        Entry &en = next[i];
        bool has = seen_user[i] != 0;
        bool edited = has != en.has_user || (has && user_v[i] != en.user_v);
        if (edited && en.has_override) {
            en.has_override = false;
            logf(ctx, FGP_LOG_INFO, "tunable '%s': %s changed it; session override dropped",
                 en.d.key.c_str(), config::kUserTuningFile);
        }
        en.has_user = has;
        en.user_v = user_v[i];
    }

    bool defs_changed = next.size() != st.e.size();
    for (size_t i = 0; !defs_changed && i < next.size(); ++i)
        defs_changed = next[i].d.key != st.e[i].d.key;
    st.e.swap(next);
    st.config_gen = config::generation(ctx);
    if (!apply_values(ctx, st) && defs_changed)
        ++st.generation;
}

State *fresh(Ctx &ctx) {
    State *st = state_of(ctx);
    if (st && st->config_gen != config::generation(ctx))
        rebuild(ctx, *st);
    return st;
}

bool valid_preset_name(const char *n) {
    size_t len = std::strlen(n);
    if (len == 0 || len > static_cast<size_t>(kNameMax))
        return false;
    for (const char *p = n; *p; ++p) {
        char c = *p;
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-'))
            return false;
    }
    return true;
}

/* Locate a preset: <user_dir>/presets/<name>.json first, then the embedded data. */
bool load_preset_text(Ctx &ctx, const char *name, std::string *text, std::string *origin) {
    std::string rel = std::string("presets/") + name + ".json";
    if (config::read_user_file(ctx, rel.c_str(), text)) {
        *origin = rel + " (user)";
        return true;
    }
    if (const embedded::File *f = embedded::find(rel.c_str())) {
        text->assign(reinterpret_cast<const char *>(f->data), *f->len);
        *origin = rel;
        return true;
    }
    return false;
}

int apply_preset_in(Ctx &ctx, State &st, const char *name) {
    if (!valid_preset_name(name))
        return fail(ctx, FGP_E_INVALID_ARG,
                    "fgp_preset_apply: invalid preset name '%s' ([a-z0-9_-], 1-63 chars)", name);
    std::string text, origin;
    if (!load_preset_text(ctx, name, &text, &origin))
        return fail(ctx, FGP_E_NOT_FOUND, "fgp_preset_apply: unknown preset '%s'", name);
    std::string err;
    cJSON *root = config::parse_object(text.data(), text.size(), origin.c_str(), &err);
    if (!root)
        return fail(ctx, FGP_E_PARSE, "fgp_preset_apply: %s", err.c_str());
    const cJSON *vals = cJSON_GetObjectItemCaseSensitive(root, "values");
    if (!cJSON_IsObject(vals)) {
        std::string w = json::where(origin.c_str(), "$.values", "expected an object, got %s",
                                    json::type_name(vals));
        cJSON_Delete(root);
        return fail(ctx, FGP_E_PARSE, "fgp_preset_apply: %s", w.c_str());
    }
    /* Validate everything first, so a broken preset changes nothing. */
    std::vector<std::pair<int, double>> sets;
    std::vector<int> best;
    std::vector<std::string> best_name;
    for (const cJSON *v = vals->child; v; v = v->next) {
        std::string path = json::member("$.values", v->string);
        int idx = find_in(st.e, v->string);
        if (idx < 0) {
            logf(ctx, FGP_LOG_WARN, "%s",
                 json::where(origin.c_str(), path, "unknown tunable (ignored)").c_str());
            continue;
        }
        double x = 0;
        std::string why;
        if (!parse_value(st.e[static_cast<size_t>(idx)].d, v, &x, &why)) {
            std::string w = json::where(origin.c_str(), path, "%s", why.c_str());
            cJSON_Delete(root);
            return fail(ctx, FGP_E_PARSE, "fgp_preset_apply: %s", w.c_str());
        }
        if (!name_wins(ctx, origin.c_str(), st.e[static_cast<size_t>(idx)].d, v->string,
                       static_cast<size_t>(idx), &best, &best_name))
            continue;
        sets.emplace_back(idx, x);
    }
    cJSON_Delete(root);
    for (const auto &s : sets) {
        Entry &en = st.e[static_cast<size_t>(s.first)];
        en.has_override = true;
        en.override_v = s.second;
    }
    st.preset = name;
    logf(ctx, FGP_LOG_INFO, "preset '%s' applied (%d values)", name, static_cast<int>(sets.size()));
    apply_values(ctx, st);
    return FGP_OK;
}

/* ---- module hooks ---- */

bool tun_init(Ctx &ctx, void **state) {
    State *st = new (std::nothrow) State();
    if (!st) {
        fail(ctx, FGP_E_NO_MEMORY, "tunables: out of memory");
        return false;
    }
    *state = st;
    /* fgp_init has no preset field; the harness launcher exports FGP_PRESET (fo-dev-run -T). */
    const char *preset = std::getenv("FGP_PRESET");
    if (preset && *preset) {
        rebuild(ctx, *st);
        if (apply_preset_in(ctx, *st, preset) != FGP_OK)
            logf(ctx, FGP_LOG_WARN, "FGP_PRESET=%s not applied", preset);
    }
    return true;
}

void tun_tick(Ctx &ctx, void *, uint64_t) {
    fresh(ctx); /* hot-reloaded files take effect on this tick */
}

void tun_dump(Ctx &ctx, void *, cJSON *obj) {
    State *st = fresh(ctx);
    cJSON_AddNumberToObject(obj, "generation", st->generation);
    cJSON_AddStringToObject(obj, "preset", st->preset.c_str());
    cJSON *vals = cJSON_AddObjectToObject(obj, "values");
    cJSON *ovr = cJSON_AddObjectToObject(obj, "overridden");
    for (const Entry &en : st->e) {
        cJSON *item;
        if (en.d.type == Type::Bool)
            item = cJSON_CreateBool(en.value != 0);
        else if (en.d.type == Type::Enum || en.d.type == Type::Color)
            item = cJSON_CreateString(fmt_value(en.d, en.value).c_str());
        else
            item = cJSON_CreateNumber(en.value);
        cJSON_AddItemToObject(vals, en.d.key.c_str(), item);
        if (en.has_override || en.source != "default")
            cJSON_AddStringToObject(ovr, en.d.key.c_str(),
                                    en.has_override ? "session" : en.source.c_str());
    }
}

void tun_shutdown(Ctx &, void *state) {
    delete static_cast<State *>(state);
}

} // namespace

const char *type_name(Type t) {
    switch (t) {
    case Type::Float:
        return "float";
    case Type::Int:
        return "int";
    case Type::Bool:
        return "bool";
    case Type::Enum:
        return "enum";
    case Type::Color:
        return "color";
    }
    return "?";
}

int find(Ctx &ctx, const char *key) {
    State *st = fresh(ctx);
    return st && key ? find_in(st->e, key) : -1;
}

int count(Ctx &ctx) {
    State *st = fresh(ctx);
    return st ? static_cast<int>(st->e.size()) : 0;
}

const Def *def(Ctx &ctx, int i) {
    State *st = fresh(ctx);
    if (!st || i < 0 || static_cast<size_t>(i) >= st->e.size())
        return nullptr;
    return &st->e[static_cast<size_t>(i)].d;
}

double value(Ctx &ctx, int i) {
    State *st = fresh(ctx);
    if (!st || i < 0 || static_cast<size_t>(i) >= st->e.size())
        return 0;
    return st->e[static_cast<size_t>(i)].value;
}

double get(Ctx &ctx, const char *key, double fallback) {
    State *st = fresh(ctx);
    int i = st && key ? find_in(st->e, key) : -1;
    if (i >= 0)
        return st->e[static_cast<size_t>(i)].value;
    if (st && key) {
        for (const std::string &k : st->unknown_logged)
            if (k == key)
                return fallback;
        st->unknown_logged.push_back(key);
        logf(ctx, FGP_LOG_ERROR, "tunable '%s' is not declared; using %g", key, fallback);
    }
    return fallback;
}

uint32_t generation(Ctx &ctx) {
    State *st = fresh(ctx);
    return st ? st->generation : 0;
}

const char *active_preset(Ctx &ctx) {
    State *st = fresh(ctx);
    return st ? st->preset.c_str() : "";
}

bool bounds(Ctx &ctx, int i, double *lo, double *hi) {
    State *st = fresh(ctx);
    if (!st || i < 0 || static_cast<size_t>(i) >= st->e.size())
        return false;
    const Entry &en = st->e[static_cast<size_t>(i)];
    type_bounds(en, lo, hi);
    if (en.lo_idx >= 0)
        *lo = st->e[static_cast<size_t>(en.lo_idx)].value;
    if (en.hi_idx >= 0)
        *hi = st->e[static_cast<size_t>(en.hi_idx)].value;
    if (*hi < *lo)
        *hi = *lo;
    return true;
}

int set(Ctx &ctx, int i, double v) {
    const Def *d = def(ctx, i);
    if (!d)
        return fail(ctx, FGP_E_INVALID_ARG, "tunables::set: no tunable #%d", i);
    return fgp_tunable_set(&ctx, d->key.c_str(), v);
}

std::string source(Ctx &ctx, int i) {
    State *st = fresh(ctx);
    if (!st || i < 0 || static_cast<size_t>(i) >= st->e.size())
        return std::string();
    const Entry &en = st->e[static_cast<size_t>(i)];
    return en.has_override ? std::string("session") : en.source;
}

double base_value(Ctx &ctx, int i) {
    State *st = fresh(ctx);
    if (!st || i < 0 || static_cast<size_t>(i) >= st->e.size())
        return 0;
    return st->e[static_cast<size_t>(i)].base;
}

void clear_overrides(Ctx &ctx) {
    State *st = fresh(ctx);
    if (!st)
        return;
    for (Entry &en : st->e)
        en.has_override = false;
    st->preset.clear();
    logf(ctx, FGP_LOG_INFO, "tunables: session overrides dropped");
    apply_values(ctx, *st);
}

int apply_preset(Ctx &ctx, const char *name) {
    return fgp_preset_apply(&ctx, name);
}

std::vector<std::string> preset_names() {
    std::vector<std::string> out;
    static const char kDir[] = "presets/";
    const size_t n = sizeof kDir - 1;
    for (const embedded::File *f = embedded::kFiles; f->path; ++f) {
        std::string p = f->path;
        if (p.compare(0, n, kDir) != 0 || p.size() <= n + 5 ||
            p.compare(p.size() - 5, 5, ".json") != 0 || p.find('/', n) != std::string::npos)
            continue;
        out.push_back(p.substr(n, p.size() - n - 5));
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::string format(const Def &d, double v) {
    return fmt_value(d, v);
}

bool save_user_file(Ctx &ctx, const std::vector<int> *only, std::string *err, SaveFail *why,
                    bool if_changed, bool *skipped) {
    if (why)
        *why = SaveFail::None;
    if (skipped)
        *skipped = false;
    State *st = fresh(ctx);
    if (!st) {
        *err = "no tunables module";
        if (why)
            *why = SaveFail::NoModule;
        return false;
    }
    cJSON *root = nullptr;
    std::string text;
    std::string unparsable; /* the parse error, when the file can't be read back */
    if (config::read_user_file(ctx, config::kUserTuningFile, &text)) {
        std::string perr;
        root = config::parse_object(text.data(), text.size(), config::kUserTuningFile, &perr);
        if (!root) {
            if (!if_changed) {
                *err = perr + " (not overwritten)";
                if (why)
                    *why = SaveFail::Unparsable;
                return false;
            }
            /* Decide below whether there is anything to write; the file is never written. */
            unparsable = perr.empty() ? std::string("parse error") : perr;
            root = cJSON_CreateObject();
        }
    }
    if (!root) {
        root = cJSON_CreateObject();
        cJSON_AddNumberToObject(root, "version", 1);
    }
    cJSON *vals = cJSON_GetObjectItemCaseSensitive(root, "tunables");
    if (!cJSON_IsObject(vals)) {
        cJSON_DeleteItemFromObjectCaseSensitive(root, "tunables");
        vals = cJSON_AddObjectToObject(root, "tunables");
    }
    cJSON *before = if_changed ? cJSON_Duplicate(vals, 1) : nullptr;
    int written = 0;
    for (size_t i = 0; i < st->e.size(); ++i) {
        if (only && std::find(only->begin(), only->end(), static_cast<int>(i)) == only->end())
            continue;
        const Entry &en = st->e[i];
        cJSON_DeleteItemFromObjectCaseSensitive(vals, en.d.key.c_str());
        for (const std::string &a : en.d.aliases)
            cJSON_DeleteItemFromObjectCaseSensitive(vals, a.c_str());
        if (en.value == en.base)
            continue;
        cJSON *item;
        if (en.d.type == Type::Bool)
            item = cJSON_CreateBool(en.value != 0);
        else if (en.d.type == Type::Enum || en.d.type == Type::Color)
            item = cJSON_CreateString(fmt_value(en.d, en.value).c_str());
        else
            item = cJSON_CreateNumber(en.value);
        cJSON_AddItemToObject(vals, en.d.key.c_str(), item);
        ++written;
    }
    if (if_changed) {
        /* F5: Done on the Controller page writes only a real change, so a read-only install
         * doesn't toast "Settings not saved" on every close. cJSON_Compare ignores key order. */
        const bool same = before && cJSON_Compare(before, vals, 1);
        cJSON_Delete(before);
        if (same) {
            cJSON_Delete(root);
            if (skipped)
                *skipped = true;
            logf(ctx, FGP_LOG_INFO, "tunables: %s unchanged in scope, not written",
                 config::kUserTuningFile);
            return true;
        }
        if (!unparsable.empty()) {
            cJSON_Delete(root);
            *err = unparsable + " (not overwritten)";
            if (why)
                *why = SaveFail::Unparsable;
            return false;
        }
    }
    char *out = cJSON_Print(root);
    cJSON_Delete(root);
    if (!out) {
        *err = "out of memory";
        if (why)
            *why = SaveFail::OutOfMemory;
        return false;
    }
    std::string body = std::string(out) + "\n";
    cJSON_free(out);
    if (!config::write_user_file(ctx, config::kUserTuningFile, body)) {
        *err = std::string("the host could not write ") + config::kUserTuningFile;
        if (why)
            *why = SaveFail::Write;
        return false;
    }
    logf(ctx, FGP_LOG_INFO,
         "tunables: %s written (%d value(s) in scope differ from the layers below)",
         config::kUserTuningFile, written);
    return true;
}

} // namespace tunables
} // namespace fgp

const fgp::Module fgp_module_tunables = {
    "tunables",
    fgp::tunables::tun_init,
    nullptr,
    fgp::tunables::tun_tick,
    nullptr,
    nullptr,
    nullptr,
    fgp::tunables::tun_dump,
    fgp::tunables::tun_shutdown,
};

/* ---- C API ---------------------------------------------------------------------------------- */

extern "C" {

int fgp_tunable_set(fgp_ctx *ctx, const char *key, double value) {
    if (!ctx)
        return FGP_E_INVALID_ARG;
    if (!key)
        return fgp::fail(*ctx, FGP_E_INVALID_ARG, "fgp_tunable_set: key is NULL");
    fgp::tunables::State *st = fgp::tunables::fresh(*ctx);
    if (!st)
        return fgp::fail(*ctx, FGP_E_UNSUPPORTED, "fgp_tunable_set: no tunables module");
    if (!std::isfinite(value))
        return fgp::fail(*ctx, FGP_E_INVALID_ARG, "fgp_tunable_set: '%s': value is not finite",
                         key);
    int i = fgp::tunables::find_in(st->e, key);
    if (i < 0)
        return fgp::fail(*ctx, FGP_E_NOT_FOUND, "fgp_tunable_set: unknown tunable '%s'", key);
    fgp::tunables::Entry &en = st->e[static_cast<size_t>(i)];
    en.has_override = true;
    en.override_v = value;
    fgp::tunables::apply_values(*ctx, *st);
    return FGP_OK;
}

int fgp_tunable_get(fgp_ctx *ctx, const char *key, double *value) {
    if (!ctx)
        return FGP_E_INVALID_ARG;
    if (!key || !value)
        return fgp::fail(*ctx, FGP_E_INVALID_ARG, "fgp_tunable_get: NULL argument");
    fgp::tunables::State *st = fgp::tunables::fresh(*ctx);
    int i = st ? fgp::tunables::find_in(st->e, key) : -1;
    if (i < 0)
        return fgp::fail(*ctx, FGP_E_NOT_FOUND, "fgp_tunable_get: unknown tunable '%s'", key);
    *value = st->e[static_cast<size_t>(i)].value;
    return FGP_OK;
}

int fgp_preset_apply(fgp_ctx *ctx, const char *name) {
    if (!ctx)
        return FGP_E_INVALID_ARG;
    if (!name)
        return fgp::fail(*ctx, FGP_E_INVALID_ARG, "fgp_preset_apply: name is NULL");
    fgp::tunables::State *st = fgp::tunables::fresh(*ctx);
    if (!st)
        return fgp::fail(*ctx, FGP_E_UNSUPPORTED, "fgp_preset_apply: no tunables module");
    return fgp::tunables::apply_preset_in(*ctx, *st, name);
}

} // extern "C"
