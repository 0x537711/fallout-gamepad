/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Controls help table from the live bindings (help.h). */

#include "widgets/help.h"

#include "config/config.h"
#include "context/context.h"
#include "input/bindings.h"
#include "input/gesture.h"
#include "overlay/glyphs.h"
#include "tuning/tunables.h"

#include "cJSON.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>

namespace fgp {
namespace help {

namespace {

constexpr int kInputs = gesture::kInputCount;
const char kSep[] = "  \xC2\xB7  "; /* "  ·  " */

struct Group {
    std::string id, glyph;
    std::vector<int> inputs;
};

struct CtxData {
    std::string title;
    std::map<std::string, std::string> actions;
};

/* The merged "help" objects of every layer. */
struct Data {
    std::map<std::string, std::string> actions, roles, slots, inputs, words;
    std::vector<Group> groups;
    std::map<std::string, CtxData> contexts;
    std::vector<std::string> hidden, via_menu;
};

void merge_strings(const cJSON *o, std::map<std::string, std::string> *out) {
    if (!cJSON_IsObject(o))
        return;
    for (const cJSON *m = o->child; m; m = m->next)
        if (cJSON_IsString(m))
            (*out)[m->string] = m->valuestring;
}

void replace_list(const cJSON *a, std::vector<std::string> *out) {
    if (!cJSON_IsArray(a))
        return;
    out->clear();
    for (const cJSON *e = a->child; e; e = e->next)
        if (cJSON_IsString(e))
            out->push_back(e->valuestring);
}

Data load(Ctx &ctx) {
    Data d;
    for (const config::Doc &doc : config::docs(ctx)) {
        const cJSON *h = cJSON_GetObjectItemCaseSensitive(doc.root, "help");
        if (!cJSON_IsObject(h))
            continue;
        merge_strings(cJSON_GetObjectItemCaseSensitive(h, "actions"), &d.actions);
        merge_strings(cJSON_GetObjectItemCaseSensitive(h, "roles"), &d.roles);
        merge_strings(cJSON_GetObjectItemCaseSensitive(h, "slots"), &d.slots);
        merge_strings(cJSON_GetObjectItemCaseSensitive(h, "inputs"), &d.inputs);
        merge_strings(cJSON_GetObjectItemCaseSensitive(h, "words"), &d.words);
        replace_list(cJSON_GetObjectItemCaseSensitive(h, "hidden"), &d.hidden);
        replace_list(cJSON_GetObjectItemCaseSensitive(h, "via_menu"), &d.via_menu);
        const cJSON *groups = cJSON_GetObjectItemCaseSensitive(h, "groups");
        if (cJSON_IsArray(groups)) {
            d.groups.clear();
            for (const cJSON *g = groups->child; g; g = g->next) {
                const cJSON *id = cJSON_GetObjectItemCaseSensitive(g, "id");
                const cJSON *glyph = cJSON_GetObjectItemCaseSensitive(g, "glyph");
                const cJSON *ins = cJSON_GetObjectItemCaseSensitive(g, "inputs");
                if (!cJSON_IsString(id) || !cJSON_IsArray(ins))
                    continue;
                Group gr;
                gr.id = id->valuestring;
                gr.glyph = cJSON_IsString(glyph) ? glyph->valuestring : "";
                bool ok = cJSON_GetArraySize(ins) > 0;
                for (const cJSON *e = ins->child; e && ok; e = e->next) {
                    const int i = cJSON_IsString(e) ? bindings::input_index(e->valuestring) : -1;
                    ok = i >= 0;
                    gr.inputs.push_back(i);
                }
                if (ok)
                    d.groups.push_back(gr);
                else
                    logf(ctx, FGP_LOG_WARN, "help: %s: group '%s' names an unknown input",
                         doc.origin.c_str(), gr.id.c_str());
            }
        }
        const cJSON *cs = cJSON_GetObjectItemCaseSensitive(h, "contexts");
        if (cJSON_IsObject(cs))
            for (const cJSON *c = cs->child; c; c = c->next) {
                CtxData &cd = d.contexts[c->string];
                const cJSON *t = cJSON_GetObjectItemCaseSensitive(c, "title");
                if (cJSON_IsString(t))
                    cd.title = t->valuestring;
                merge_strings(cJSON_GetObjectItemCaseSensitive(c, "actions"), &cd.actions);
            }
    }
    return d;
}

std::string word(const Data &d, const char *key, const char *fallback) {
    auto it = d.words.find(key);
    return it != d.words.end() ? it->second : std::string(fallback);
}

std::string subst(std::string s, const char *key, const std::string &val) {
    const std::string k = std::string("{") + key + "}";
    for (size_t p = s.find(k); p != std::string::npos; p = s.find(k, p + val.size()))
        s.replace(p, k.size(), val);
    return s;
}

/* ---- the effective table of one context ---- */

struct Eff {
    const bindings::Binding *b[kInputs];
    bindings::Role role[2];
    bool operator==(const Eff &o) const {
        for (int i = 0; i < kInputs; ++i)
            if (b[i] != o.b[i])
                return false;
        return role[0] == o.role[0] && role[1] == o.role[1];
    }
};

Eff effective(Ctx &ctx, int c) {
    Eff e;
    for (int i = 0; i < kInputs; ++i) {
        const bindings::Binding *b = bindings::lookup_in(ctx, c, i);
        e.b[i] = b && !b->none ? b : nullptr;
    }
    e.role[0] = bindings::stick_role_in(ctx, c, bindings::Stick::Left);
    e.role[1] = bindings::stick_role_in(ctx, c, bindings::Stick::Right);
    return e;
}

bool binds(const bindings::Action &a, const std::string &id) {
    if (a.text == id || (a.kind == bindings::ActKind::Named && a.name == id))
        return true;
    for (const bindings::Action &i : a.items)
        if (binds(i, id))
            return true;
    return false;
}

/* The first logical input that binds `action` in any context (contexts.json order), or -1. */
int input_binding(Ctx &ctx, const std::string &action) {
    const int n = context::count(ctx);
    for (int c = 0; c < n; ++c)
        for (int i = 0; i < kInputs; ++i) {
            const bindings::Binding *b = bindings::lookup_in(ctx, c, i);
            if (!b || b->none)
                continue;
            for (const bindings::Action &a : b->act)
                if (a.kind != bindings::ActKind::None && binds(a, action))
                    return i;
        }
    return -1;
}

bool shown(Ctx &ctx, const Data &d, int c) {
    const context::Def *def = context::def(ctx, c);
    if (!def)
        return false;
    if (std::find(d.hidden.begin(), d.hidden.end(), def->id) != d.hidden.end())
        return false;
    if (!def->overlay)
        return context::resolvable(ctx, c);
    for (const std::string &a : def->pushed_by)
        if (input_binding(ctx, a) >= 0)
            return true;
    return false;
}

/* ---- physical names ---- */

struct Phys {
    std::string glyph, text;
};

std::string input_text(const Data &d, const std::string &name) {
    auto it = d.inputs.find(name);
    return it != d.inputs.end() ? it->second : name;
}

Phys phys_input(Ctx &ctx, const Data &d, int logical) {
    Phys p;
    const std::string name = bindings::physical_name(ctx, logical, nullptr);
    if (name.empty()) {
        p.text = input_text(d, gesture::input_name(logical));
        return p;
    }
    p.glyph = overlay::glyph_for_input(name); /* rs_left / rs_right have art since B2 */
    p.text = input_text(d, name);
    return p;
}

/* "ls" / "rs" for the physical stick of logical stick `s`. */
std::string phys_stick(Ctx &ctx, int s) {
    const bool left = (s == 0) != bindings::sticks_swapped(ctx);
    return left ? "ls" : "rs";
}

std::string swap_glyph(Ctx &ctx, const std::string &g) {
    if (!bindings::sticks_swapped(ctx))
        return g;
    if (g == "ls")
        return "rs";
    if (g == "rs")
        return "ls";
    return g;
}

/* ---- labels ---- */

struct Labeler {
    Ctx &ctx;
    const Data &d;
    std::vector<int> chain; /* the section's first member, then its ancestors */

    bool find(const std::string &text, std::string *out) const {
        for (int c : chain) {
            auto it = d.contexts.find(context::id_of(ctx, c));
            if (it == d.contexts.end())
                continue;
            auto a = it->second.actions.find(text);
            if (a != it->second.actions.end()) {
                *out = a->second;
                return true;
            }
        }
        auto a = d.actions.find(text);
        if (a != d.actions.end()) {
            *out = a->second;
            return true;
        }
        return false;
    }

    std::string label(const bindings::Binding &b, const bindings::Action &a, bool *raw) const {
        if (!b.label.empty())
            return b.label;
        std::string out;
        if (find(a.text, &out))
            return out;
        if (a.kind == bindings::ActKind::Seq && !a.items.empty()) {
            std::string s;
            for (const bindings::Action &i : a.items) {
                std::string l;
                if (!find(i.text, &l)) {
                    *raw = true;
                    l = i.text;
                }
                s += (s.empty() ? "" : ", ") + l;
            }
            return s;
        }
        *raw = true;
        return a.text;
    }
};

const bindings::Slot kSlotOrder[] = {bindings::Slot::Press, bindings::Slot::Tap,
                                     bindings::Slot::Hold,  bindings::Slot::Confirm,
                                     bindings::Slot::Wheel, bindings::Slot::Held};

std::string slot_part(const Data &d, bindings::Slot s, const std::string &label) {
    auto it = d.slots.find(bindings::slot_name(s));
    const std::string w = it != d.slots.end() ? it->second : std::string();
    return w.empty() ? label : w + ": " + label;
}

bool all_unresolved(const bindings::Binding &b) {
    bool any = false;
    for (const bindings::Action &a : b.act) {
        if (a.kind == bindings::ActKind::None)
            continue;
        any = true;
        if (!((a.kind == bindings::ActKind::Host || a.kind == bindings::ActKind::Key) &&
              !a.resolved))
            return false;
    }
    return any;
}

std::string detail(Ctx &ctx, const Data &d, const bindings::Binding &b) {
    std::vector<std::string> parts;
    const gesture::Kind k = b.spec.kind;
    bool long_slot = false;
    for (bindings::Slot s : {bindings::Slot::Hold, bindings::Slot::Confirm, bindings::Slot::Wheel,
                             bindings::Slot::Held})
        long_slot = long_slot || b.act[int(s)].kind != bindings::ActKind::None;
    /* a held mode without a tap engages on the press (gesture.cc): no hold time to show */
    if (k == gesture::Kind::HeldMode && !b.spec.tap)
        long_slot = false;
    if (long_slot && (k == gesture::Kind::TapHold || k == gesture::Kind::HoldConfirm ||
                      k == gesture::Kind::HoldRelease || k == gesture::Kind::HeldMode)) {
        /* gesture.cc set_spec: threshold default hold.face_ms (triggers hold.rt_ms); the
           confirm time defaults to the threshold; every hold time is scaled by hold.scale */
        std::string key = b.threshold;
        if (key.empty())
            key =
                b.input == gesture::kLT || b.input == gesture::kRT ? "hold.rt_ms" : "hold.face_ms";
        if (k == gesture::Kind::HoldConfirm && !b.confirm.empty())
            key = b.confirm;
        const int idx = tunables::find(ctx, key.c_str());
        if (idx >= 0) {
            const double ms = tunables::value(ctx, idx) * tunables::get(ctx, "hold.scale", 1);
            std::string s = word(d, "hold", "hold {ms} ms ({key})");
            s = subst(s, "ms", std::to_string(static_cast<long>(std::lround(ms))));
            parts.push_back(subst(s, "key", key));
        }
    }
    if (b.spec.repeat != gesture::Repeat::None)
        parts.push_back(word(d, "repeat", "repeats while held"));
    if (b.spec.aim == gesture::AimStick::Either) {
        parts.push_back(word(d, "either", "either stick steers"));
    } else if (b.spec.aim != gesture::AimStick::None) {
        const std::string st = phys_stick(ctx, b.spec.aim == gesture::AimStick::Left ? 0 : 1);
        parts.push_back(subst(word(d, "steers", "{stick} steers"), "stick", input_text(d, st)));
    }
    if (b.spec.toggle)
        parts.push_back(subst(word(d, "toggle", "stays open; {a} picks"), "a",
                              phys_input(ctx, d, FGP_BTN_SOUTH).text));
    std::string out;
    for (const std::string &p : parts)
        out += (out.empty() ? "" : "; ") + p;
    return out;
}

bool same_shape(const bindings::Binding &a, const bindings::Binding &b) {
    if (a.spec.kind != b.spec.kind)
        return false;
    for (int s = 0; s < int(bindings::Slot::Count); ++s)
        if ((a.act[s].kind == bindings::ActKind::None) !=
            (b.act[s].kind == bindings::ActKind::None))
            return false;
    return true;
}

void rows_of(Ctx &ctx, const Data &d, const Labeler &lb, const Eff &e, Section *sec) {
    bool used[kInputs] = {};

    /* 1. groups */
    for (const Group &g : d.groups) {
        bool ok = true;
        for (int i : g.inputs)
            ok = ok && e.b[i] && !used[i] && same_shape(*e.b[i], *e.b[g.inputs[0]]);
        if (!ok)
            continue;
        Row r;
        r.id = sanitize(g.id);
        r.inputs = g.inputs;
        r.glyph = swap_glyph(ctx, g.glyph);
        r.input_text = input_text(d, r.glyph.empty() ? g.id : r.glyph);
        const bindings::Binding &first = *e.b[g.inputs[0]];
        std::string text;
        for (bindings::Slot s : kSlotOrder) {
            if (first.act[int(s)].kind == bindings::ActKind::None)
                continue;
            std::string key, label;
            for (int i : g.inputs)
                key += (key.empty() ? "" : ",") + e.b[i]->act[int(s)].text;
            if (!lb.find(key, &label)) {
                text.clear();
                break;
            }
            text += (text.empty() ? "" : kSep) + slot_part(d, s, label);
        }
        /* a group says one thing for its inputs (help.actions has the joined key); else the
           smaller groups or one row per input say it better (world map: D-pad up/down move
           focus, left/right step places) */
        if (text.empty())
            continue;
        r.text = text;
        r.detail = detail(ctx, d, first);
        r.dim = true;
        for (int i : g.inputs) {
            used[i] = true;
            r.dim = r.dim && all_unresolved(*e.b[i]);
        }
        sec->rows.push_back(r);
    }

    /* 2. every remaining bound input */
    for (int i = 0; i < kInputs; ++i) {
        if (!e.b[i] || used[i])
            continue;
        const bindings::Binding &b = *e.b[i];
        Row r;
        r.id = sanitize(gesture::input_name(i));
        r.inputs = {i};
        const Phys p = phys_input(ctx, d, i);
        r.glyph = p.glyph;
        r.input_text = p.text;
        for (bindings::Slot s : kSlotOrder) {
            const bindings::Action &a = b.act[int(s)];
            if (a.kind == bindings::ActKind::None)
                continue;
            r.text += (r.text.empty() ? "" : kSep) + slot_part(d, s, lb.label(b, a, &r.raw));
        }
        r.detail = detail(ctx, d, b);
        r.dim = all_unresolved(b);
        used[i] = true;
        sec->rows.push_back(r);
    }

    /* 3. stick roles (nav is carried out by the ls_* bindings above) */
    for (int s = 0; s < 2; ++s) {
        const bindings::Role role = e.role[s];
        if (role == bindings::Role::Off || role == bindings::Role::Nav ||
            role == bindings::Role::Inherit)
            continue;
        Row r;
        r.id = s == 0 ? "stick_ls" : "stick_rs";
        r.stick = s;
        r.glyph = phys_stick(ctx, s);
        r.input_text = input_text(d, r.glyph);
        auto it = d.roles.find(bindings::role_name(role));
        if (it != d.roles.end()) {
            r.text = it->second;
        } else {
            r.text = bindings::role_name(role);
            r.raw = true;
        }
        sec->rows.push_back(r);
    }
}

std::string title_of(Ctx &ctx, const Data &d, int c) {
    const char *id = context::id_of(ctx, c);
    auto it = d.contexts.find(id);
    std::string t = it != d.contexts.end() && !it->second.title.empty() ? it->second.title : id;
    if (t.find("{held}") != std::string::npos) {
        std::string held;
        if (const context::Def *def = context::def(ctx, c))
            for (const std::string &a : def->pushed_by) {
                const int in = input_binding(ctx, a);
                if (in >= 0) {
                    held = phys_input(ctx, d, in).text;
                    break;
                }
            }
        t = subst(t, "held", held);
    }
    return t;
}

std::vector<int> ancestors(Ctx &ctx, int c) {
    std::vector<int> out;
    for (int n = 0; c >= 0 && n <= context::count(ctx); ++n) {
        out.push_back(c);
        const context::Def *d = context::def(ctx, c);
        c = d ? d->parent_index : -1;
    }
    return out;
}

void put(std::string &out, const char *s) {
    out += s;
}

uint64_t fnv1a(const std::string &s) {
    uint64_t h = 1469598103934665603ull;
    for (unsigned char c : s) {
        h ^= c;
        h *= 1099511628211ull;
    }
    return h;
}

} // namespace

std::string sanitize(const std::string &s) {
    std::string out;
    for (char c : s) {
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'))
            out += c;
        else if (c >= 'A' && c <= 'Z')
            out += static_cast<char>(c - 'A' + 'a');
        else
            out += '_';
    }
    return out;
}

Table build(Ctx &ctx) {
    Table t;
    const Data d = load(ctx);
    t.via_menu = d.via_menu;
    t.dim_word = word(d, "dim", "(not in this game)");
    const int n = context::count(ctx);
    std::vector<Eff> effs;
    for (int c = 0; c < n; ++c) {
        if (!shown(ctx, d, c))
            continue;
        const Eff e = effective(ctx, c);
        size_t k = 0;
        while (k < effs.size() && !(effs[k] == e))
            ++k;
        if (k == effs.size()) {
            effs.push_back(e);
            t.sections.emplace_back();
        }
        t.sections[k].contexts.push_back(c);
        t.sections[k].context_ids.push_back(context::id_of(ctx, c));
    }
    std::map<std::string, int> used_ids;
    for (size_t k = 0; k < t.sections.size(); ++k) {
        Section &s = t.sections[k];
        const int first = s.contexts.front();
        s.id = sanitize(context::id_of(ctx, first));
        if (used_ids[s.id]++)
            s.id += "_" + std::to_string(used_ids[s.id]);
        if (s.contexts.size() == 1) {
            s.title = title_of(ctx, d, first);
        } else {
            /* the deepest common ancestor of the members */
            int common = -1;
            for (int a : ancestors(ctx, first)) {
                bool all = true;
                for (int m : s.contexts) {
                    const std::vector<int> ch = ancestors(ctx, m);
                    all = all && std::find(ch.begin(), ch.end(), a) != ch.end();
                }
                if (all) {
                    common = a;
                    break;
                }
            }
            s.title = common >= 0 ? title_of(ctx, d, common) : title_of(ctx, d, first);
            std::string also;
            for (int m : s.contexts)
                also += (also.empty() ? "" : ", ") + title_of(ctx, d, m);
            s.also = word(d, "also", "Also: ") + also;
        }
        Labeler lb{ctx, d, ancestors(ctx, first)};
        rows_of(ctx, d, lb, effs[k], &s);
    }
    t.signature = fnv1a(to_text(t));
    return t;
}

std::string to_text(const Table &t) {
    std::string out;
    for (const Section &s : t.sections) {
        put(out, "== ");
        out += s.id + ": " + s.title + "\n";
        if (!s.also.empty())
            out += "   " + s.also + "\n";
        put(out, "   contexts:");
        for (const std::string &c : s.context_ids)
            out += " " + c;
        out += "\n";
        for (const Row &r : s.rows) {
            out += "   " + r.id + " [" + (r.glyph.empty() ? "-" : r.glyph) + "] " + r.input_text +
                   " | " + r.text;
            if (!r.detail.empty())
                out += " | " + r.detail;
            if (r.dim)
                put(out, " | dim");
            out += "\n";
        }
    }
    return out;
}

int section_of(const Table &t, int c) {
    for (size_t k = 0; k < t.sections.size(); ++k)
        for (int m : t.sections[k].contexts)
            if (m == c)
                return static_cast<int>(k);
    return -1;
}

} // namespace help
} // namespace fgp
