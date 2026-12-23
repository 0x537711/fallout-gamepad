/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#include "focus/validate.h"

#include "config/json.h"

#include "cJSON.h"

#include <algorithm>
#include <cctype>
#include <climits>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <deque>
#include <functional>
#include <set>

namespace fgp {
namespace focus {

/* ---- findings ---------------------------------------------------------------------------- */

namespace {

const char *const kCheckNames[kCheckCount] = {"schema",
                                              "unknown_ref",
                                              "missing_direction",
                                              "unresolvable_name",
                                              "unreachable",
                                              "dpad_only",
                                              "adjuster_trap",
                                              "no_back",
                                              "edge_misuse",
                                              "list_empty_fallback",
                                              "fallback_chain",
                                              "duplicate_binding",
                                              "coverage",
                                              "ignore_reason",
                                              "glyph_missing",
                                              "hint_unbound",
                                              "action_unhinted",
                                              "ifacebar_coverage",
                                              "stick_click",
                                              "profile_drift",
                                              "unknown_context",
                                              "snapshot_mismatch",
                                              "data",
                                              "asymmetric",
                                              "geometry",
                                              "reach_budget",
                                              "check_skipped",
                                              "no_snapshot",
                                              "snapshot_unmatched",
                                              "node_unresolved",
                                              "node_unresolved_live",
                                              "key_unresolved",
                                              "adjuster_step",
                                              "text_field_osk",
                                              "computed_ring",
                                              "list_true_end",
                                              "glyph_unbound",
                                              "glyph_art",
                                              "hint_label",
                                              "hint_overflow",
                                              "shortcut_badge",
                                              "badge_overlap"};

std::string fmt(const char *f, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 1, 2)))
#endif
    ;

std::string fmt(const char *f, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, f);
    std::vsnprintf(buf, sizeof buf, f, ap);
    va_end(ap);
    return buf;
}

std::string node_path(const Node &n, const char *suffix = nullptr) {
    std::string p = n.path.empty() ? json::member("$.nodes", n.id.c_str()) : n.path;
    if (suffix)
        p += suffix;
    return p;
}

} // namespace

const char *check_name(Check c) {
    int i = static_cast<int>(c);
    return i >= 0 && i < kCheckCount ? kCheckNames[i] : "?";
}

Severity check_severity(Check c) {
    const int i = static_cast<int>(c);
    if (i >= static_cast<int>(Check::Asymmetric) && i <= static_cast<int>(Check::KeyUnresolved))
        return Severity::Warning;
    return c == Check::ListTrueEnd ? Severity::Warning : Severity::Error;
}

std::string Finding::str() const {
    std::string s = severity() == Severity::Error ? "error[" : "warning[";
    s += check_name(check);
    s += "]";
    if (!profile.empty() || !screen.empty())
        s += " " + profile + (screen.empty() ? "" : "/" + screen);
    s += ":";
    if (!origin.empty())
        s += " " + origin + ":";
    if (!path.empty())
        s += " " + path + ":";
    return s + " " + message;
}

void Report::add(Check c, const std::string &profile, const std::string &screen,
                 const std::string &origin, const std::string &path, const std::string &message) {
    findings.push_back(Finding{c, profile, screen, origin, path, message});
}

int Report::errors() const {
    int n = 0;
    for (const Finding &f : findings)
        n += f.severity() == Severity::Error;
    return n;
}

int Report::warnings() const {
    return static_cast<int>(findings.size()) - errors();
}

bool Report::has(Check c) const {
    for (const Finding &f : findings)
        if (f.check == c)
            return true;
    return false;
}

std::string Report::text() const {
    std::string s;
    for (int pass = 0; pass < 2; ++pass)
        for (const Finding &f : findings)
            if ((f.severity() == Severity::Error) == (pass == 0))
                s += f.str() + "\n";
    s += fmt("fgp-validate: %d error(s), %d warning(s)\n", errors(), warnings());
    return s;
}

std::string Report::json() const {
    cJSON *root = cJSON_CreateObject();
    cJSON_AddBoolToObject(root, "ok", errors() == 0);
    cJSON_AddNumberToObject(root, "errors", errors());
    cJSON_AddNumberToObject(root, "warnings", warnings());
    cJSON *arr = cJSON_AddArrayToObject(root, "findings");
    for (const Finding &f : findings) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "code", check_name(f.check));
        cJSON_AddStringToObject(o, "severity",
                                f.severity() == Severity::Error ? "error" : "warning");
        cJSON_AddStringToObject(o, "profile", f.profile.c_str());
        cJSON_AddStringToObject(o, "screen", f.screen.c_str());
        cJSON_AddStringToObject(o, "origin", f.origin.c_str());
        cJSON_AddStringToObject(o, "path", f.path.c_str());
        cJSON_AddStringToObject(o, "message", f.message.c_str());
        cJSON_AddItemToArray(arr, o);
    }
    char *p = cJSON_Print(root);
    cJSON_Delete(root);
    std::string s = p ? p : "";
    cJSON_free(p);
    return s + "\n";
}

/* ---- compiler diagnostics ---------------------------------------------------------------- */

namespace {

bool ends_with(const std::string &s, const char *suffix) {
    size_t n = std::strlen(suffix);
    return s.size() >= n && s.compare(s.size() - n, n, suffix) == 0;
}

bool starts_with(const std::string &s, const char *prefix) {
    return s.compare(0, std::strlen(prefix), prefix) == 0;
}

/* "screens/fo2/mainmenu.json" -> "mainmenu" */
std::string screen_of_origin(const std::string &origin) {
    size_t slash = origin.find_last_of('/');
    std::string base = slash == std::string::npos ? origin : origin.substr(slash + 1);
    if (ends_with(base, ".json"))
        base.resize(base.size() - 5);
    return base;
}

} // namespace

void report_compile_diags(const std::vector<Diag> &diags, const std::string &profile, Report *out) {
    for (const Diag &d : diags) {
        Check c = Check::Schema;
        switch (d.code) {
        case DiagCode::UnknownRef:
        case DiagCode::WrongRefKind:
            c = Check::UnknownRef;
            break;
        case DiagCode::MissingDirection:
            c = Check::MissingDirection;
            break;
        case DiagCode::UnknownCondition:
        case DiagCode::UnknownKeyName:
            c = Check::UnresolvableName;
            break;
        case DiagCode::Missing:
            if (starts_with(d.path, "$.ignore[") && ends_with(d.path, ".reason"))
                c = Check::IgnoreReason;
            else if (d.path.find(".glyph") != std::string::npos)
                c = Check::GlyphMissing;
            break;
        default:
            break;
        }
        out->add(c, profile, screen_of_origin(d.origin), d.origin, d.path, d.message);
    }
}

/* ---- binding model ----------------------------------------------------------------------- */

const ContextDef *BindingData::find(const std::string &name) const {
    for (const ContextDef &c : contexts)
        if (c.name == name)
            return &c;
    return nullptr;
}

std::string BindingData::stick_role(const std::string &ctx, bool right) const {
    std::string name = ctx;
    for (size_t guard = 0; guard <= contexts.size() && !name.empty(); ++guard) {
        const ContextDef *c = find(name);
        if (!c)
            break;
        const std::string &r = right ? c->rs : c->ls;
        if (!r.empty())
            return r;
        name = c->parent;
    }
    return std::string();
}

bool BindingData::bound(const std::string &ctx, const std::string &action, bool *pending) const {
    if (pending)
        *pending = false;
    bool any_pending = false;
    std::string name = ctx;
    for (size_t guard = 0; guard <= contexts.size() && !name.empty(); ++guard) {
        const ContextDef *c = find(name);
        if (!c)
            break;
        for (const BoundAction &b : c->bindings) {
            if (b.action != action)
                continue;
            if (!b.pending)
                return true;
            any_pending = true;
        }
        name = c->parent;
    }
    if (pending)
        *pending = any_pending;
    return any_pending;
}

std::vector<std::string> BindingData::inputs_for(const std::string &ctx,
                                                 const std::string &action) const {
    std::vector<std::string> out, hidden;
    std::string name = ctx;
    for (size_t guard = 0; guard <= contexts.size() && !name.empty(); ++guard) {
        const ContextDef *c = find(name);
        if (!c)
            break;
        std::vector<std::string> here;
        for (const BoundAction &b : c->bindings) {
            if (std::find(hidden.begin(), hidden.end(), b.gesture) != hidden.end())
                continue;
            if (b.action == action && std::find(out.begin(), out.end(), b.gesture) == out.end())
                out.push_back(b.gesture);
            here.push_back(b.gesture);
        }
        hidden.insert(hidden.end(), here.begin(), here.end());
        name = c->parent;
    }
    return out;
}

namespace {

ContextDef &context_slot(BindingData *bd, const std::string &name, const std::string &origin) {
    for (ContextDef &c : bd->contexts)
        if (c.name == name)
            return c;
    bd->contexts.push_back(ContextDef());
    bd->contexts.back().name = name;
    bd->contexts.back().origin = origin;
    return bd->contexts.back();
}

cJSON *parse_doc(const char *text, size_t len, const std::string &origin, Report *out) {
    std::string err;
    cJSON *root = json::parse(text, len, origin.c_str(), &err);
    if (!root) {
        out->add(Check::Data, "", "", origin, "$", err);
        return nullptr;
    }
    if (!cJSON_IsObject(root)) {
        out->add(Check::Data, "", "", origin, "$", "expected an object");
        cJSON_Delete(root);
        return nullptr;
    }
    return root;
}

void read_context(BindingData *bd, const char *name, const cJSON *v, const std::string &origin,
                  const std::string &path, Report *out) {
    ContextDef &c = context_slot(bd, name, origin);
    c.origin = origin;
    c.declared = true;
    if (!cJSON_IsObject(v)) {
        out->add(Check::Data, "", "", origin, path, "expected a context object");
        return;
    }
    const cJSON *p = cJSON_GetObjectItemCaseSensitive(v, "parent");
    if (cJSON_IsString(p))
        c.parent = p->valuestring;
    const cJSON *st = cJSON_GetObjectItemCaseSensitive(v, "sticks");
    if (cJSON_IsObject(st)) {
        const cJSON *ls = cJSON_GetObjectItemCaseSensitive(st, "ls");
        const cJSON *rs = cJSON_GetObjectItemCaseSensitive(st, "rs");
        if (cJSON_IsString(ls))
            c.ls = ls->valuestring;
        if (cJSON_IsString(rs))
            c.rs = rs->valuestring;
    }
}

} // namespace

bool load_contexts(BindingData *bd, const char *text, size_t len, const std::string &origin,
                   Report *out) {
    cJSON *root = parse_doc(text, len, origin, out);
    if (!root)
        return false;
    const cJSON *cs = cJSON_GetObjectItemCaseSensitive(root, "contexts");
    bool ok = true;
    if (cJSON_IsObject(cs)) {
        for (const cJSON *m = cs->child; m; m = m->next)
            if (m->string[0] != '_' && std::strcmp(m->string, "$comment") != 0)
                read_context(bd, m->string, m, origin, json::member("$.contexts", m->string), out);
    } else if (cJSON_IsArray(cs)) {
        int i = 0;
        for (const cJSON *m = cs->child; m; m = m->next, ++i) {
            std::string path = json::index("$.contexts", i);
            const cJSON *id = cJSON_GetObjectItemCaseSensitive(m, "id");
            if (!cJSON_IsString(id))
                id = cJSON_GetObjectItemCaseSensitive(m, "name");
            if (!cJSON_IsString(id)) {
                out->add(Check::Data, "", "", origin, path, "a context needs an id");
                ok = false;
                continue;
            }
            read_context(bd, id->valuestring, m, origin, path, out);
        }
    } else {
        out->add(Check::Data, "", "", origin, "$.contexts", "expected an object or array");
        ok = false;
    }
    cJSON_Delete(root);
    bd->contexts_loaded = bd->contexts_loaded || ok;
    return ok;
}

namespace {

const char *const kSlotKeys[] = {"press", "tap", "hold", "hold_confirm", "wheel", "held"};

/* Collect the actions of one input entry (L06 shape: an action string, "none", an array (a
 * sequence) or an object of gesture slots, with optional variants). */
void entry_actions(const cJSON *v, bool pending, std::vector<std::string> *acts, bool *pend,
                   bool *none) {
    if (cJSON_IsString(v)) {
        if (!std::strcmp(v->valuestring, "none"))
            *none = true;
        else
            acts->push_back(v->valuestring);
        return;
    }
    if (cJSON_IsArray(v)) {
        std::string seq = "seq:[";
        for (const cJSON *e = v->child; e; e = e->next)
            if (cJSON_IsString(e))
                seq += std::string(e == v->child ? "" : ",") + e->valuestring;
        acts->push_back(seq + "]");
        return;
    }
    if (!cJSON_IsObject(v))
        return;
    if (cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(v, "pending")))
        pending = true;
    *pend = *pend || pending;
    for (const char *k : kSlotKeys)
        if (const cJSON *a = cJSON_GetObjectItemCaseSensitive(v, k))
            entry_actions(a, pending, acts, pend, none);
    const cJSON *var = cJSON_GetObjectItemCaseSensitive(v, "variants");
    for (const cJSON *m = cJSON_IsObject(var) ? var->child : nullptr; m; m = m->next)
        if (cJSON_IsObject(m))
            entry_actions(m, pending, acts, pend, none);
}

} // namespace

bool load_bindings(BindingData *bd, const char *text, size_t len, const std::string &origin,
                   Report *out) {
    cJSON *root = parse_doc(text, len, origin, out);
    if (!root)
        return false;
    bool ok = true;
    const cJSON *cs = cJSON_GetObjectItemCaseSensitive(root, "contexts");
    if (cs && !cJSON_IsObject(cs)) {
        out->add(Check::Data, "", "", origin, "$.contexts", "expected an object of contexts");
        ok = false;
    } else if (cs) {
        for (const cJSON *ctx = cs->child; ctx; ctx = ctx->next) {
            if (ctx->string[0] == '_' || !std::strcmp(ctx->string, "$comment"))
                continue;
            std::string cpath = json::member("$.contexts", ctx->string);
            if (!cJSON_IsObject(ctx)) {
                out->add(Check::Data, "", "", origin, cpath, "expected a context object");
                ok = false;
                continue;
            }
            ContextDef &c = context_slot(bd, ctx->string, origin);
            const cJSON *st = cJSON_GetObjectItemCaseSensitive(ctx, "sticks");
            if (cJSON_IsObject(st)) {
                const cJSON *ls = cJSON_GetObjectItemCaseSensitive(st, "ls");
                const cJSON *rs = cJSON_GetObjectItemCaseSensitive(st, "rs");
                if (cJSON_IsString(ls))
                    c.ls = ls->valuestring;
                if (cJSON_IsString(rs))
                    c.rs = rs->valuestring;
            }
            const cJSON *inputs = cJSON_GetObjectItemCaseSensitive(ctx, "inputs");
            if (inputs && !cJSON_IsObject(inputs)) {
                out->add(Check::Data, "", "", origin, cpath + ".inputs",
                         "expected an object of inputs");
                ok = false;
                continue;
            }
            std::string ipath = cpath + ".inputs";
            for (const cJSON *g = inputs ? inputs->child : nullptr; g; g = g->next) {
                if (g->string[0] == '_' || !std::strcmp(g->string, "$comment"))
                    continue;
                std::string gpath = json::member(ipath, g->string);
                /* a layer replaces whole input entries */
                c.bindings.erase(
                    std::remove_if(c.bindings.begin(), c.bindings.end(),
                                   [&](const BoundAction &b) { return b.gesture == g->string; }),
                    c.bindings.end());
                std::vector<std::string> acts;
                bool pending = false, none = false;
                entry_actions(g, false, &acts, &pending, &none);
                if (acts.empty() && !none) {
                    out->add(Check::Data, "", "", origin, gpath, "expected an action");
                    ok = false;
                    continue;
                }
                for (const std::string &a : acts) {
                    BoundAction b;
                    b.gesture = g->string;
                    b.action = a;
                    b.pending = pending;
                    b.origin = origin;
                    b.path = gpath;
                    c.bindings.push_back(b);
                }
            }
        }
    }
    /* "Stick clicks cannot be remapped" (onto or away) */
    const cJSON *remap = cJSON_GetObjectItemCaseSensitive(root, "remap");
    for (const cJSON *m = cJSON_IsObject(remap) ? remap->child : nullptr; m; m = m->next) {
        std::string to = cJSON_IsString(m) ? m->valuestring : "";
        for (bool right : {false, true})
            if (gesture_uses_click(m->string, right) || gesture_uses_click(to, right))
                out->add(Check::StickClick, "", "", origin, json::member("$.remap", m->string),
                         "stick clicks cannot be remapped");
    }
    /* Optional interface-bar map, {"<code_up>": "<action>"}: which world action each bar
       button stands for. */
    const cJSON *ib = cJSON_GetObjectItemCaseSensitive(root, "ifacebar");
    for (const cJSON *m = cJSON_IsObject(ib) ? ib->child : nullptr; m; m = m->next) {
        char *end = nullptr;
        long code = std::strtol(m->string, &end, 10);
        if (!end || *end || !cJSON_IsString(m)) {
            out->add(Check::Data, "", "", origin, json::member("$.ifacebar", m->string),
                     "expected \"<code_up>\": \"<action>\"");
            ok = false;
            continue;
        }
        bd->ifacebar.emplace_back(static_cast<int32_t>(code), m->valuestring);
    }
    cJSON_Delete(root);
    bd->bindings_loaded = bd->bindings_loaded || ok;
    return ok;
}

bool gesture_uses_click(const std::string &gesture, bool right) {
    const char *want = right ? "r3" : "l3";
    std::string tok;
    for (size_t i = 0; i <= gesture.size(); ++i) {
        char ch = i < gesture.size() ? gesture[i] : '\0';
        if (std::isalnum(static_cast<unsigned char>(ch))) {
            tok += static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            continue;
        }
        if (tok == want)
            return true;
        tok.clear();
    }
    return false;
}

/* ---- condition names and snapshots ------------------------------------------------------- */

uint64_t ConditionNames::bit(const std::string &name) {
    for (size_t i = 0; i < names_.size(); ++i)
        if (names_[i] == name)
            return uint64_t(1) << i;
    if (names_.size() >= 64)
        return 0;
    names_.push_back(name);
    return uint64_t(1) << (names_.size() - 1);
}

bool ConditionNames::callback(void *self, const char *name, uint64_t *bit) {
    uint64_t b = static_cast<ConditionNames *>(self)->bit(name);
    *bit = b;
    return b != 0;
}

namespace {

bool get_int(const cJSON *o, const char *key, int32_t *out) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    if (!cJSON_IsNumber(v))
        return false;
    *out = v->valueint;
    return true;
}

bool get_rect(const cJSON *o, fgp_rect *r) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, "rect");
    return cJSON_IsObject(v) && get_int(v, "x", &r->x) && get_int(v, "y", &r->y) &&
           get_int(v, "w", &r->w) && get_int(v, "h", &r->h);
}

uint32_t get_flags(const cJSON *o, const char *const *names, int count) {
    uint32_t f = 0;
    const cJSON *a = cJSON_GetObjectItemCaseSensitive(o, "flags");
    for (const cJSON *e = cJSON_IsArray(a) ? a->child : nullptr; e; e = e->next)
        for (int i = 0; i < count; ++i)
            if (cJSON_IsString(e) && !std::strcmp(e->valuestring, names[i]))
                f |= 1u << i;
    return f;
}

} // namespace

bool parse_snapshot(const char *text, size_t len, ConditionNames *names, Snapshot *out,
                    std::string *err) {
    static const char *const kWinFlags[] = {"modal", "hidden", "transparent"};
    static const char *const kElFlags[] = {"disabled",    "checkable",   "checked", "radio",
                                           "transparent", "right_click", "hovered"};
    std::string perr;
    cJSON *root = json::parse(text, len, out->origin.c_str(), &perr);
    if (!root) {
        *err = perr;
        return false;
    }
    bool ok = false;
    const cJSON *f = cJSON_GetObjectItemCaseSensitive(root, "format");
    const cJSON *wins = cJSON_GetObjectItemCaseSensitive(root, "windows");
    const cJSON *scr = cJSON_GetObjectItemCaseSensitive(root, "screen");
    UiState ui;
    if (!cJSON_IsString(f) || std::strcmp(f->valuestring, "fgp-snapshot") != 0) {
        *err = "$.format: not an fgp-snapshot";
    } else if (!cJSON_IsArray(wins)) {
        *err = "$.windows: expected an array";
    } else {
        ok = true;
        if (cJSON_IsObject(scr)) {
            get_int(scr, "w", &ui.screen_w);
            get_int(scr, "h", &ui.screen_h);
        }
        const cJSON *tag = cJSON_GetObjectItemCaseSensitive(root, "screen_tag");
        if (cJSON_IsString(tag))
            ui.screen_tag = tag->valuestring;
        const cJSON *conds = cJSON_GetObjectItemCaseSensitive(root, "conditions");
        for (const cJSON *c = cJSON_IsArray(conds) ? conds->child : nullptr; c && names;
             c = c->next) {
            const cJSON *n = cJSON_GetObjectItemCaseSensitive(c, "name");
            if (cJSON_IsString(n))
                ui.conditions |= names->bit(n->valuestring);
        }
        int wi = 0;
        for (const cJSON *w = wins->child; w && ok; w = w->next, ++wi) {
            std::string wpath = json::index("$.windows", wi);
            UiWindow uw;
            std::memset(&uw.win, 0, sizeof uw.win);
            if (!get_int(w, "id", &uw.win.window_id) || !get_rect(w, &uw.win.rect)) {
                *err = wpath + ": a window needs id and rect";
                ok = false;
                break;
            }
            get_int(w, "z", &uw.win.z);
            const cJSON *t = cJSON_GetObjectItemCaseSensitive(w, "tag");
            if (cJSON_IsString(t))
                uw.tag = t->valuestring;
            uw.win.flags = get_flags(w, kWinFlags, 3);
            const cJSON *els = cJSON_GetObjectItemCaseSensitive(w, "elements");
            int ei = 0;
            for (const cJSON *e = cJSON_IsArray(els) ? els->child : nullptr; e; e = e->next, ++ei) {
                fgp_ui_element el;
                std::memset(&el, 0, sizeof el);
                el.window_id = uw.win.window_id;
                const cJSON *codes = cJSON_GetObjectItemCaseSensitive(e, "codes");
                if (!get_int(e, "id", &el.element_id) || !get_rect(e, &el.rect) ||
                    !cJSON_IsObject(codes) || !get_int(codes, "enter", &el.code_enter) ||
                    !get_int(codes, "exit", &el.code_exit) ||
                    !get_int(codes, "down", &el.code_down) || !get_int(codes, "up", &el.code_up) ||
                    !get_int(codes, "rdown", &el.code_rdown) ||
                    !get_int(codes, "rup", &el.code_rup)) {
                    *err = json::index(wpath + ".elements", ei) +
                           ": an element needs id, rect and all six codes";
                    ok = false;
                    break;
                }
                el.flags = get_flags(e, kElFlags, 7);
                uw.elements.push_back(el);
            }
            ui.windows.push_back(uw);
        }
    }
    if (ok) {
        const cJSON *n = cJSON_GetObjectItemCaseSensitive(root, "name");
        const cJSON *p = cJSON_GetObjectItemCaseSensitive(root, "profile");
        out->name = cJSON_IsString(n) ? n->valuestring : "";
        out->profile = cJSON_IsString(p) ? p->valuestring : "";
        out->ui = ui;
    }
    cJSON_Delete(root);
    return ok;
}

/* ---- static screen checks ---------------------------------------------------------------- */

namespace {

struct SCtx {
    const Screen &s;
    Report *out;
    void add(Check c, const std::string &path, const std::string &msg) const {
        out->add(c, s.profile, s.id, s.origin, path, msg);
    }
};

bool opens_osk(const Activation &a) {
    if (a.kind == ActKind::OpenOsk)
        return true;
    if (a.kind == ActKind::Seq || a.kind == ActKind::If)
        for (const Activation &x : a.seq)
            if (opens_osk(x))
                return true;
    return false;
}

bool is_adjuster(const Node &n) {
    return n.type == NodeType::Adjuster || (n.is_list() && n.item_type == NodeType::Adjuster);
}

/* Does list `n` scroll (and so must never wrap)? */
bool list_scrolls(const Node &n) {
    return !n.scroll_controls.empty() ||
           (n.bind.kind == BindKind::RegionList && !n.bind.count_query.empty());
}

/* Nodes a single edge can land on (statically). */
void edge_targets(const Screen &s, const Edge &e, int self, int dir, std::vector<int> *out) {
    out->clear();
    switch (e.kind) {
    case EdgeKind::Wrap: {
        /* a region member wraps to the far end of its region's order; a list stays itself */
        int r = self >= 0 ? s.nodes[static_cast<size_t>(self)].region : -1;
        if (r >= 0) {
            const std::vector<int> &ns = s.regions[static_cast<size_t>(r)].nodes;
            bool back = dir == static_cast<int>(Dir::Up) || dir == static_cast<int>(Dir::Left);
            out->push_back(back ? ns.back() : ns.front());
        }
        break;
    }
    case EdgeKind::Node:
    case EdgeKind::ListIndex:
    case EdgeKind::ListMemory:
    case EdgeKind::ListNearest:
    case EdgeKind::Exit:
        if (e.target >= 0)
            out->push_back(e.target);
        break;
    case EdgeKind::RegionMemory:
        if (e.target >= 0 && e.target < static_cast<int>(s.regions.size()) &&
            s.regions[static_cast<size_t>(e.target)].entry >= 0)
            out->push_back(s.regions[static_cast<size_t>(e.target)].entry);
        break;
    case EdgeKind::Computed: {
        /* nearest that way, else the next in ring order: the ring covers the node's region (or
           the whole screen), so every member is reachable by repeating it */
        int r = self >= 0 ? s.nodes[static_cast<size_t>(self)].region : -1;
        for (size_t i = 0; i < s.nodes.size(); ++i)
            if (s.nodes[i].focusable() && static_cast<int>(i) != self &&
                (r < 0 || s.nodes[i].region == r))
                out->push_back(static_cast<int>(i));
        break;
    }
    default:
        break;
    }
}

void entry_starts(const Screen &s, const Entry &e, std::vector<int> *out) {
    if (e.kind == Entry::RuleKind) {
        if (e.then_entry)
            entry_starts(s, *e.then_entry, out);
        if (e.else_entry)
            entry_starts(s, *e.else_entry, out);
        return;
    }
    std::vector<int> t;
    edge_targets(s, e.target, -1, -1, &t);
    for (int n : t)
        if (std::find(out->begin(), out->end(), n) == out->end())
            out->push_back(n);
}

enum DirMask : unsigned { kUp = 1, kDown = 2, kLeft = 4, kRight = 8, kBumpers = 16 };

/* BFS distances from `start` using the directions in `mask`. -1 = unreachable. */
std::vector<int> bfs(const Screen &s, int start, unsigned mask) {
    std::vector<int> dist(s.nodes.size(), -1);
    if (start < 0)
        return dist;
    std::deque<int> q;
    dist[static_cast<size_t>(start)] = 0;
    q.push_back(start);
    std::vector<int> t;
    while (!q.empty()) {
        int a = q.front();
        q.pop_front();
        const Node &n = s.nodes[static_cast<size_t>(a)];
        std::vector<int> next;
        for (int d = 0; d < kNavDirCount; ++d) {
            if (!(mask & (1u << d)))
                continue;
            edge_targets(s, n.edges[d], a, d, &t);
            next.insert(next.end(), t.begin(), t.end());
        }
        if ((mask & kBumpers) && !s.regions.empty())
            for (const Region &r : s.regions)
                if (r.entry >= 0)
                    next.push_back(r.entry);
        /* a target that is absent lands on its fallback (runtime land_node), so the fallback
           chain is reached by the same press: fo1in2's Tell Me About and Combat Control share
           one spot under Barter, and only one of them is ever there */
        for (size_t i = 0; i < next.size(); ++i) {
            const int b = next[i];
            if (b < 0 || b >= static_cast<int>(s.nodes.size()))
                continue;
            const int fb = s.nodes[static_cast<size_t>(b)].fallback;
            if (fb >= 0 && std::find(next.begin(), next.end(), fb) == next.end())
                next.push_back(fb);
        }
        for (int b : next) {
            if (b < 0 || dist[static_cast<size_t>(b)] >= 0)
                continue;
            dist[static_cast<size_t>(b)] = dist[static_cast<size_t>(a)] + 1;
            q.push_back(b);
        }
    }
    return dist;
}

void check_reachability(const SCtx &c, const std::vector<int> &starts) {
    const Screen &s = c.s;
    bool adjusters = s.has_adjusters();
    std::vector<bool> reported(s.nodes.size(), false);
    for (int start : starts) {
        std::vector<int> full = bfs(s, start, kUp | kDown | kLeft | kRight | kBumpers);
        std::vector<int> restricted =
            bfs(s, start, adjusters ? (kUp | kDown | kBumpers) : (kUp | kDown | kLeft | kRight));
        const std::string &sid = s.nodes[static_cast<size_t>(start)].id;
        for (size_t i = 0; i < s.nodes.size(); ++i) {
            const Node &n = s.nodes[i];
            if (!n.focusable() || reported[i])
                continue;
            if (full[i] < 0) {
                c.add(Check::Unreachable, node_path(n),
                      fmt("'%s' cannot be reached from the entry node '%s' with the D-pad and "
                          "LB/RB",
                          n.id.c_str(), sid.c_str()));
                reported[i] = true;
            } else if (restricted[i] < 0) {
                if (adjusters)
                    c.add(Check::AdjusterTrap, node_path(n),
                          fmt("'%s' cannot be reached from '%s' with up/down and LB/RB alone "
                              "(the screen has adjusters, which take left/right)",
                              n.id.c_str(), sid.c_str()));
                else
                    c.add(Check::DpadOnly, node_path(n),
                          fmt("'%s' cannot be reached from '%s' with the D-pad alone", n.id.c_str(),
                              sid.c_str()));
                reported[i] = true;
            }
        }
    }
}

void check_reach_budget(const SCtx &c, const std::vector<int> &starts) {
    const Screen &s = c.s;
    std::vector<bool> reported(s.nodes.size(), false);
    unsigned dpad = kUp | kDown | kLeft | kRight;
    for (int start : starts) {
        std::vector<int> d0 = bfs(s, start, dpad);
        std::vector<std::vector<int>> after; /* D-pad distances after one LB or one RB */
        if (!s.regions.empty()) {
            int n = static_cast<int>(s.regions.size());
            int r = s.nodes[static_cast<size_t>(start)].region;
            int prev = r < 0 ? n - 1 : (r + n - 1) % n;
            int next = r < 0 ? 0 : (r + 1) % n;
            for (int ri : {prev, next})
                after.push_back(bfs(s, s.regions[static_cast<size_t>(ri)].entry, dpad));
        }
        for (size_t i = 0; i < s.nodes.size(); ++i) {
            const Node &n = s.nodes[i];
            if (!n.focusable() || reported[i])
                continue;
            bool ok = d0[i] >= 0 && d0[i] <= 8;
            bool reachable = d0[i] >= 0;
            for (const std::vector<int> &d : after) {
                ok = ok || (d[i] >= 0 && d[i] <= 3);
                reachable = reachable || d[i] >= 0;
            }
            if (!ok && reachable) {
                c.add(Check::ReachBudget, node_path(n),
                      fmt("'%s' is %d D-pad presses from '%s' (budget 8, or 3 after one LB/RB)",
                          n.id.c_str(), d0[i], s.nodes[static_cast<size_t>(start)].id.c_str()));
                reported[i] = true;
            }
        }
    }
}

void check_edges(const SCtx &c) {
    const Screen &s = c.s;
    for (size_t i = 0; i < s.nodes.size(); ++i) {
        const Node &n = s.nodes[i];
        if (!n.focusable())
            continue;
        for (int d = 0; d < kDirCount; ++d) {
            const Edge &e = n.edges[d];
            std::string path = node_path(n, ".edges.");
            path += dir_name(static_cast<Dir>(d));
            bool nav = d < kNavDirCount;
            switch (e.kind) {
            case EdgeKind::Wrap:
                if ((!n.is_list() &&
                     (n.region < 0 || s.regions[static_cast<size_t>(n.region)].nodes.size() < 2)) ||
                    !nav)
                    c.add(Check::EdgeMisuse, path,
                          "\"wrap\" goes to the other end of a list or region; this node is "
                          "neither (link the far node by name instead)");
                else if (list_scrolls(n))
                    c.add(Check::EdgeMisuse, path,
                          "a scrolling list never wraps (holding the direction must stop at "
                          "the end)");
                break;
            case EdgeKind::Scroll:
                if (!n.is_list())
                    c.add(Check::EdgeMisuse, path, "\"scroll\" only applies to lists");
                break;
            case EdgeKind::Adjust:
                if (!is_adjuster(n))
                    c.add(Check::EdgeMisuse, path, "\"adjust:\" only applies to adjusters");
                else if (d == static_cast<int>(Dir::Up) || d == static_cast<int>(Dir::Down))
                    c.add(Check::EdgeMisuse, path,
                          "adjusters change their value with left/right (and page_up/page_down); "
                          "up/down must leave");
                break;
            case EdgeKind::Exit:
                if (!n.is_list() && !is_adjuster(n))
                    c.add(Check::EdgeMisuse, path,
                          "\"exit:\" leaves a list or an adjuster; use the node name here");
                break;
            default:
                break;
            }
        }
        if (is_adjuster(n))
            for (int d = 0; d < kDirCount; ++d) {
                const Edge &e = n.edges[d];
                if (e.kind != EdgeKind::Adjust || e.arg == 0)
                    continue;
                const bool inc = e.arg > 0;
                bool ok = (inc ? n.inc : n.dec).kind != ActKind::None;
                for (int k : n.adjust_controls)
                    ok = ok || s.nodes[static_cast<size_t>(k)].bind.role ==
                                   (inc ? Dir::Right : Dir::Left);
                if (!ok)
                    c.add(Check::AdjusterStep,
                          node_path(n, ".edges.") + dir_name(static_cast<Dir>(d)),
                          fmt("'%s' %s has no way to step %s: give the node \"%s\" (a key:, "
                              "host: or click activation) or bind its %s button as "
                              "adjust_control_of {\"node\": \"%s\", \"role\": \"%s\"}",
                              n.id.c_str(), e.text.c_str(), inc ? "up" : "down",
                              inc ? "inc" : "dec", inc ? "+" : "-", n.id.c_str(),
                              inc ? "inc" : "dec"));
            }
        const NodeType eff = n.is_list() ? n.item_type : n.type;
        if (eff == NodeType::TextField && !opens_osk(n.activate) && !opens_osk(n.secondary))
            c.add(Check::TextFieldOsk, node_path(n),
                  fmt("text field '%s': A or X must open the on-screen keyboard (keep the "
                      "default activate or secondary, or put open_osk in a sequence)",
                      n.id.c_str()));
        for (int d = 0; d < kNavDirCount; ++d) {
            if (n.edges[d].kind != EdgeKind::Computed || n.is_list())
                continue;
            std::vector<int> ring;
            edge_targets(s, n.edges[d], static_cast<int>(i), d, &ring);
            if (ring.empty())
                c.add(Check::ComputedRing, node_path(n, ".edges.") + dir_name(static_cast<Dir>(d)),
                      fmt("'%s': \"computed\" picks among the other focus stops of its ring (%s), "
                          "and there are none",
                          n.id.c_str(),
                          n.region >= 0
                              ? ("region '" + s.regions[static_cast<size_t>(n.region)].id + "'")
                                    .c_str()
                              : "the screen"));
        }
        if (n.is_list() && !n.scroll_controls.empty() && n.item_key.empty())
            c.add(Check::ListTrueEnd, node_path(n),
                  fmt("list '%s' scrolls but has no item_key: rows are identified by element, so "
                      "a scroll that changed nothing cannot be seen and its up/down edges at the "
                      "true end apply only once the engine disables the scroll control",
                      n.id.c_str()));
        if (n.is_list() && n.empty_fallback.kind == EdgeKind::None)
            c.add(Check::ListEmptyFallback, node_path(n),
                  fmt("list '%s' needs an empty_fallback (where focus goes when it is empty)",
                      n.id.c_str()));
        if (n.glyph.anchor == Anchor::Unset)
            c.add(Check::GlyphMissing, node_path(n, ".glyph"),
                  fmt("'%s' needs a glyph anchor, or \"anchor\": \"none\" with a reason",
                      n.id.c_str()));
    }
}

/* Opposite navigation direction. */
int opposite(int d) {
    static const int kOpp[kNavDirCount] = {1, 0, 3, 2};
    return kOpp[d];
}

void check_symmetry(const SCtx &c) {
    const Screen &s = c.s;
    std::vector<int> t;
    for (size_t a = 0; a < s.nodes.size(); ++a) {
        const Node &na = s.nodes[a];
        if (!na.focusable())
            continue;
        for (int d = 0; d < kNavDirCount; ++d) {
            const Edge &e = na.edges[d];
            if (na.asym & (1u << d))
                continue;
            if (e.kind != EdgeKind::Node && e.kind != EdgeKind::ListIndex &&
                e.kind != EdgeKind::ListMemory && e.kind != EdgeKind::ListNearest &&
                e.kind != EdgeKind::Exit)
                continue;
            int b = e.target;
            if (b < 0 || b == static_cast<int>(a))
                continue;
            const Node &nb = s.nodes[static_cast<size_t>(b)];
            int od = opposite(d);
            if (!nb.focusable() || (nb.asym & (1u << od)))
                continue;
            const Edge &back = nb.edges[od];
            bool ok =
                back.kind == EdgeKind::Computed ||
                (back.kind == EdgeKind::RegionMemory && na.region >= 0 && back.target == na.region);
            if (!ok) {
                edge_targets(s, back, b, od, &t);
                ok = back.kind != EdgeKind::RegionMemory && back.kind != EdgeKind::Computed &&
                     std::find(t.begin(), t.end(), static_cast<int>(a)) != t.end();
            }
            if (!ok)
                c.add(Check::Asymmetric, node_path(na, ".edges.") + dir_name(static_cast<Dir>(d)),
                      fmt("'%s' %s -> '%s', but '%s' %s -> '%s' (mark \"asym\" if deliberate)",
                          na.id.c_str(), dir_name(static_cast<Dir>(d)), nb.id.c_str(),
                          nb.id.c_str(), dir_name(static_cast<Dir>(od)),
                          back.text.empty() ? "?" : back.text.c_str()));
        }
    }
}

bool back_has_bump(const Back &b) {
    if (b.kind == Back::Bump)
        return true;
    if (b.kind == Back::RuleKind)
        return (b.then_back && back_has_bump(*b.then_back)) ||
               (b.else_back && back_has_bump(*b.else_back));
    return false;
}

void check_back_and_fallback(const SCtx &c) {
    const Screen &s = c.s;
    if (!s.root && back_has_bump(s.back))
        c.add(Check::NoBack, "$.back",
              "B must lead somewhere on a non-root screen (Cancel, Done, a key or a focus move); "
              "only a root screen (\"root\": true) may make it an edge");
    if (s.fallback_chain.empty()) {
        c.add(Check::FallbackChain, "$.fallback_chain",
              "a fallback_chain ending at an always-present node (Cancel/Done) is required");
        return;
    }
    const Node &last = s.nodes[static_cast<size_t>(s.fallback_chain.back())];
    const char *why = nullptr;
    if (!last.focusable())
        why = "is not a focus stop";
    else if (last.is_list())
        why = "is a list (lists can be empty)";
    else if (last.fallback >= 0)
        why = "declares a fallback of its own (so it can be absent)";
    else if (last.bind.kind != BindKind::Element && last.bind.kind != BindKind::Region)
        why = "is not bound to an element or region";
    if (why)
        c.add(Check::FallbackChain,
              json::index("$.fallback_chain", static_cast<int>(s.fallback_chain.size()) - 1),
              fmt("the chain must end at an always-present node; '%s' %s", last.id.c_str(), why));
}

bool same_code(const CodeMatch &a, const CodeMatch &b) {
    return a.set == b.set && (!a.set || (a.lo == b.lo && a.hi == b.hi && a.key == b.key));
}

bool same_selector(const ElementSel &a, const ElementSel &b) {
    if (a.window.kind != b.window.kind || a.window.tag != b.window.tag || a.nth != b.nth)
        return false;
    for (int i = 0; i < kCodeSlots; ++i)
        if (!same_code(a.codes[i], b.codes[i]))
            return false;
    return true;
}

bool element_bound(const Node &n) {
    return (n.bind.kind == BindKind::Element || n.bind.kind == BindKind::ScrollControlOf ||
            n.bind.kind == BindKind::AdjustControlOf) &&
           n.bind.element.any_code();
}

void check_duplicate_selectors(const SCtx &c) {
    const Screen &s = c.s;
    for (size_t i = 0; i < s.nodes.size(); ++i) {
        if (!element_bound(s.nodes[i]))
            continue;
        for (size_t j = 0; j < i; ++j) {
            if (element_bound(s.nodes[j]) &&
                same_selector(s.nodes[i].bind.element, s.nodes[j].bind.element)) {
                c.add(Check::DuplicateBinding, node_path(s.nodes[i], ".bind"),
                      fmt("'%s' binds the same element as '%s'", s.nodes[i].id.c_str(),
                          s.nodes[j].id.c_str()));
                break;
            }
        }
    }
}

void check_bindings(const SCtx &c, const BindingData *bd) {
    const Screen &s = c.s;
    /* stick clicks on the screen's own bindings: l3 never; r3 only where rs does not steer */
    struct Src {
        const std::vector<Binding> *b;
        std::string path;
    };
    std::vector<Src> srcs;
    srcs.push_back(Src{&s.bindings, "$.bindings"});
    for (const Node &n : s.nodes)
        srcs.push_back(Src{&n.bindings, node_path(n, ".bindings")});
    bool r3_skipped = false;
    for (const Src &src : srcs) {
        for (const Binding &b : *src.b) {
            std::string path = json::member(src.path, b.gesture.c_str());
            if (gesture_uses_click(b.gesture, false)) {
                c.add(Check::StickClick, path,
                      "L3 can never be bound: the left stick steers in every context");
            } else if (gesture_uses_click(b.gesture, true)) {
                if (!bd || !bd->contexts_loaded) {
                    r3_skipped = true;
                    continue;
                }
                std::string role = bd->stick_role(s.context, true);
                if (role != "off")
                    c.add(Check::StickClick, path,
                          fmt("R3 is bound, but the right stick steers in context '%s' (role "
                              "'%s')",
                              s.context.c_str(), role.empty() ? "undeclared" : role.c_str()));
            }
        }
    }
    if (r3_skipped)
        c.add(Check::CheckSkipped, "$.bindings",
              "stick-click rule for r3 skipped: no context list (data/contexts.json) loaded");

    if (!bd || !bd->contexts_loaded || !bd->bindings_loaded) {
        c.add(Check::CheckSkipped, "$.context",
              "context check skipped: no context list and bindings (L06) loaded");
        return;
    }
    const ContextDef *ctx = bd->find(s.context);
    if (!ctx || !ctx->declared)
        c.add(Check::UnknownContext, "$.context",
              fmt("context '%s' is not in the context list", s.context.c_str()));
}

/* Buttons a shortcut presses wear that shortcut (owner decision 2026-12-19: glyph badges only,
   no hint bar). */
void check_shortcut_badges(const SCtx &c) {
    const Screen &s = c.s;
    auto need = [&](int node, const std::string &action, const std::string &why) {
        if (node < 0 || node >= static_cast<int>(s.nodes.size()))
            return;
        const Node &n = s.nodes[static_cast<size_t>(node)];
        if (n.glyph.always == action)
            return;
        c.add(Check::ShortcutBadge, node_path(n, ".glyph.always"),
              fmt("'%s' is pressed by %s: it must wear \"always\": \"%s\"", n.id.c_str(),
                  why.c_str(), action.c_str()));
    };
    std::vector<const Back *> backs{&s.back};
    while (!backs.empty()) {
        const Back *b = backs.back();
        backs.pop_back();
        if (b->kind == Back::ActivateNode)
            need(b->node, "nav.back", "B (back)");
        if (b->then_back)
            backs.push_back(b->then_back.get());
        if (b->else_back)
            backs.push_back(b->else_back.get());
    }
    std::set<std::pair<int, std::string>> done;
    for (size_t i = 0; i < s.nodes.size(); ++i) {
        const Node &n = s.nodes[i];
        const Activation *acts[2] = {&n.secondary, &n.tertiary};
        static const char *const names[2] = {"nav.secondary", "nav.tertiary"};
        for (int k = 0; k < 2; ++k) {
            const Activation &a = *acts[k];
            const bool click = a.kind == ActKind::Click || a.kind == ActKind::RightClick ||
                               a.kind == ActKind::HoldClick;
            if (!click || a.target < 0 || a.target == static_cast<int>(i))
                continue;
            if (done.insert({a.target, names[k]}).second)
                need(a.target, names[k],
                     fmt("%s from '%s'", k ? "Y (tertiary)" : "X (secondary)", n.id.c_str()));
        }
    }
    static const char kActivate[] = "activate:";
    for (const Binding &b : s.bindings)
        if (b.action.compare(0, sizeof kActivate - 1, kActivate) == 0)
            need(s.node_index(b.action.c_str() + sizeof kActivate - 1), b.action,
                 "the screen binding '" + b.gesture + "'");
}

/* focus:<node> must land on a focus stop, and never from on_focus (it would run the target's
   on_focus in turn, and two of them could loop). */
bool has_focus_act(const Activation &a) {
    if (a.kind == ActKind::Focus)
        return true;
    for (const Activation &x : a.seq)
        if (has_focus_act(x))
            return true;
    return false;
}

void check_focus_targets(const SCtx &c, const Node &n, const Activation &a, const char *field) {
    if (a.kind == ActKind::Focus && a.target >= 0 &&
        !c.s.nodes[static_cast<size_t>(a.target)].focusable())
        c.add(
            Check::UnknownRef, node_path(n, field),
            fmt("focus:%s: not a focus stop", c.s.nodes[static_cast<size_t>(a.target)].id.c_str()));
    for (const Activation &x : a.seq)
        check_focus_targets(c, n, x, field);
}

void check_focus_activations(const SCtx &c) {
    for (const Node &n : c.s.nodes) {
        check_focus_targets(c, n, n.activate, ".activate");
        check_focus_targets(c, n, n.secondary, ".secondary");
        check_focus_targets(c, n, n.tertiary, ".tertiary");
        if (has_focus_act(n.on_focus))
            c.add(Check::Schema, node_path(n, ".on_focus"),
                  "focus:<node> is not allowed in on_focus");
    }
}

} // namespace

void validate_screen(const Screen &s, const BindingData *bd, Report *out) {
    SCtx c{s, out};
    check_shortcut_badges(c);
    check_focus_activations(c);
    std::vector<int> starts;
    entry_starts(s, s.entry, &starts);
    check_edges(c);
    check_reachability(c, starts);
    check_reach_budget(c, starts);
    check_symmetry(c);
    check_back_and_fallback(c);
    check_duplicate_selectors(c);
    check_bindings(c, bd);
}

/* ---- snapshot checks --------------------------------------------------------------------- */

namespace {

bool inside(const fgp_rect &r, int32_t x, int32_t y) {
    return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h;
}

int window_by_id(const UiState &ui, int32_t id) {
    for (size_t i = 0; i < ui.windows.size(); ++i)
        if (ui.windows[i].win.window_id == id)
            return static_cast<int>(i);
    return -1;
}

std::string element_desc(const UiWindow &w, const fgp_ui_element &e) {
    return fmt("element %d in window %d%s%s (rect %d,%d %dx%d, codes up %d down %d enter %d)",
               e.element_id, w.win.window_id, w.tag.empty() ? "" : " ", w.tag.c_str(), e.rect.x,
               e.rect.y, e.rect.w, e.rect.h, e.code_up, e.code_down, e.code_enter);
}

} // namespace

namespace {

bool rects_overlap(const fgp_rect &a, const fgp_rect &b) {
    return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}

/* The largest badge a shortcut can draw (1x): face, shoulder, trigger and menu buttons over
   every family and set of the embedded atlas. */
void largest_badge(int *w, int *h) {
    static int cw = -1, ch = -1;
    if (cw < 0) {
        cw = ch = 0;
        const overlay::GlyphAtlas &at = overlay::embedded_atlas();
        static const char *const ids[] = {"a",  "b",  "x",  "y",    "lb",
                                          "rb", "lt", "rt", "menu", "view"};
        for (const char *set : overlay::kGlyphSets)
            for (const char *fam : overlay::kGlyphFamilies)
                for (const char *id : ids) {
                    fgp_rect r;
                    if (at.find(set, fam, id, &r)) {
                        cw = std::max(cw, static_cast<int>(r.w));
                        ch = std::max(ch, static_cast<int>(r.h));
                    }
                }
    }
    *w = cw;
    *h = ch;
}

} // namespace

void validate_snapshot(const Screen &s, const UiState &ui, int window_index, QueryIntFn query,
                       void *query_user, const std::string &source, Report *out) {
    SCtx c{s, out};
    if (window_index < 0)
        window_index = match_window(s, ui);
    if (window_index < 0) {
        c.add(Check::SnapshotMismatch, "$.match",
              fmt("the screen's match criteria do not match %s (screen_tag '%s')", source.c_str(),
                  ui.screen_tag.c_str()));
        return;
    }
    std::vector<Resolved> res;
    resolve_nodes(s, ui, window_index, query, query_user, &res);

    /* nodes that resolve to nothing (lists may legitimately be empty) */
    std::vector<bool> seen(s.nodes.size(), false);
    for (const Resolved &r : res)
        seen[static_cast<size_t>(r.node)] = true;
    for (size_t i = 0; i < s.nodes.size(); ++i)
        if (!seen[i] && !s.nodes[i].is_list())
            c.add(Check::NodeUnresolved, node_path(s.nodes[i], ".bind"),
                  fmt("'%s' resolves to nothing in %s", s.nodes[i].id.c_str(), source.c_str()));

    /* the last fallback must really be there */
    if (!s.fallback_chain.empty()) {
        int last = s.fallback_chain.back();
        bool present = false;
        for (const Resolved &r : res)
            present = present || (r.node == last && !r.disabled);
        if (!present && !s.nodes[static_cast<size_t>(last)].is_list())
            c.add(Check::FallbackChain,
                  json::index("$.fallback_chain", static_cast<int>(s.fallback_chain.size()) - 1),
                  fmt("the chain's last node '%s' is absent or disabled in %s",
                      s.nodes[static_cast<size_t>(last)].id.c_str(), source.c_str()));
    }

    /* coverage: windows, then every enabled element */
    std::set<int> windows{window_index};
    for (const Resolved &r : res) {
        int wi = window_by_id(ui, r.window_id);
        if (wi >= 0)
            windows.insert(wi);
    }
    /* (window index, element index) -> covering node, -2 = ignored */
    std::vector<std::vector<int>> cover(ui.windows.size());
    for (size_t wi = 0; wi < ui.windows.size(); ++wi)
        cover[wi].assign(ui.windows[wi].elements.size(), -1);
    for (const Resolved &r : res) {
        const Node &n = s.nodes[static_cast<size_t>(r.node)];
        int wi = window_by_id(ui, r.window_id);
        if (wi < 0)
            continue;
        const UiWindow &w = ui.windows[static_cast<size_t>(wi)];
        for (size_t ei = 0; ei < w.elements.size(); ++ei) {
            const fgp_ui_element &e = w.elements[ei];
            bool hit = false;
            if (r.element_id >= 0)
                hit = e.element_id == r.element_id;
            else if (n.bind.kind == BindKind::Region || n.bind.kind == BindKind::RegionList)
                hit = inside(r.rect, e.rect.x + e.rect.w / 2, e.rect.y + e.rect.h / 2);
            if (!hit)
                continue;
            int &slot = cover[static_cast<size_t>(wi)][ei];
            if (r.element_id >= 0 && slot >= 0 && slot != r.node)
                c.add(Check::DuplicateBinding, node_path(n, ".bind"),
                      fmt("'%s' and '%s' both bind %s in %s", n.id.c_str(),
                          s.nodes[static_cast<size_t>(slot)].id.c_str(), element_desc(w, e).c_str(),
                          source.c_str()));
            if (slot < 0)
                slot = r.node;
        }
    }
    std::vector<std::pair<int, int>> sel;
    for (const Ignore &ig : s.ignore) {
        select_elements(ig.element, ui, window_index, &sel);
        for (const auto &p : sel) {
            int &slot = cover[static_cast<size_t>(p.first)][static_cast<size_t>(p.second)];
            if (slot < 0)
                slot = -2;
        }
    }
    for (int wi : windows) {
        const UiWindow &w = ui.windows[static_cast<size_t>(wi)];
        if (w.hidden())
            continue;
        for (size_t ei = 0; ei < w.elements.size(); ++ei) {
            const fgp_ui_element &e = w.elements[ei];
            if ((e.flags & FGP_EL_DISABLED) || cover[static_cast<size_t>(wi)][ei] != -1)
                continue;
            c.add(Check::Coverage, "$.nodes",
                  fmt("%s in %s is not a node, a scroll/adjust control, or ignored with a "
                      "reason",
                      element_desc(w, e).c_str(), source.c_str()));
        }
    }

    /* always-on badges stay off the other controls (largest face/shoulder glyph, any family) */
    {
        int gw = 0, gh = 0;
        largest_badge(&gw, &gh);
        for (const Resolved &r : res) {
            const Node &n = s.nodes[static_cast<size_t>(r.node)];
            const Anchor a = n.glyph.anchor;
            if (n.glyph.always.empty() || r.disabled || a == Anchor::None || a == Anchor::Unset ||
                a == Anchor::Ends || a == Anchor::Between)
                continue;
            fgp_rect b = badge_rect(a, r.rect, gw, gh, n.glyph.dx, n.glyph.dy);
            /* focused, a different focus glyph sits right of it (hud): check the pair */
            const std::string fa = focus_badge_action(n);
            if (!fa.empty() && fa != n.glyph.always)
                b.w += kBadgeGap + gw;
            for (const Resolved &o : res) {
                if (o.node == r.node || o.disabled || !rects_overlap(b, o.rect))
                    continue;
                /* a node on exactly the same rect is an alternative shown in its place (the
                   library pages stack one section at a time), not a neighbour */
                if (o.rect.x == r.rect.x && o.rect.y == r.rect.y && o.rect.w == r.rect.w &&
                    o.rect.h == r.rect.h)
                    continue;
                c.add(Check::BadgeOverlap, node_path(n, ".glyph"),
                      fmt("the '%s' badge of '%s' (anchor %s, %dx%d at %d,%d) covers '%s' in %s",
                          n.glyph.always.c_str(), n.id.c_str(), anchor_name(a), gw, gh, b.x, b.y,
                          s.nodes[static_cast<size_t>(o.node)].id.c_str(), source.c_str()));
                break;
            }
        }
    }

    /* geometry: an edge marked "right" should not lead left, unless it wraps (nothing lies
       that way from the source) */
    std::vector<int> first(s.nodes.size(), -1);
    for (size_t i = 0; i < res.size(); ++i)
        if (first[static_cast<size_t>(res[i].node)] < 0)
            first[static_cast<size_t>(res[i].node)] = static_cast<int>(i);
    auto centre = [&](int node, int32_t *x, int32_t *y) {
        const fgp_rect &r = res[static_cast<size_t>(first[static_cast<size_t>(node)])].rect;
        *x = r.x + r.w / 2;
        *y = r.y + r.h / 2;
    };
    /* signed distance of (x, y) from (ox, oy) in direction d */
    auto along = [](int d, int32_t ox, int32_t oy, int32_t x, int32_t y) {
        switch (d) {
        case 0:
            return oy - y;
        case 1:
            return y - oy;
        case 2:
            return ox - x;
        default:
            return x - ox;
        }
    };
    for (size_t a = 0; a < s.nodes.size(); ++a) {
        const Node &na = s.nodes[a];
        if (!na.focusable() || first[a] < 0)
            continue;
        int32_t ax, ay;
        centre(static_cast<int>(a), &ax, &ay);
        for (int d = 0; d < kNavDirCount; ++d) {
            const Edge &e = na.edges[d];
            if (e.kind != EdgeKind::Node && e.kind != EdgeKind::Exit &&
                e.kind != EdgeKind::ListIndex && e.kind != EdgeKind::ListMemory &&
                e.kind != EdgeKind::ListNearest)
                continue;
            if (e.target < 0 || first[static_cast<size_t>(e.target)] < 0)
                continue;
            int32_t bx, by;
            centre(e.target, &bx, &by);
            if (along(d, ax, ay, bx, by) >= 0)
                continue;
            bool wraps = true; /* nothing focusable lies that way: an intended wrap-around */
            for (size_t o = 0; o < s.nodes.size() && wraps; ++o) {
                if (o == a || !s.nodes[o].focusable() || first[o] < 0)
                    continue;
                int32_t ox, oy;
                centre(static_cast<int>(o), &ox, &oy);
                wraps = along(d, ax, ay, ox, oy) <= 0;
            }
            if (!wraps)
                c.add(Check::Geometry, node_path(na, ".edges.") + dir_name(static_cast<Dir>(d)),
                      fmt("'%s' %s leads to '%s', which lies the other way on screen in %s",
                          na.id.c_str(), dir_name(static_cast<Dir>(d)),
                          s.nodes[static_cast<size_t>(e.target)].id.c_str(), source.c_str()));
        }
    }
}

/* ---- binding data ------------------------------------------------------------------------ */

namespace {

/* key code the CLI can derive from a "key:<name>" action without a host (single characters) */
int32_t action_key_code(const std::string &action) {
    if (!starts_with(action, "key:"))
        return -1;
    std::string k = action.substr(4);
    if (k.size() == 1 && std::isprint(static_cast<unsigned char>(k[0])))
        return static_cast<unsigned char>(k[0]);
    char *end = nullptr;
    long v = std::strtol(k.c_str(), &end, 10);
    return (!k.empty() && end && !*end) ? static_cast<int32_t>(v) : -1;
}

} // namespace

void validate_binding_data(const BindingData &bd, const std::vector<const Snapshot *> &snaps,
                           Report *out) {
    if (bd.bindings_loaded) {
        bool r3_skipped = false;
        for (const ContextDef &c : bd.contexts) {
            if (bd.contexts_loaded && !c.declared && !c.bindings.empty())
                out->add(
                    Check::UnknownContext, "", "", c.bindings.front().origin,
                    c.bindings.front().path,
                    fmt("bindings for context '%s', which the context list lacks", c.name.c_str()));
            for (const BoundAction &b : c.bindings) {
                if (gesture_uses_click(b.gesture, false)) {
                    out->add(Check::StickClick, "", "", b.origin, b.path,
                             fmt("L3 can never be bound (context '%s'): the left stick steers "
                                 "in every context",
                                 c.name.c_str()));
                } else if (gesture_uses_click(b.gesture, true)) {
                    if (!bd.contexts_loaded) {
                        r3_skipped = true;
                        continue;
                    }
                    std::string role = bd.stick_role(c.name, true);
                    if (role != "off")
                        out->add(Check::StickClick, "", "", b.origin, b.path,
                                 fmt("R3 is bound in context '%s', where the right stick "
                                     "steers (role '%s')",
                                     c.name.c_str(), role.empty() ? "undeclared" : role.c_str()));
                }
            }
        }
        if (r3_skipped)
            out->add(Check::CheckSkipped, "", "", "", "",
                     "stick-click rule for r3 skipped: no context list loaded");
    } else {
        out->add(Check::CheckSkipped, "", "", "", "",
                 "stick-click rule and interface-bar coverage skipped: no bindings (L06) loaded");
        return;
    }

    bool any_bar = false, unmapped = false;
    for (const Snapshot *sn : snaps) {
        for (const UiWindow &w : sn->ui.windows) {
            if (w.tag != "ifacebar" || w.hidden())
                continue;
            any_bar = true;
            for (const fgp_ui_element &e : w.elements) {
                if (e.flags & FGP_EL_DISABLED)
                    continue;
                bool ok = false;
                for (const auto &m : bd.ifacebar)
                    ok = ok || (m.first == e.code_up && bd.bound("world", m.second, nullptr));
                const ContextDef *world = bd.find("world");
                for (std::string name = world ? world->name : std::string();
                     !ok && !name.empty();) {
                    const ContextDef *cd = bd.find(name);
                    if (!cd)
                        break;
                    for (const BoundAction &b : cd->bindings)
                        ok = ok || (e.code_up >= 0 && action_key_code(b.action) == e.code_up);
                    name = cd->parent == name ? std::string() : cd->parent;
                }
                if (!ok && bd.ifacebar.empty())
                    unmapped = true;
                else if (!ok)
                    out->add(Check::IfacebarCoverage, sn->profile, "", sn->origin, "$.windows",
                             fmt("interface-bar %s maps to no action bound in 'world'",
                                 element_desc(w, e).c_str()));
            }
        }
    }
    (void)any_bar;
    if (unmapped)
        out->add(Check::CheckSkipped, "", "", "", "",
                 "interface-bar coverage skipped: no \"ifacebar\" map (code_up -> world action) "
                 "in the bindings data");
}

/* ---- a whole data tree ------------------------------------------------------------------- */

/* ---- glyph checks (G02) -------------------------------------------------------------- */

namespace {

/* Inputs for `action` on screen `s`: its own bindings first, then the context's. */
std::vector<std::string> screen_inputs(const Screen &s, const BindingData &bd,
                                       const std::string &action) {
    std::vector<std::string> v;
    for (const Binding &b : s.bindings)
        if (b.action == action)
            v.push_back(b.gesture);
    for (const Node &n : s.nodes)
        for (const Binding &b : n.bindings)
            if (b.action == action)
                v.push_back(b.gesture);
    for (const std::string &i : bd.inputs_for(s.context, action))
        v.push_back(i);
    return v;
}

} // namespace

void validate_screen_glyphs(const Screen &s, const BindingData *bd,
                            const overlay::GlyphAtlas &atlas, Report *out) {
    SCtx c{s, out};
    /* binding parts need the screen's context (an unknown one is reported by check_bindings) */
    const ContextDef *cd = bd ? bd->find(s.context) : nullptr;
    const bool bind_ok = bd && bd->contexts_loaded && bd->bindings_loaded && cd && cd->declared;
    for (const Node &n : s.nodes) {
        const Glyph &g = n.glyph;
        if (g.anchor == Anchor::Ends) {
            for (const char *a : {"arrow_left", "arrow_right"})
                if (!atlas.everywhere(a))
                    c.add(Check::GlyphArt, node_path(n, ".glyph"),
                          fmt("anchor \"ends\" needs glyph '%s' in every family", a));
            continue;
        }
        if (g.anchor == Anchor::Between) {
            if (!atlas.everywhere("rs"))
                c.add(Check::GlyphArt, node_path(n, ".glyph"),
                      "anchor \"between\" needs glyph 'rs' in every family");
            continue;
        }
        if (!bind_ok)
            continue;
        for (const std::string *a : {&g.focus, &g.always}) {
            if (a->empty())
                continue;
            const char *which = a == &g.focus ? ".glyph.focus" : ".glyph.always";
            std::vector<std::string> ins = screen_inputs(s, *bd, *a);
            if (ins.empty()) {
                c.add(Check::GlyphUnbound, node_path(n, which),
                      fmt("badge action '%s' is bound to no input in context '%s'", a->c_str(),
                          s.context.c_str()));
                continue;
            }
            const std::string art = overlay::glyph_for_input(ins.front());
            if (art.empty() || !atlas.everywhere(art))
                c.add(Check::GlyphArt, node_path(n, which),
                      fmt("badge action '%s' is on input '%s', which has no glyph in every "
                          "family and set",
                          a->c_str(), ins.front().c_str()));
        }
    }
}

void validate_set(const ValidateInput &in, Report *out) {
    std::vector<std::unique_ptr<const GraphSet>> sets;
    for (const std::string &p : in.profiles) {
        std::vector<Diag> diags;
        sets.push_back(compile_profile(*in.sources, p, in.compile, &diags));
        report_compile_diags(diags, p, out);
    }
    /* both profiles carry the same screens */
    auto has = [&](const std::string &p) {
        return std::find(in.profiles.begin(), in.profiles.end(), p) != in.profiles.end();
    };
    if (has("fo2") && has("fo1in2")) {
        std::vector<std::string> a = in.sources->ids("fo2"), b = in.sources->ids("fo1in2");
        for (const std::string &id : a)
            if (std::find(b.begin(), b.end(), id) == b.end())
                out->add(Check::ProfileDrift, "fo1in2", id, "screens/fo1in2/" + id + ".json", "$",
                         "fo2 has this screen, fo1in2 does not (add a file that extends fo2)");
        for (const std::string &id : b)
            if (std::find(a.begin(), a.end(), id) == a.end())
                out->add(Check::ProfileDrift, "fo2", id, "screens/fo2/" + id + ".json", "$",
                         "fo1in2 has this screen, fo2 does not");
    }
    std::vector<bool> claimed(in.snapshots.size(), false);
    for (size_t pi = 0; pi < sets.size(); ++pi) {
        const GraphSet &set = *sets[pi];
        for (const auto &sp : set.screens) {
            const Screen &s = *sp;
            validate_screen(s, in.bindings, out);
            if (in.atlas)
                validate_screen_glyphs(s, in.bindings, *in.atlas, out);
            bool any = false;
            for (size_t k = 0; k < in.snapshots.size(); ++k) {
                const Snapshot &sn = in.snapshots[k];
                if (!sn.profile.empty() && sn.profile != set.profile)
                    continue;
                bool mine = sn.name.empty() ? false : sn.name == s.id;
                if (sn.name.empty()) {
                    int wi = -1;
                    mine = find_screen(set, sn.ui, &wi) == &s;
                }
                if (!mine)
                    continue;
                any = true;
                claimed[k] = true;
                validate_snapshot(s, sn.ui, -1, nullptr, nullptr, sn.origin, out);
            }
            if (in.snapshots_given && !any)
                out->add(Check::NoSnapshot, s.profile, s.id, s.origin, "$",
                         "no snapshot for this screen: coverage not checked");
        }
    }
    for (size_t k = 0; k < in.snapshots.size(); ++k)
        if (!claimed[k] && (in.snapshots[k].profile.empty() || has(in.snapshots[k].profile)))
            out->add(Check::SnapshotUnmatched, in.snapshots[k].profile, in.snapshots[k].name,
                     in.snapshots[k].origin, "$", "no screen graph claims this snapshot");
    if (in.bindings) {
        std::vector<const Snapshot *> snaps;
        for (const Snapshot &s : in.snapshots)
            snaps.push_back(&s);
        validate_binding_data(*in.bindings, snaps, out);
    } else {
        out->add(Check::CheckSkipped, "", "", "", "",
                 "stick-click rule and interface-bar coverage skipped: no bindings (L06) loaded");
    }
}

} // namespace focus
} // namespace fgp
