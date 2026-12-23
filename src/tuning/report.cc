/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Session measurement report (`report` module). See report.h. */

#include "tuning/report.h"

#include "config/config.h"
#include "context/context.h"
#include "pointer/arbiter.h"
#include "tuning/tunables.h"

#include "cJSON.h"

#include <cstdio>
#include <cstring>
#include <ctime>
#include <map>
#include <new>
#include <string>
#include <vector>

namespace fgp {
namespace report {

namespace {

constexpr double kUsPerS = 1e6;

using Metrics = std::map<std::string, std::map<std::string, double>>; /* group -> metric */

struct ValueSet {
    uint64_t from_us = 0, to_us = 0;
    std::string preset;
    std::vector<double> values; /* by tunable index */
    Metrics m;
};

struct State {
    bool started = false;
    uint64_t start_us = 0;
    uint32_t tun_gen = 0;
    std::vector<ValueSet> sets;
    /* sampled per tick */
    std::string context;
    uint64_t context_us = 0;
    int mode = -1; /* pointer::InputMode, -1 before the first tick */
    uint64_t mode_us = 0;
    std::string stamp_override;
    int written = 0;
    /* Debug only (T1.5): every release_all event, also before the first value set. */
    uint32_t release_all = 0;
    std::map<std::string, uint32_t> release_all_by_reason;
};

State *st_of(Ctx &ctx);

std::vector<double> current_values(Ctx &ctx) {
    std::vector<double> v;
    const int n = tunables::count(ctx);
    v.reserve(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i)
        v.push_back(tunables::value(ctx, i));
    return v;
}

ValueSet *cur(Ctx &ctx) {
    State *st = st_of(ctx);
    if (!st || !st->started || st->sets.empty())
        return nullptr;
    return &st->sets.back();
}

void bump(Ctx &ctx, const std::string &group, const std::string &metric, double v) {
    if (ValueSet *s = cur(ctx))
        s->m[group][metric] += v;
}

/* Close the time-based samples (context, input mode) up to now. */
void flush_time(Ctx &ctx, State &st) {
    if (!st.context.empty() && ctx.now_us > st.context_us)
        bump(ctx, "contexts", "seconds." + st.context,
             static_cast<double>(ctx.now_us - st.context_us) / kUsPerS);
    st.context_us = ctx.now_us;
    if (st.mode >= 0 && ctx.now_us > st.mode_us)
        bump(ctx, "input_mode",
             std::string("seconds.") +
                 pointer::input_mode_name(static_cast<pointer::InputMode>(st.mode)),
             static_cast<double>(ctx.now_us - st.mode_us) / kUsPerS);
    st.mode_us = ctx.now_us;
}

void new_set(Ctx &ctx, State &st) {
    flush_time(ctx, st);
    if (!st.sets.empty())
        st.sets.back().to_us = ctx.now_us;
    ValueSet s;
    s.from_us = ctx.now_us;
    s.to_us = ctx.now_us;
    s.preset = tunables::active_preset(ctx);
    s.values = current_values(ctx);
    st.sets.push_back(s);
}

const char *str(const cJSON *o, const char *k) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, k);
    return cJSON_IsString(v) ? v->valuestring : "";
}

std::string stamp(State &st) {
    if (!st.stamp_override.empty())
        return st.stamp_override;
    /* The only wall-clock read in the library: it names and stamps the file, nothing else. */
    std::time_t t = std::time(nullptr);
    std::tm tm{};
#if defined(_WIN32)
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    char buf[32];
    std::strftime(buf, sizeof buf, "%Y%m%d-%H%M%S", &tm);
    return buf;
}

cJSON *value_json(const tunables::Def &d, double v) {
    if (d.type == tunables::Type::Bool)
        return cJSON_CreateBool(v != 0);
    if (d.type == tunables::Type::Enum || d.type == tunables::Type::Color)
        return cJSON_CreateString(tunables::format(d, v).c_str());
    return cJSON_CreateNumber(v);
}

cJSON *build(Ctx &ctx, State &st, const char *reason, const std::string &when) {
    flush_time(ctx, st);
    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "kind", "fallout-gamepad session report");
    cJSON_AddNumberToObject(root, "version", 1);
    cJSON_AddStringToObject(root, "note",
                            "Measurements next to the tunable values that were active. No "
                            "verdicts: the owner decides (UX 8.2).");
    cJSON_AddStringToObject(root, "written", when.c_str());
    cJSON_AddStringToObject(root, "reason", reason);
    cJSON_AddStringToObject(root, "profile", ctx.profile.c_str());
    const uint64_t end = ctx.now_us;
    cJSON_AddNumberToObject(root, "session_s",
                            st.started ? static_cast<double>(end - st.start_us) / kUsPerS : 0);
    cJSON *sets = cJSON_AddArrayToObject(root, "value_sets");
    const int n = tunables::count(ctx);
    for (size_t k = 0; k < st.sets.size(); ++k) {
        const ValueSet &s = st.sets[k];
        cJSON *o = cJSON_CreateObject();
        cJSON_AddNumberToObject(o, "index", static_cast<double>(k));
        cJSON_AddNumberToObject(o, "from_s",
                                static_cast<double>(s.from_us - st.start_us) / kUsPerS);
        const uint64_t to = k + 1 == st.sets.size() ? end : s.to_us;
        cJSON_AddNumberToObject(o, "to_s", static_cast<double>(to - st.start_us) / kUsPerS);
        cJSON_AddStringToObject(o, "preset", s.preset.c_str());
        cJSON *diff = cJSON_AddObjectToObject(o, "differs_from_default");
        cJSON *changed = k > 0 ? cJSON_AddObjectToObject(o, "changed_from_previous") : nullptr;
        cJSON *vals = cJSON_AddObjectToObject(o, "values");
        for (int i = 0; i < n && static_cast<size_t>(i) < s.values.size(); ++i) {
            const tunables::Def *d = tunables::def(ctx, i);
            const double v = s.values[static_cast<size_t>(i)];
            cJSON_AddItemToObject(vals, d->key.c_str(), value_json(*d, v));
            if (v != d->def)
                cJSON_AddItemToObject(diff, d->key.c_str(), value_json(*d, v));
            if (changed && static_cast<size_t>(i) < st.sets[k - 1].values.size() &&
                st.sets[k - 1].values[static_cast<size_t>(i)] != v)
                cJSON_AddItemToObject(changed, d->key.c_str(), value_json(*d, v));
        }
        cJSON *ms = cJSON_AddObjectToObject(o, "measurements");
        for (const auto &g : s.m) {
            cJSON *go = cJSON_AddObjectToObject(ms, g.first.c_str());
            for (const auto &mv : g.second)
                cJSON_AddNumberToObject(go, mv.first.c_str(), mv.second);
        }
        cJSON_AddItemToArray(sets, o);
    }
    return root;
}

std::string md_summary(const cJSON *root) {
    std::string md = "# fallout-gamepad session report\n\n";
    char buf[256];
    std::snprintf(buf, sizeof buf, "Written %s (%s), profile `%s`, session %.1f s.\n\n",
                  str(root, "written"), str(root, "reason"), str(root, "profile"),
                  cJSON_GetObjectItemCaseSensitive(root, "session_s")->valuedouble);
    md += buf;
    md += "Measurements only, next to the values that were active. No verdicts (UX 8.2).\n";
    const cJSON *sets = cJSON_GetObjectItemCaseSensitive(root, "value_sets");
    for (const cJSON *s = sets ? sets->child : nullptr; s; s = s->next) {
        std::snprintf(buf, sizeof buf, "\n## Value set %d: %.1f-%.1f s%s%s\n\n",
                      cJSON_GetObjectItemCaseSensitive(s, "index")->valueint,
                      cJSON_GetObjectItemCaseSensitive(s, "from_s")->valuedouble,
                      cJSON_GetObjectItemCaseSensitive(s, "to_s")->valuedouble,
                      *str(s, "preset") ? ", preset " : "", str(s, "preset"));
        md += buf;
        const cJSON *diff = cJSON_GetObjectItemCaseSensitive(s, "differs_from_default");
        if (!diff || !diff->child) {
            md += "All values at their defaults.\n";
        } else {
            md += "| Value (differs from default) | |\n|---|---|\n";
            for (const cJSON *d = diff->child; d; d = d->next) {
                char *t = cJSON_PrintUnformatted(d);
                md += std::string("| `") + d->string + "` | " + (t ? t : "") + " |\n";
                cJSON_free(t);
            }
        }
        const cJSON *ms = cJSON_GetObjectItemCaseSensitive(s, "measurements");
        if (ms && ms->child) {
            md += "\n| Measurement | |\n|---|---|\n";
            for (const cJSON *g = ms->child; g; g = g->next)
                for (const cJSON *m = g->child; m; m = m->next) {
                    std::snprintf(buf, sizeof buf, "| %s: %s | %g |\n", g->string, m->string,
                                  m->valuedouble);
                    md += buf;
                }
        } else {
            md += "\nNo measurements in this set.\n";
        }
    }
    return md;
}

/* ---- module hooks ---- */

bool rp_init(Ctx &ctx, void **state) {
    State *s = new (std::nothrow) State();
    if (!s)
        return fail(ctx, FGP_E_NO_MEMORY, "report: out of memory") == FGP_OK;
    *state = s;
    return true;
}

void rp_tick(Ctx &ctx, void *p, uint64_t now_us) {
    State &st = *static_cast<State *>(p);
    if (!st.started) {
        st.started = true;
        st.start_us = now_us;
        st.context_us = st.mode_us = now_us;
        st.tun_gen = tunables::generation(ctx);
        new_set(ctx, st);
    } else if (tunables::generation(ctx) != st.tun_gen) {
        st.tun_gen = tunables::generation(ctx);
        if (current_values(ctx) != st.sets.back().values)
            new_set(ctx, st);
    }
    const std::string c = context::id_of(ctx, context::base(ctx));
    if (c != st.context) {
        flush_time(ctx, st);
        st.context = c;
    }
    const int mode = static_cast<int>(pointer::input_mode(ctx));
    if (mode != st.mode) {
        flush_time(ctx, st);
        if (st.mode >= 0)
            bump(ctx, "input_mode", "switches", 1);
        st.mode = mode;
    }
}

void rp_dump(Ctx &ctx, void *p, cJSON *obj) {
    State &st = *static_cast<State *>(p);
    cJSON_AddNumberToObject(obj, "value_sets", static_cast<double>(st.sets.size()));
    cJSON_AddNumberToObject(obj, "written", st.written);
    cJSON_AddNumberToObject(obj, "release_all", double(st.release_all));
    cJSON *by = cJSON_AddObjectToObject(obj, "release_all_by_reason");
    for (const auto &r : st.release_all_by_reason)
        cJSON_AddNumberToObject(by, r.first.c_str(), double(r.second));
    (void)ctx;
}

void rp_shutdown(Ctx &ctx, void *p) {
    State *st = static_cast<State *>(p);
    if (st->started && !ctx.user_dir.empty() && ctx.host.write_file) {
        std::string path, err;
        if (!write(ctx, "exit", &path, &err))
            logf(ctx, FGP_LOG_WARN, "report: not written at exit: %s", err.c_str());
    }
    delete st;
}

} // namespace

} // namespace report
} // namespace fgp

extern const fgp::Module fgp_module_report;
const fgp::Module fgp_module_report = {
    "report",
    fgp::report::rp_init,
    nullptr,
    fgp::report::rp_tick,
    nullptr,
    nullptr,
    nullptr,
    fgp::report::rp_dump,
    fgp::report::rp_shutdown,
};

namespace fgp {
namespace report {

namespace {
State *st_of(Ctx &ctx) {
    return module_state<State>(ctx, fgp_module_report);
}
} // namespace

void on_event(Ctx &ctx, const char *event_json) {
    if (!event_json)
        return;
    cJSON *o = cJSON_Parse(event_json);
    if (!o)
        return;
    const std::string ev = str(o, "event");
    /* Debug count for the state dump (T1.5), before the value-set check so events from before
     * the first value set are not lost. */
    State *st = st_of(ctx);
    if (st && ev == "release_all") {
        ++st->release_all;
        ++st->release_all_by_reason[str(o, "reason")];
    }
    if (!cur(ctx)) {
        cJSON_Delete(o);
        return;
    }
    if (ev == "focus") {
        bump(ctx, "focus", "moves", 1);
    } else if (ev == "nav.bump") {
        bump(ctx, "nav_bumps", "total", 1);
        bump(ctx, "nav_bumps",
             std::string(str(o, "screen")) + "/" + str(o, "node") + "/" + str(o, "dir"), 1);
    } else if (ev == "nav.fallback_used") {
        const cJSON *rung = cJSON_GetObjectItemCaseSensitive(o, "rung");
        bump(ctx, "fallback_ladder", "uses", 1);
        bump(ctx, "fallback_ladder",
             std::string(str(o, "signature")) + "/rung" +
                 std::to_string(cJSON_IsNumber(rung) ? rung->valueint : 0),
             1);
    } else if (ev == "context") {
        bump(ctx, "contexts", "changes", 1);
    } else if (ev == "release_all") {
        bump(ctx, "soft_locks", std::string("release_all.") + str(o, "reason"), 1);
        if (!std::strcmp(str(o, "reason"), "recovery_chord"))
            bump(ctx, "soft_locks", "recovery_chord", 1);
    } else if (ev == "toast") {
        bump(ctx, "toasts", "shown", 1);
    }
    cJSON_Delete(o);
}

void add(Ctx &ctx, const char *group, const char *metric, double v) {
    if (group && metric)
        bump(ctx, group, metric, v);
}

std::string json_text(Ctx &ctx, const char *reason) {
    State *st = st_of(ctx);
    if (!st)
        return std::string();
    cJSON *root = build(ctx, *st, reason, stamp(*st));
    char *s = cJSON_Print(root);
    cJSON_Delete(root);
    std::string out = s ? s : "";
    cJSON_free(s);
    return out;
}

bool write(Ctx &ctx, const char *reason, std::string *json_path, std::string *err) {
    State *st = st_of(ctx);
    if (!st) {
        *err = "no report module";
        return false;
    }
    if (ctx.user_dir.empty() || !ctx.host.write_file) {
        *err = "no user_dir or no write_file callback";
        return false;
    }
    const std::string when = stamp(*st);
    cJSON *root = build(ctx, *st, reason, when);
    char *s = cJSON_Print(root);
    const std::string md = md_summary(root);
    cJSON_Delete(root);
    std::string json = s ? std::string(s) + "\n" : std::string();
    cJSON_free(s);
    /* a free name: reports/<stamp>.json, -2, -3 ... when several land in one second */
    std::string base;
    for (int k = 1; k < 100; ++k) {
        base = when + (k > 1 ? "-" + std::to_string(k) : std::string());
        if (!ctx.host.file_mtime ||
            (ctx.host.file_mtime(ctx.host.user, ("reports/" + base + ".json").c_str()) < 0 &&
             ctx.host.file_mtime(ctx.host.user,
                                 ("fallout-gamepad-report-" + base + ".json").c_str()) < 0))
            break;
    }
    const std::string dirs[] = {"reports/" + base, "fallout-gamepad-report-" + base};
    for (const std::string &stem : dirs) {
        if (!config::write_user_file(ctx, (stem + ".json").c_str(), json))
            continue;
        config::write_user_file(ctx, (stem + ".md").c_str(), md);
        *json_path = stem + ".json";
        ++st->written;
        logf(ctx, FGP_LOG_INFO, "report: wrote %s (%s, %d value set(s))", json_path->c_str(),
             reason, static_cast<int>(st->sets.size()));
        return true;
    }
    *err = "the host could not write the report (reports/ or the user dir)";
    return false;
}

int value_sets(Ctx &ctx) {
    State *st = st_of(ctx);
    return st ? static_cast<int>(st->sets.size()) : 0;
}

void set_stamp_for_tests(Ctx &ctx, const char *stamp_text) {
    if (State *st = st_of(ctx))
        st->stamp_override = stamp_text ? stamp_text : "";
}

} // namespace report
} // namespace fgp
