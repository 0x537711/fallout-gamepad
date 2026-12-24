/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Context definitions, resolution rules and the context stack (context.h). */

#include "context/context.h"

#include "config/config.h"
#include "config/json.h"
#include "tuning/tunables.h"

#include "cJSON.h"

#include <climits>
#include <cstring>
#include <map>
#include <new>

extern const fgp::Module fgp_module_context;

namespace fgp {
namespace context {

namespace {

/* Windows read for `window` predicates (top-most first); more are ignored. */
constexpr int kMaxWindows = 64;

struct Pred {
    enum Op { All, Any, Not, Condition, Screen, Window, Cursor, Var, InMap, Always } op = Always;
    std::vector<Pred> kids;
    std::vector<std::string> strs;
    uint64_t bits = 0;        /* Condition: resolved bits */
    uint32_t cursor_mask = 0; /* Cursor: 1 << fgp_cursor_mode */
    bool flag = true;         /* InMap */
};

struct Rule {
    int context = -1;
    Pred when;
    std::string where;
};

struct State {
    std::vector<Def> defs;
    std::map<std::string, int> index;
    std::vector<Rule> rules;
    std::map<std::string, int> vars;
    std::vector<Issue> issues;
    bool need_windows = false;

    int base = -1;
    std::vector<int> overlays;
    std::vector<int> chain;
    uint32_t generation = 1;
    uint32_t data_generation = 0;
    uint64_t base_since = 0;
    uint64_t changed_tick = ~uint64_t(0);
    uint32_t cfg_gen = 0;
    bool loaded = false;
    /* Debug only (T1.5): base-context entries seen by c_tick, by id. Keyed by id so a data
     * reload, which rebuilds defs, keeps the counts. */
    std::map<std::string, uint32_t> entered;
    /* B3: FGP_N_PLAYER_TURN_BEGIN / _END seen. turn_generation changes on each one. */
    uint32_t turn_generation = 0;
    uint32_t turn_begins = 0, turn_ends = 0;
    /* F1: turn_generation as c_tick last saw it; turn changes (combat.turn <-> combat.wait) seen,
     * and the resets combat.release_on_turn_change made at a turn boundary. */
    uint32_t turn_generation_seen = 0;
    uint32_t turn_changes = 0, turn_resets = 0;
};

const std::vector<int> kNoInts;
const std::vector<Issue> kNoIssues;

State *st_of(Ctx &ctx) {
    return module_state<State>(ctx, fgp_module_context);
}

void issue(Ctx &ctx, State &st, bool error, const char *code, const char *origin,
           const std::string &path, const std::string &msg) {
    Issue is{error, code, std::string(origin) + ": " + path, msg};
    logf(ctx, error ? FGP_LOG_ERROR : FGP_LOG_WARN, "contexts: %s: %s [%s]", is.where.c_str(),
         msg.c_str(), code);
    st.issues.push_back(is);
}

bool read_strings(const cJSON *v, std::vector<std::string> *out) {
    out->clear();
    if (cJSON_IsString(v)) {
        out->push_back(v->valuestring);
        return true;
    }
    if (!cJSON_IsArray(v) || cJSON_GetArraySize(v) == 0)
        return false;
    for (const cJSON *e = v->child; e; e = e->next) {
        if (!cJSON_IsString(e))
            return false;
        out->push_back(e->valuestring);
    }
    return true;
}

bool parse_cursor(const char *s, int *mode) {
    static const struct {
        const char *name;
        int mode;
    } kModes[] = {{"arrow", FGP_CURSOR_ARROW},
                  {"move", FGP_CURSOR_MOVE},
                  {"crosshair", FGP_CURSOR_CROSSHAIR},
                  {"use", FGP_CURSOR_USE},
                  {"other", FGP_CURSOR_OTHER}};
    for (const auto &m : kModes) {
        if (std::strcmp(s, m.name) == 0) {
            *mode = m.mode;
            return true;
        }
    }
    return false;
}

/* Parse a predicate; false (after an issue) when malformed. */
bool parse_pred(Ctx &ctx, State &st, const char *origin, const std::string &path, const cJSON *v,
                Pred *p) {
    if (!cJSON_IsObject(v) || !v->child || v->child->next) {
        issue(ctx, st, true, "ctx.bad_rule", origin, path,
              "a predicate is an object with exactly one member");
        return false;
    }
    const cJSON *m = v->child;
    const char *k = m->string;
    std::string mp = json::member(path, k);
    if (!std::strcmp(k, "all") || !std::strcmp(k, "any")) {
        p->op = k[1] == 'l' ? Pred::All : Pred::Any;
        if (!cJSON_IsArray(m) || cJSON_GetArraySize(m) == 0) {
            issue(ctx, st, true, "ctx.bad_rule", origin, mp, "expected a non-empty array");
            return false;
        }
        int i = 0;
        for (const cJSON *e = m->child; e; e = e->next, ++i) {
            Pred kid;
            if (!parse_pred(ctx, st, origin, json::index(mp, i), e, &kid))
                return false;
            p->kids.push_back(kid);
        }
        return true;
    }
    if (!std::strcmp(k, "not")) {
        p->op = Pred::Not;
        Pred kid;
        if (!parse_pred(ctx, st, origin, mp, m, &kid))
            return false;
        p->kids.push_back(kid);
        return true;
    }
    if (!std::strcmp(k, "in_map") || !std::strcmp(k, "always")) {
        if (!cJSON_IsBool(m)) {
            issue(ctx, st, true, "ctx.bad_rule", origin, mp, "expected true or false");
            return false;
        }
        p->op = k[0] == 'i' ? Pred::InMap : Pred::Always;
        p->flag = cJSON_IsTrue(m);
        return true;
    }
    static const struct {
        const char *name;
        Pred::Op op;
    } kLeaves[] = {{"condition", Pred::Condition},
                   {"screen", Pred::Screen},
                   {"window", Pred::Window},
                   {"cursor", Pred::Cursor},
                   {"var", Pred::Var}};
    for (const auto &l : kLeaves) {
        if (std::strcmp(k, l.name) != 0)
            continue;
        p->op = l.op;
        if (!read_strings(m, &p->strs)) {
            issue(ctx, st, true, "ctx.bad_rule", origin, mp,
                  "expected a string or a non-empty array of strings");
            return false;
        }
        if (l.op == Pred::Window)
            st.need_windows = true;
        if (l.op == Pred::Cursor) {
            for (size_t i = 0; i < p->strs.size(); ++i) {
                int mode = 0;
                if (!parse_cursor(p->strs[i].c_str(), &mode)) {
                    issue(ctx, st, true, "ctx.bad_rule", origin, json::index(mp, int(i)),
                          "unknown cursor mode '" + p->strs[i] +
                              "' (arrow, move, crosshair, use, other)");
                    return false;
                }
                p->cursor_mask |= 1u << mode;
            }
        }
        if (l.op == Pred::Condition) {
            for (const std::string &name : p->strs) {
                uint64_t bit = 0;
                if (condition_bit(ctx, name.c_str(), &bit))
                    p->bits |= bit;
                else
                    issue(ctx, st, false, "ctx.unknown_condition", origin, mp,
                          "condition '" + name +
                              "' is not registered by the host; it never matches");
            }
        }
        return true;
    }
    issue(ctx, st, true, "ctx.bad_rule", origin, mp, std::string("unknown predicate '") + k + "'");
    return false;
}

void upsert_context(Ctx &ctx, State &st, const char *origin, const std::string &path,
                    const cJSON *o) {
    if (!cJSON_IsObject(o)) {
        issue(ctx, st, true, "ctx.bad_context", origin, path, "expected an object");
        return;
    }
    const cJSON *id = cJSON_GetObjectItemCaseSensitive(o, "id");
    if (!cJSON_IsString(id) || !*id->valuestring) {
        issue(ctx, st, true, "ctx.bad_context", origin, json::member(path, "id"),
              "missing or not a string");
        return;
    }
    auto it = st.index.find(id->valuestring);
    Def *d;
    if (it == st.index.end()) {
        st.index[id->valuestring] = int(st.defs.size());
        st.defs.push_back(Def());
        d = &st.defs.back();
        d->id = id->valuestring;
    } else {
        d = &st.defs[size_t(it->second)];
    }
    d->origin = origin;
    for (const cJSON *m = o->child; m; m = m->next) {
        const char *k = m->string;
        std::string mp = json::member(path, k);
        if (!std::strcmp(k, "id")) {
            continue;
        } else if (!std::strcmp(k, "parent") && cJSON_IsString(m)) {
            d->parent = m->valuestring;
        } else if (!std::strcmp(k, "overlay") && cJSON_IsBool(m)) {
            d->overlay = cJSON_IsTrue(m);
        } else if (!std::strcmp(k, "pushed_by") && cJSON_IsArray(m)) {
            if (!read_strings(m, &d->pushed_by) && cJSON_GetArraySize(m) != 0)
                issue(ctx, st, true, "ctx.bad_context", origin, mp, "expected strings");
        } else if (!std::strcmp(k, "requires") && cJSON_IsArray(m)) {
            d->has_requires = true;
            if (!read_strings(m, &d->required) && cJSON_GetArraySize(m) != 0)
                issue(ctx, st, true, "ctx.bad_context", origin, mp, "expected strings");
        } else if (!std::strcmp(k, "entry_guard") && cJSON_IsString(m)) {
            d->entry_guard = m->valuestring;
        } else if (!std::strcmp(k, "doc") && cJSON_IsString(m)) {
            d->doc = m->valuestring;
        } else {
            issue(ctx, st, true, "ctx.bad_context", origin, mp, "unknown member or wrong type");
        }
    }
}

void load(Ctx &ctx, State &st) {
    st.defs.clear();
    st.index.clear();
    st.rules.clear();
    st.issues.clear();
    st.need_windows = false;
    const std::vector<config::Doc> &docs = config::docs(ctx);

    for (const config::Doc &doc : docs) {
        const cJSON *arr = cJSON_GetObjectItemCaseSensitive(doc.root, "contexts");
        if (!arr)
            continue;
        if (!cJSON_IsArray(arr)) {
            issue(ctx, st, true, "ctx.bad_context", doc.origin.c_str(), "$.contexts",
                  "expected an array");
            continue;
        }
        int i = 0;
        for (const cJSON *e = arr->child; e; e = e->next, ++i)
            upsert_context(ctx, st, doc.origin.c_str(), json::index("$.contexts", i), e);
    }

    /* parents, cycles, guards */
    for (Def &d : st.defs) {
        d.parent_index = -1;
        if (!d.parent.empty()) {
            auto it = st.index.find(d.parent);
            if (it == st.index.end())
                issue(ctx, st, true, "ctx.unknown_parent", d.origin.c_str(), "$.contexts",
                      "context '" + d.id + "': unknown parent '" + d.parent + "'");
            else
                d.parent_index = it->second;
        }
        if (!d.entry_guard.empty() && tunables::find(ctx, d.entry_guard.c_str()) < 0)
            issue(ctx, st, true, "ctx.unknown_tunable", d.origin.c_str(), "$.contexts",
                  "context '" + d.id + "': entry_guard '" + d.entry_guard + "' is not a tunable");
        if (!d.pushed_by.empty() && !d.overlay)
            issue(ctx, st, false, "ctx.pushed_not_overlay", d.origin.c_str(), "$.contexts",
                  "context '" + d.id + "' has pushed_by but is not an overlay; ignored");
    }
    for (size_t i = 0; i < st.defs.size(); ++i) {
        int p = st.defs[i].parent_index;
        for (size_t steps = 0; p >= 0; ++steps) {
            if (p == int(i) || steps > st.defs.size()) {
                issue(ctx, st, true, "ctx.cycle", st.defs[i].origin.c_str(), "$.contexts",
                      "context '" + st.defs[i].id + "': parent chain has a cycle");
                st.defs[i].parent_index = -1;
                break;
            }
            p = st.defs[size_t(p)].parent_index;
        }
    }

    /* rules: higher layers first, each document in its own order */
    for (size_t di = docs.size(); di-- > 0;) {
        const config::Doc &doc = docs[di];
        const cJSON *arr = cJSON_GetObjectItemCaseSensitive(doc.root, "rules");
        if (!arr)
            continue;
        const char *origin = doc.origin.c_str();
        if (!cJSON_IsArray(arr)) {
            issue(ctx, st, true, "ctx.bad_rule", origin, "$.rules", "expected an array");
            continue;
        }
        int i = 0;
        for (const cJSON *e = arr->child; e; e = e->next, ++i) {
            std::string path = json::index("$.rules", i);
            const cJSON *c = cJSON_GetObjectItemCaseSensitive(e, "context");
            const cJSON *w = cJSON_GetObjectItemCaseSensitive(e, "when");
            if (!cJSON_IsString(c) || !w) {
                issue(ctx, st, true, "ctx.bad_rule", origin, path,
                      "a rule needs \"context\" and \"when\"");
                continue;
            }
            Rule r;
            r.where = std::string(origin) + ": " + path;
            auto it = st.index.find(c->valuestring);
            if (it == st.index.end()) {
                issue(ctx, st, true, "ctx.unknown_context", origin, json::member(path, "context"),
                      std::string("unknown context '") + c->valuestring + "'");
                continue;
            }
            if (st.defs[size_t(it->second)].overlay) {
                issue(ctx, st, true, "ctx.rule_overlay", origin, json::member(path, "context"),
                      std::string("'") + c->valuestring +
                          "' is an overlay; overlays are pushed, not resolved");
                continue;
            }
            r.context = it->second;
            if (!parse_pred(ctx, st, origin, json::member(path, "when"), w, &r.when))
                continue;
            st.rules.push_back(r);
        }
    }
    if (st.defs.empty())
        logf(ctx, FGP_LOG_WARN, "contexts: no context definitions loaded");
    st.loaded = true;
    ++st.data_generation;
}

bool has(const std::vector<std::string> &v, const char *s) {
    for (const std::string &x : v)
        if (x == "*" ? (s && *s) : (s && x == s))
            return true;
    return false;
}

struct Env {
    Ctx *ctx;
    State *st;
    const fgp_host_state *hs;
    bool windows_read;
    const char *top_window_tag;
};

const char *top_window(Env &env) {
    if (env.windows_read)
        return env.top_window_tag;
    env.windows_read = true;
    env.top_window_tag = nullptr;
    Ctx &ctx = *env.ctx;
    if (!ctx.host.enum_windows)
        return nullptr;
    static thread_local fgp_ui_window wins[kMaxWindows];
    int n = ctx.host.enum_windows(ctx.host.user, wins, kMaxWindows);
    if (n > kMaxWindows)
        n = kMaxWindows;
    const fgp_ui_window *best = nullptr;
    for (int i = 0; i < n; ++i)
        if (!(wins[i].flags & FGP_WIN_HIDDEN) && (!best || wins[i].z < best->z))
            best = &wins[i];
    env.top_window_tag = best ? best->tag : nullptr;
    return env.top_window_tag;
}

bool eval(Env &env, const Pred &p) {
    switch (p.op) {
    case Pred::All:
        for (const Pred &k : p.kids)
            if (!eval(env, k))
                return false;
        return true;
    case Pred::Any:
        for (const Pred &k : p.kids)
            if (eval(env, k))
                return true;
        return false;
    case Pred::Not:
        return !eval(env, p.kids[0]);
    case Pred::Condition:
        return (env.hs->conditions & p.bits) != 0;
    case Pred::Screen:
        return has(p.strs, env.hs->screen_tag);
    case Pred::Window:
        return has(p.strs, top_window(env));
    case Pred::Cursor:
        return env.hs->cursor_mode >= 0 && env.hs->cursor_mode < int(sizeof(uint32_t) * CHAR_BIT) &&
               (p.cursor_mask & (1u << env.hs->cursor_mode)) != 0;
    case Pred::Var:
        for (const std::string &v : p.strs) {
            auto it = env.st->vars.find(v);
            if (it != env.st->vars.end() && it->second != 0)
                return true;
        }
        return false;
    case Pred::InMap:
        return (env.hs->player_tile >= 0) == p.flag;
    case Pred::Always:
        return p.flag;
    }
    return false;
}

int resolve_in(Ctx &ctx, State &st, const fgp_host_state &hs) {
    Env env{&ctx, &st, &hs, false, nullptr};
    for (const Rule &r : st.rules)
        if (eval(env, r.when))
            return r.context;
    return -1;
}

void append_ancestors(State &st, int c, std::vector<int> &out) {
    for (size_t steps = 0; c >= 0 && steps <= st.defs.size(); ++steps) {
        bool dup = false;
        for (int x : out)
            dup = dup || x == c;
        if (!dup)
            out.push_back(c);
        c = st.defs[size_t(c)].parent_index;
    }
}

void rebuild_chain(State &st) {
    std::vector<int> chain;
    bool reached_base = true;
    for (size_t i = st.overlays.size(); i-- > 0;) {
        int o = st.overlays[i];
        const Def &d = st.defs[size_t(o)];
        if (d.parent_index >= 0) {
            append_ancestors(st, o, chain); /* replaces everything below */
            reached_base = false;
            break;
        }
        chain.push_back(o);
    }
    if (reached_base && st.base >= 0)
        append_ancestors(st, st.base, chain);
    if (chain != st.chain) {
        st.chain.swap(chain);
        ++st.generation;
    }
}

void emit_change(Ctx &ctx, State &st) {
    cJSON *o = cJSON_CreateObject();
    if (!o)
        return;
    cJSON_AddStringToObject(o, "event", "context");
    cJSON_AddStringToObject(o, "context", st.base >= 0 ? st.defs[size_t(st.base)].id.c_str() : "");
    cJSON *arr = cJSON_AddArrayToObject(o, "chain");
    for (int c : st.chain)
        cJSON_AddItemToArray(arr, cJSON_CreateString(st.defs[size_t(c)].id.c_str()));
    char *s = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    if (s) {
        emit_event(ctx, s);
        cJSON_free(s);
    }
}

void ensure_loaded(Ctx &ctx, State &st) {
    uint32_t g = config::generation(ctx);
    if (st.loaded && g == st.cfg_gen)
        return;
    st.cfg_gen = g;
    load(ctx, st);
    st.overlays.clear();
    if (st.base >= int(st.defs.size()))
        st.base = -1;
    rebuild_chain(st);
}

/* ---- module hooks ---- */

bool c_init(Ctx &ctx, void **out) {
    State *st = new (std::nothrow) State();
    if (!st)
        return fail(ctx, FGP_E_NO_MEMORY, "contexts: out of memory"), false;
    *out = st;
    return true;
}

void c_start(Ctx &ctx, void *p) {
    ensure_loaded(ctx, *static_cast<State *>(p));
}

bool is_id(const State &st, int c, const char *id) {
    return c >= 0 && c < int(st.defs.size()) && st.defs[size_t(c)].id == id;
}

/* F1: the player's turn ending or starting, seen by ticks on both sides (the host ticks during
   the other combatants' turns). */
bool is_turn_change(const State &st, int from, int to) {
    return (is_id(st, from, "combat.turn") && is_id(st, to, "combat.wait")) ||
           (is_id(st, from, "combat.wait") && is_id(st, to, "combat.turn"));
}

void c_tick(Ctx &ctx, void *p, uint64_t now_us) {
    State &st = *static_cast<State *>(p);
    ensure_loaded(ctx, st);
    const bool release = tunables::get(ctx, "combat.release_on_turn_change", 0) != 0;
    int b = resolve_in(ctx, st, ctx.host_state);
    const bool changed = b != st.base;
    if (changed) {
        int old = st.base;
        /* A turn change keeps everything held, as a turn with no tick in between always did,
           unless combat.release_on_turn_change asks for the release. */
        const bool turn_change = is_turn_change(st, old, b);
        const bool keep = turn_change && !release;
        st.base = b;
        st.base_since = now_us;
        st.changed_tick = ctx.tick_count;
        if (!keep)
            st.overlays.clear();
        rebuild_chain(st);
        if (b >= 0) /* the first resolution counts too */
            ++st.entered[st.defs[size_t(b)].id];
        logf(ctx, FGP_LOG_DEBUG, "contexts: %s -> %s",
             old >= 0 ? st.defs[size_t(old)].id.c_str() : "(none)",
             b >= 0 ? st.defs[size_t(b)].id.c_str() : "(none)");
        emit_change(ctx, st);
        if (turn_change)
            ++st.turn_changes;
        if (old >= 0 && !turn_change) /* the very first resolution is not a change */
            reset_all(ctx, ResetReason::ContextChange);
        else if (turn_change && release) {
            ++st.turn_resets;
            reset_all(ctx, ResetReason::TurnBoundary);
        }
    }
    /* B3: a boundary the host reported with no tick in the other turns (they never animated, or
       the host does not tick there): with the release asked for, release once, as a turn change
       would have. */
    const bool reported = st.turn_generation != st.turn_generation_seen;
    st.turn_generation_seen = st.turn_generation;
    if (reported && !changed && release && is_id(st, st.base, "combat.turn")) {
        ++st.turn_resets;
        if (!st.overlays.empty()) {
            st.overlays.clear();
            rebuild_chain(st);
        }
        reset_all(ctx, ResetReason::TurnBoundary);
    }
}

void c_notify(Ctx &, void *p, fgp_notify_kind kind, int32_t, const fgp_rect *) {
    State &st = *static_cast<State *>(p);
    if (kind == FGP_N_PLAYER_TURN_BEGIN)
        ++st.turn_begins;
    else if (kind == FGP_N_PLAYER_TURN_END)
        ++st.turn_ends;
    else
        return;
    ++st.turn_generation;
}

void c_reset(Ctx &, void *p, ResetReason) {
    State &st = *static_cast<State *>(p);
    if (st.overlays.empty())
        return;
    st.overlays.clear();
    rebuild_chain(st);
}

void c_dump(Ctx &, void *p, cJSON *obj) {
    State &st = *static_cast<State *>(p);
    cJSON_AddStringToObject(obj, "base", st.base >= 0 ? st.defs[size_t(st.base)].id.c_str() : "");
    cJSON_AddStringToObject(obj, "active",
                            st.chain.empty() ? "" : st.defs[size_t(st.chain[0])].id.c_str());
    cJSON *chain = cJSON_AddArrayToObject(obj, "chain");
    for (int c : st.chain)
        cJSON_AddItemToArray(chain, cJSON_CreateString(st.defs[size_t(c)].id.c_str()));
    cJSON *ov = cJSON_AddArrayToObject(obj, "overlays");
    for (int c : st.overlays)
        cJSON_AddItemToArray(ov, cJSON_CreateString(st.defs[size_t(c)].id.c_str()));
    cJSON *vars = cJSON_AddObjectToObject(obj, "vars");
    for (const auto &v : st.vars)
        cJSON_AddNumberToObject(vars, v.first.c_str(), v.second);
    cJSON_AddNumberToObject(obj, "since_us", double(st.base_since));
    cJSON_AddNumberToObject(obj, "issues", double(st.issues.size()));
    cJSON *entered = cJSON_AddObjectToObject(obj, "entered");
    for (const auto &e : st.entered)
        if (e.second)
            cJSON_AddNumberToObject(entered, e.first.c_str(), double(e.second));
    cJSON *turns = cJSON_AddObjectToObject(obj, "turn_notify");
    cJSON_AddNumberToObject(turns, "begin", double(st.turn_begins));
    cJSON_AddNumberToObject(turns, "end", double(st.turn_ends));
    cJSON_AddNumberToObject(turns, "generation", double(st.turn_generation));
    cJSON_AddNumberToObject(turns, "changes", double(st.turn_changes));
    cJSON_AddNumberToObject(turns, "resets", double(st.turn_resets));
}

void c_shutdown(Ctx &, void *p) {
    delete static_cast<State *>(p);
}

} // namespace

int count(Ctx &ctx) {
    State *st = st_of(ctx);
    return st ? int(st->defs.size()) : 0;
}

const Def *def(Ctx &ctx, int i) {
    State *st = st_of(ctx);
    return st && i >= 0 && i < int(st->defs.size()) ? &st->defs[size_t(i)] : nullptr;
}

int find(Ctx &ctx, const char *id) {
    State *st = st_of(ctx);
    if (!st || !id)
        return -1;
    auto it = st->index.find(id);
    return it == st->index.end() ? -1 : it->second;
}

bool resolvable(Ctx &ctx, int i) {
    State *st = st_of(ctx);
    if (!st)
        return false;
    for (const Rule &r : st->rules)
        if (r.context == i)
            return true;
    return false;
}

const char *id_of(Ctx &ctx, int i) {
    const Def *d = def(ctx, i);
    return d ? d->id.c_str() : "";
}

const std::vector<int> &chain(Ctx &ctx) {
    State *st = st_of(ctx);
    return st ? st->chain : kNoInts;
}

int base(Ctx &ctx) {
    State *st = st_of(ctx);
    return st ? st->base : -1;
}

int top(Ctx &ctx) {
    State *st = st_of(ctx);
    return st && !st->chain.empty() ? st->chain[0] : -1;
}

uint32_t generation(Ctx &ctx) {
    State *st = st_of(ctx);
    return st ? st->generation : 0;
}

uint32_t data_generation(Ctx &ctx) {
    State *st = st_of(ctx);
    return st ? st->data_generation : 0;
}

uint32_t turn_generation(Ctx &ctx) {
    State *st = st_of(ctx);
    return st ? st->turn_generation : 0;
}

uint64_t base_since(Ctx &ctx) {
    State *st = st_of(ctx);
    return st ? st->base_since : 0;
}

bool base_changed_this_tick(Ctx &ctx) {
    State *st = st_of(ctx);
    return st && st->changed_tick == ctx.tick_count;
}

bool push(Ctx &ctx, int i) {
    State *st = st_of(ctx);
    if (!st || i < 0 || i >= int(st->defs.size()))
        return false;
    for (int o : st->overlays)
        if (o == i)
            return true;
    st->overlays.push_back(i);
    rebuild_chain(*st);
    return true;
}

bool pop(Ctx &ctx, int i) {
    State *st = st_of(ctx);
    if (!st)
        return false;
    for (size_t k = 0; k < st->overlays.size(); ++k) {
        if (st->overlays[k] == i) {
            st->overlays.erase(st->overlays.begin() + std::ptrdiff_t(k));
            rebuild_chain(*st);
            return true;
        }
    }
    return false;
}

const std::vector<int> &overlays(Ctx &ctx) {
    State *st = st_of(ctx);
    return st ? st->overlays : kNoInts;
}

void set_var(Ctx &ctx, const char *name, int value) {
    State *st = st_of(ctx);
    if (st && name)
        st->vars[name] = value;
}

int var(Ctx &ctx, const char *name) {
    State *st = st_of(ctx);
    if (!st || !name)
        return 0;
    auto it = st->vars.find(name);
    return it == st->vars.end() ? 0 : it->second;
}

int resolve(Ctx &ctx, const fgp_host_state &hs) {
    State *st = st_of(ctx);
    if (!st)
        return -1;
    ensure_loaded(ctx, *st);
    return resolve_in(ctx, *st, hs);
}

void reload(Ctx &ctx) {
    State *st = st_of(ctx);
    if (!st)
        return;
    st->loaded = false;
    ensure_loaded(ctx, *st);
}

const std::vector<Issue> &issues(Ctx &ctx) {
    State *st = st_of(ctx);
    return st ? st->issues : kNoIssues;
}

} // namespace context
} // namespace fgp

extern const fgp::Module fgp_module_context = {
    "context",
    fgp::context::c_init,
    fgp::context::c_start,
    fgp::context::c_tick,
    fgp::context::c_notify,
    nullptr,
    fgp::context::c_reset,
    fgp::context::c_dump,
    fgp::context::c_shutdown,
};
