/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Binding tables, remapping, presets, conflict checks and action dispatch (bindings.h). */

#include "input/bindings.h"
#include "overlay/hud.h"

#include "config/config.h"
#include "config/embedded.h"
#include "config/json.h"
#include "device/device.h"
#include "tuning/tunables.h"

#include "cJSON.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <new>
#include <set>

extern const fgp::Module fgp_module_bindings;

namespace fgp {
namespace bindings {

namespace {

constexpr int kInputs = gesture::kInputCount;
constexpr double kUsPerMs = 1000.0;
const char kDefaultPreset[] = "default";
const char kWheelPrefix[] = "radial.open:";
constexpr int kSticks = 2; /* ls, rs */

/* Named actions of the UX vocabulary (UX §2.3-§2.7, §4.3-§4.23, architecture §3.2). Anything
 * else is a load error, so a typo cannot silently unbind a button. */
const char *const kVocabulary[] = {"nav.up",
                                   "nav.down",
                                   "nav.left",
                                   "nav.right",
                                   "nav.activate",
                                   "nav.back",
                                   "nav.secondary",
                                   "nav.tertiary",
                                   "nav.region_prev",
                                   "nav.region_next",
                                   "nav.page_up",
                                   "nav.page_down",
                                   "nav.scroll_up",
                                   "nav.scroll_down",
                                   "nav.commit",
                                   "nav.hold_menu",
                                   "log.focus",
                                   "world.move",
                                   "world.interact",
                                   "world.cancel",
                                   "world.look",
                                   "dest.move",
                                   "camera.look",
                                   "camera.look_toggle",
                                   "camera.center",
                                   "target.prev",
                                   "target.next",
                                   "target.loot",
                                   "target.prev_loot",
                                   "target.next_loot",
                                   "select.browse",
                                   "select.cancel",
                                   "select.page_prev",
                                   "select.page_next",
                                   "attack.fire",
                                   "attack.aimed",
                                   "radial.open:object",
                                   "radial.open:shortcuts",
                                   "radial.open:item",
                                   "radial.pick",
                                   "radial.close",
                                   "targeting.confirm",
                                   "targeting.cancel",
                                   "combat.end",
                                   "combat.approach",
                                   "combat.end_turn_ask",
                                   "worldmap.activate",
                                   "worldmap.cancel",
                                   "worldmap.town",
                                   "worldmap.place_prev",
                                   "worldmap.place_next",
                                   "fallback.digit",
                                   "fallback.right_click",
                                   "libscreen.open:controller",
                                   "libscreen.open:tuning",
                                   "libscreen.open:help"};

struct CmdName {
    const char *name;
    int32_t type;
};
const CmdName kCmds[] = {
    {"interact", FGP_CMD_INTERACT},   {"look", FGP_CMD_LOOK},
    {"stop_move", FGP_CMD_STOP_MOVE}, {"scroll_map", FGP_CMD_SCROLL_MAP},
    {"center_on", FGP_CMD_CENTER_ON}, {"worldmap_scroll", FGP_CMD_WORLDMAP_SCROLL}};

const char *const kRoleNames[] = {"inherit", "off", "walk",   "dest", "steer_party",
                                  "select",  "pan", "scroll", "nav",  "wheel"};

/* ---- merged raw data ---- */

struct RawEntry {
    const cJSON *json = nullptr;
    std::string origin, path;
    bool base = false; /* from default.json or the preset */
};

struct RawCtx {
    RawEntry inputs[kInputs];
    RawEntry base_inputs[kInputs]; /* the default+preset value, for reverting user diffs */
    Role role[kSticks] = {Role::Inherit, Role::Inherit};
    Role base_role[kSticks] = {Role::Inherit, Role::Inherit};
};

struct State {
    /* data */
    cJSON *default_doc = nullptr;
    cJSON *preset_doc = nullptr;
    std::string preset_name = kDefaultPreset, preset_override, preset_doc_name;
    std::map<std::string, RawCtx> raw;
    std::vector<Binding> table, prev_table;
    int32_t id_base = 0, prev_base = 0;
    std::vector<int> cell;   /* context * kInputs + input -> table index, -1 */
    std::vector<Role> roles; /* context * 2 (as defined, may be Inherit) */
    int remap[kInputs];
    bool remapped = false;
    bool swap_sticks = false;
    std::vector<Issue> issues;
    std::set<std::string> logged;
    uint32_t cfg_gen = 0, ctx_data_gen = 0, tun_gen = 0, chain_gen = 0;
    uint32_t generation = 0; /* bumped by every load() */
    bool loaded = false;
    bool specs_dirty = true;

    /* runtime */
    std::vector<ActionEvent> events;
    std::vector<fgp_command> queue;
    uint64_t wait_dropped = 0; /* commands dropped at a FGP_PHASE_COMBAT_WAIT safe point (F1) */
    bool movie_armed = false;
    uint64_t movie_until = 0;
    std::vector<int32_t> keys_down;
    uint32_t rs_dirs = 0;
    int t_skip_window = -1, t_menu_engage = -1, t_menu_release = -1, t_wheel_steer = -1;
};

const std::vector<ActionEvent> kNoEvents;
const std::vector<Issue> kNoIssues;

State *st_of(Ctx &ctx) {
    return module_state<State>(ctx, fgp_module_bindings);
}

void issue(State &st, bool error, const char *code, const std::string &origin,
           const std::string &path, const std::string &msg) {
    st.issues.push_back(Issue{error, code, origin + ": " + path, msg});
}

/* Log the issues that were not logged before (a recompile after a tunable change finds the
 * same ones again). */
void log_issues(Ctx &ctx, State &st) {
    for (const Issue &is : st.issues) {
        std::string k = is.code + "|" + is.where + "|" + is.message;
        if (!st.logged.insert(k).second)
            continue;
        logf(ctx, is.error ? FGP_LOG_ERROR : FGP_LOG_WARN, "bindings: %s: %s [%s]",
             is.where.c_str(), is.message.c_str(), is.code.c_str());
    }
}

bool parse_role(const char *s, Role *r) {
    for (size_t i = 1; i < sizeof kRoleNames / sizeof kRoleNames[0]; ++i) {
        if (!std::strcmp(s, kRoleNames[i])) {
            *r = Role(i);
            return true;
        }
    }
    return false;
}

bool in_vocabulary(const std::string &id) {
    for (const char *v : kVocabulary)
        if (id == v)
            return true;
    return false;
}

std::string trim(const std::string &s) {
    size_t a = s.find_first_not_of(" \t"), b = s.find_last_not_of(" \t");
    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

bool parse_int(const std::string &s, int32_t *out) {
    if (s.empty())
        return false;
    char *end = nullptr;
    long v = std::strtol(s.c_str(), &end, 0);
    if (!end || *end)
        return false;
    *out = int32_t(v);
    return true;
}

struct Where {
    const std::string &origin;
    std::string path;
    bool pending;
};

/* Parse one action string. Problems become issues (errors, or warnings when pending). Returns
 * false when the action is unusable. */
bool parse_action(Ctx &ctx, State &st, const Where &w, const std::string &text, Action *a) {
    *a = Action();
    a->text = text;
    bool err = !w.pending;
    std::string rest;
    auto starts = [&](const char *p) {
        size_t n = std::strlen(p);
        if (text.compare(0, n, p) != 0)
            return false;
        rest = text.substr(n);
        return true;
    };
    if (text == "none") {
        a->kind = ActKind::None;
        return true;
    }
    if (starts("key:")) {
        a->kind = ActKind::Key;
        a->name = rest;
        a->code = ctx.host.resolve_key ? ctx.host.resolve_key(ctx.host.user, a->name.c_str()) : -1;
        if (a->code < 0) {
            a->resolved = false;
            issue(st, err, "bind.unresolved_key", w.origin, w.path,
                  "the host does not know key '" + a->name + "'");
            return false;
        }
        return true;
    }
    if (starts("host:")) {
        a->kind = ActKind::Host;
        a->name = rest;
        a->code =
            ctx.host.resolve_action ? ctx.host.resolve_action(ctx.host.user, a->name.c_str()) : -1;
        if (a->code < 0) {
            a->resolved = false;
            issue(st, err, "bind.unresolved_host", w.origin, w.path,
                  "the host does not know action '" + a->name + "'");
            return false;
        }
        return true;
    }
    if (starts("cmd:")) {
        a->kind = ActKind::Cmd;
        std::vector<std::string> parts;
        size_t pos = 0;
        while (true) {
            size_t c = rest.find(':', pos);
            parts.push_back(rest.substr(pos, c == std::string::npos ? std::string::npos : c - pos));
            if (c == std::string::npos)
                break;
            pos = c + 1;
        }
        a->name = parts[0];
        for (const CmdName &c : kCmds)
            if (a->name == c.name)
                a->code = c.type;
        int32_t *args[] = {&a->arg, &a->arg2};
        bool ok = a->code >= 0 && parts.size() <= 1 + sizeof args / sizeof args[0];
        for (size_t i = 1; ok && i < parts.size(); ++i)
            ok = parse_int(parts[i], args[i - 1]);
        if (!ok) {
            issue(st, true, "bind.bad_action", w.origin, w.path,
                  "bad command '" + text + "' (cmd:<type>[:arg[:arg2]])");
            return false;
        }
        return true;
    }
    if (starts("seq:")) {
        std::string body = trim(rest);
        if (body.empty() || body.front() != '[' || body.back() != ']' || body.size() == 1) {
            issue(st, true, "bind.bad_action", w.origin, w.path,
                  "a sequence is seq:[action,action,...]");
            return false;
        }
        body = body.substr(1, body.size() - 1 - 1);
        a->kind = ActKind::Seq;
        size_t pos = 0;
        while (pos <= body.size()) {
            size_t c = body.find(',', pos);
            std::string item =
                trim(body.substr(pos, c == std::string::npos ? std::string::npos : c - pos));
            Action child;
            if (item.empty() || !parse_action(ctx, st, w, item, &child) ||
                child.kind == ActKind::None) {
                if (item.empty())
                    issue(st, true, "bind.bad_action", w.origin, w.path, "empty sequence item");
                return false;
            }
            a->items.push_back(child);
            if (c == std::string::npos)
                break;
            pos = c + 1;
        }
        return true;
    }
    if (starts("movie.skip:")) {
        a->kind = ActKind::MovieSkip;
        a->name = "movie.skip";
        Action inner;
        if (!parse_action(ctx, st, w, rest, &inner) || inner.kind == ActKind::None)
            return false;
        a->items.push_back(inner);
        return true;
    }
    a->kind = ActKind::Named;
    a->name = text;
    if (!in_vocabulary(text)) {
        issue(st, err, "bind.unknown_action", w.origin, w.path, "unknown action '" + text + "'");
        return err ? false : true;
    }
    return true;
}

/* A JSON action: string or array (a sequence). */
bool parse_json_action(Ctx &ctx, State &st, const Where &w, const cJSON *v, Action *a) {
    if (cJSON_IsString(v))
        return parse_action(ctx, st, w, v->valuestring, a);
    if (cJSON_IsArray(v) && cJSON_GetArraySize(v) > 0) {
        *a = Action();
        a->kind = ActKind::Seq;
        int i = 0;
        for (const cJSON *e = v->child; e; e = e->next, ++i) {
            Action child;
            Where cw{w.origin, json::index(w.path, i), w.pending};
            if (!cJSON_IsString(e)) {
                issue(st, true, "bind.bad_action", w.origin, cw.path, "expected a string");
                return false;
            }
            if (!parse_action(ctx, st, cw, e->valuestring, &child) || child.kind == ActKind::None)
                return false;
            a->text += (i ? "," : "") + child.text;
            a->items.push_back(child);
        }
        a->text = "seq:[" + a->text + "]";
        return true;
    }
    issue(st, true, "bind.bad_action", w.origin, w.path,
          std::string("expected an action string or array, got ") + json::type_name(v));
    return false;
}

const char *const kBodyKeys[] = {"press",  "repeat",  "tap",       "hold",    "hold_confirm",
                                 "wheel",  "held",    "threshold", "confirm", "aim",
                                 "toggle", "pending", "label",     "note",    "variants"};

/* Choose the variant of an entry object for the current tunables. */
const cJSON *select_variant(Ctx &ctx, State &st, const RawEntry &re, const cJSON *o,
                            std::string *path) {
    const cJSON *vars = cJSON_GetObjectItemCaseSensitive(o, "variants");
    if (!vars)
        return o;
    std::string vp = json::member(*path, "variants");
    const cJSON *key = cJSON_GetObjectItemCaseSensitive(vars, "tunable");
    if (!cJSON_IsObject(vars) || !cJSON_IsString(key)) {
        issue(st, true, "bind.variant", re.origin, vp, "variants need a \"tunable\" key");
        return o;
    }
    int idx = tunables::find(ctx, key->valuestring);
    const tunables::Def *d = tunables::def(ctx, idx);
    if (!d || (d->type != tunables::Type::Enum && d->type != tunables::Type::Bool)) {
        issue(st, true, "bind.unknown_tunable", re.origin, json::member(vp, "tunable"),
              std::string("'") + key->valuestring + "' is not an enum or bool tunable");
        return o;
    }
    std::string value;
    double v = tunables::value(ctx, idx);
    if (d->type == tunables::Type::Bool) {
        value = v != 0 ? "true" : "false";
    } else {
        size_t i = size_t(v);
        value = i < d->values.size() ? d->values[i] : std::string();
    }
    for (const cJSON *m = vars->child; m; m = m->next) {
        if (!std::strcmp(m->string, "tunable"))
            continue;
        bool known = d->type == tunables::Type::Bool
                         ? (!std::strcmp(m->string, "true") || !std::strcmp(m->string, "false"))
                         : false;
        for (const std::string &n : d->values)
            known = known || n == m->string;
        if (!known)
            issue(st, false, "bind.variant", re.origin, json::member(vp, m->string),
                  std::string("'") + m->string + "' is not a value of " + key->valuestring);
    }
    const cJSON *pick = cJSON_GetObjectItemCaseSensitive(vars, value.c_str());
    if (!pick)
        return o;
    if (!cJSON_IsObject(pick)) {
        issue(st, true, "bind.variant", re.origin, json::member(vp, value.c_str()),
              "a variant is an entry object");
        return o;
    }
    *path = json::member(vp, value.c_str());
    return pick;
}

bool tunable_key_ok(Ctx &ctx, State &st, const RawEntry &re, const std::string &path,
                    const cJSON *v, std::string *out) {
    if (!v)
        return true;
    if (!cJSON_IsString(v) || tunables::find(ctx, v->valuestring) < 0) {
        issue(st, true, "bind.unknown_tunable", re.origin, path,
              cJSON_IsString(v) ? std::string("unknown tunable '") + v->valuestring + "'"
                                : std::string("expected a tunable key"));
        return false;
    }
    *out = v->valuestring;
    return true;
}

/* Compile one raw entry into *b. false: the entry is unusable (issues recorded). */
bool compile_entry(Ctx &ctx, State &st, int cidx, int input, Role rs_role, const RawEntry &re,
                   Binding *b) {
    *b = Binding();
    b->input = input;
    b->context = cidx;
    b->origin = re.origin;
    b->path = re.path;
    const cJSON *j = re.json;

    /* stick clicks (UX §2.2, §5.4) */
    if (input == FGP_BTN_LSTICK || input == FGP_BTN_RSTICK) {
        bool none = cJSON_IsString(j) && !std::strcmp(j->valuestring, "none");
        if (!none && input == FGP_BTN_LSTICK) {
            issue(st, true, "bind.stick_click", re.origin, re.path,
                  "L3 cannot be bound: the left stick always steers something (UX §2.2)");
            return false;
        }
        if (!none && rs_role != Role::Off) {
            issue(st, true, "bind.stick_click", re.origin, re.path,
                  std::string("R3 cannot be bound where the right stick has a job (") +
                      role_name(rs_role) + ") (UX §2.2)");
            return false;
        }
    }

    if (cJSON_IsString(j) || cJSON_IsArray(j)) {
        if (cJSON_IsString(j) && !std::strcmp(j->valuestring, "none")) {
            b->none = true;
            return true;
        }
        Where w{re.origin, re.path, false};
        if (!parse_json_action(ctx, st, w, j, &b->act[int(Slot::Press)]))
            return false;
        b->spec.kind = gesture::Kind::Press;
        return true;
    }
    if (!cJSON_IsObject(j)) {
        issue(st, true, "bind.bad_entry", re.origin, re.path,
              std::string("expected an action or an object, got ") + json::type_name(j));
        return false;
    }
    std::string path = re.path;
    const cJSON *o = select_variant(ctx, st, re, j, &path);
    for (const cJSON *m = o->child; m; m = m->next) {
        bool known = false;
        for (const char *k : kBodyKeys)
            known = known || !std::strcmp(m->string, k);
        if (!known || (o != j && !std::strcmp(m->string, "variants"))) {
            issue(st, true, "bind.bad_entry", re.origin, json::member(path, m->string),
                  "unknown member");
            return false;
        }
    }
    const cJSON *pend = cJSON_GetObjectItemCaseSensitive(o, "pending");
    b->pending = cJSON_IsTrue(pend);
    const cJSON *label = cJSON_GetObjectItemCaseSensitive(o, "label");
    if (cJSON_IsString(label))
        b->label = label->valuestring;

    static const struct {
        const char *key;
        Slot slot;
    } kSlots[] = {{"press", Slot::Press},          {"tap", Slot::Tap},     {"hold", Slot::Hold},
                  {"hold_confirm", Slot::Confirm}, {"wheel", Slot::Wheel}, {"held", Slot::Held}};
    bool has[int(Slot::Count)] = {};
    for (const auto &s : kSlots) {
        const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, s.key);
        if (!v)
            continue;
        Where w{re.origin, json::member(path, s.key), b->pending};
        Action a;
        if (!parse_json_action(ctx, st, w, v, &a))
            return false;
        if (a.kind == ActKind::None)
            continue;
        b->act[int(s.slot)] = a;
        has[int(s.slot)] = true;
    }
    int long_shapes = int(has[int(Slot::Hold)]) + int(has[int(Slot::Confirm)]) +
                      int(has[int(Slot::Wheel)]) + int(has[int(Slot::Held)]);
    bool any = has[int(Slot::Press)] || has[int(Slot::Tap)] || long_shapes > 0;
    if ((has[int(Slot::Press)] && (has[int(Slot::Tap)] || long_shapes > 0)) || long_shapes > 1) {
        issue(st, true, "bind.shape", re.origin, path,
              "conflicting gestures: press excludes tap/hold, and at most one of hold, "
              "hold_confirm, wheel, held");
        return false;
    }
    if (!any) {
        b->none = true; /* an entry that binds nothing blocks like "none" */
        return true;
    }
    gesture::Spec &sp = b->spec;
    if (has[int(Slot::Press)]) {
        sp.kind = gesture::Kind::Press;
        const cJSON *rep = cJSON_GetObjectItemCaseSensitive(o, "repeat");
        if (rep) {
            const char *r = cJSON_IsString(rep) ? rep->valuestring : "";
            if (!std::strcmp(r, "nav"))
                sp.repeat = gesture::Repeat::Nav;
            else if (!std::strcmp(r, "adjust"))
                sp.repeat = gesture::Repeat::Adjust;
            else if (std::strcmp(r, "none") != 0) {
                issue(st, true, "bind.bad_entry", re.origin, json::member(path, "repeat"),
                      "repeat is none, nav or adjust");
                return false;
            }
        }
    } else if (has[int(Slot::Wheel)]) {
        sp.kind = gesture::Kind::HoldRelease;
    } else if (has[int(Slot::Held)]) {
        sp.kind = gesture::Kind::HeldMode;
    } else if (has[int(Slot::Confirm)]) {
        sp.kind = gesture::Kind::HoldConfirm;
    } else {
        sp.kind = gesture::Kind::TapHold;
        sp.hold = has[int(Slot::Hold)];
    }
    sp.tap = has[int(Slot::Tap)];
    sp.toggle = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(o, "toggle"));
    if (!tunable_key_ok(ctx, st, re, json::member(path, "threshold"),
                        cJSON_GetObjectItemCaseSensitive(o, "threshold"), &b->threshold) ||
        !tunable_key_ok(ctx, st, re, json::member(path, "confirm"),
                        cJSON_GetObjectItemCaseSensitive(o, "confirm"), &b->confirm))
        return false;
    const cJSON *aim = cJSON_GetObjectItemCaseSensitive(o, "aim");
    if (aim) {
        const char *s = cJSON_IsString(aim) ? aim->valuestring : "";
        if (!std::strcmp(s, "left"))
            sp.aim = gesture::AimStick::Left;
        else if (!std::strcmp(s, "right"))
            sp.aim = gesture::AimStick::Right;
        else if (!std::strcmp(s, "either"))
            sp.aim = gesture::AimStick::Either;
        else {
            issue(st, true, "bind.bad_entry", re.origin, json::member(path, "aim"),
                  "aim is left, right or either");
            return false;
        }
    }
    return true;
}

/* ---- loading ---- */

cJSON *load_embedded(Ctx &ctx, State &st, const std::string &name) {
    std::string path = "bindings/" + name + ".json";
    const embedded::File *f = embedded::find(path.c_str());
    if (!f)
        return nullptr;
    std::string err;
    cJSON *root =
        config::parse_object(reinterpret_cast<const char *>(f->data), *f->len, path.c_str(), &err);
    if (!root)
        issue(st, true, "bind.parse", path, "$", err);
    (void)ctx;
    return root;
}

void merge_source(State &st, const cJSON *b, const std::string &origin, const std::string &base,
                  bool is_base) {
    if (!cJSON_IsObject(b)) {
        issue(st, true, "bind.bad_entry", origin, base, "expected an object");
        return;
    }
    const cJSON *sw = cJSON_GetObjectItemCaseSensitive(b, "swap_sticks");
    if (sw) {
        if (cJSON_IsBool(sw))
            st.swap_sticks = cJSON_IsTrue(sw);
        else
            issue(st, true, "bind.bad_entry", origin, json::member(base, "swap_sticks"),
                  "expected true or false");
    }
    const cJSON *rm = cJSON_GetObjectItemCaseSensitive(b, "remap");
    if (rm) {
        std::string rp = json::member(base, "remap");
        for (int i = 0; i < kInputs; ++i)
            st.remap[i] = i;
        st.remapped = false;
        for (const cJSON *m = cJSON_IsObject(rm) ? rm->child : nullptr; m; m = m->next) {
            std::string mp = json::member(rp, m->string);
            int from = input_index(m->string);
            int to = cJSON_IsString(m) ? input_index(m->valuestring) : -1;
            if (from < 0 || to < 0) {
                issue(st, true, "bind.unknown_input", origin, mp, "unknown input");
                continue;
            }
            if ((from == FGP_BTN_LSTICK || from == FGP_BTN_RSTICK) && to != from) {
                issue(st, true, "bind.remap_stick_click", origin, mp,
                      "a stick click cannot act as another input (UX §2.2)");
                continue;
            }
            st.remap[from] = to;
            st.remapped = st.remapped || to != from;
        }
    }
    const cJSON *cs = cJSON_GetObjectItemCaseSensitive(b, "contexts");
    if (!cs)
        return;
    std::string cp = json::member(base, "contexts");
    if (!cJSON_IsObject(cs)) {
        issue(st, true, "bind.bad_entry", origin, cp, "expected an object");
        return;
    }
    for (const cJSON *c = cs->child; c; c = c->next) {
        std::string ccp = json::member(cp, c->string);
        if (!cJSON_IsObject(c)) {
            issue(st, true, "bind.bad_entry", origin, ccp, "expected an object");
            continue;
        }
        RawCtx &rc = st.raw[c->string];
        for (const cJSON *m = c->child; m; m = m->next) {
            std::string mp = json::member(ccp, m->string);
            if (!std::strcmp(m->string, "sticks")) {
                for (const cJSON *s = cJSON_IsObject(m) ? m->child : nullptr; s; s = s->next) {
                    int which = !std::strcmp(s->string, "ls")   ? 0
                                : !std::strcmp(s->string, "rs") ? 1
                                                                : -1;
                    Role r;
                    if (which < 0 || !cJSON_IsString(s) || !parse_role(s->valuestring, &r)) {
                        issue(st, true, "bind.bad_role", origin, json::member(mp, s->string),
                              "sticks: ls/rs take off, walk, dest, steer_party, select, pan, "
                              "scroll, nav or wheel");
                        continue;
                    }
                    rc.role[which] = r;
                    if (is_base)
                        rc.base_role[which] = r;
                }
            } else if (!std::strcmp(m->string, "inputs")) {
                for (const cJSON *e = cJSON_IsObject(m) ? m->child : nullptr; e; e = e->next) {
                    std::string ep = json::member(mp, e->string);
                    int in = input_index(e->string);
                    if (in < 0) {
                        issue(st, true, "bind.unknown_input", origin, ep,
                              std::string("unknown input '") + e->string + "'");
                        continue;
                    }
                    RawEntry re{e, origin, ep, is_base};
                    rc.inputs[in] = re;
                    if (is_base)
                        rc.base_inputs[in] = re;
                }
            } else if (!std::strcmp(m->string, "provisional") || !std::strcmp(m->string, "doc")) {
                continue;
            } else {
                issue(st, true, "bind.bad_entry", origin, mp, "unknown member");
            }
        }
    }
}

Role role_in_chain(State &st, Ctx &ctx, int c, int which) {
    for (size_t steps = 0; c >= 0 && steps <= st.roles.size(); ++steps) {
        Role r = st.roles[size_t(c) * kSticks + size_t(which)];
        if (r != Role::Inherit)
            return r;
        const context::Def *d = context::def(ctx, c);
        c = d ? d->parent_index : -1;
    }
    return Role::Off;
}

const Binding *lookup_static(Ctx &ctx, State &st, int c, int input) {
    for (size_t steps = 0; c >= 0 && steps <= size_t(context::count(ctx)); ++steps) {
        int t = st.cell[size_t(c) * kInputs + size_t(input)];
        if (t >= 0) {
            const Binding *b = &st.table[size_t(t)];
            return b->none ? nullptr : b;
        }
        const context::Def *d = context::def(ctx, c);
        c = d ? d->parent_index : -1;
    }
    return nullptr;
}

bool binds(const Action &a, const std::string &id) {
    if (a.text == id || (a.kind == ActKind::Named && a.name == id))
        return true;
    for (const Action &i : a.items)
        if (binds(i, id))
            return true;
    return false;
}

void compile(Ctx &ctx, State &st, const std::set<std::string> &revert) {
    int nctx = context::count(ctx);
    st.cell.assign(size_t(nctx) * kInputs, -1);
    st.roles.assign(size_t(nctx) * kSticks, Role::Inherit);
    st.prev_table.swap(st.table);
    st.prev_base = st.id_base;
    st.id_base += int32_t(st.prev_table.size()) + 1;
    st.table.clear();

    for (const auto &kv : st.raw) {
        int c = context::find(ctx, kv.first.c_str());
        if (c < 0)
            continue;
        bool rv = revert.count(kv.first) != 0;
        for (int w = 0; w < kSticks; ++w)
            st.roles[size_t(c) * kSticks + size_t(w)] =
                rv ? kv.second.base_role[w] : kv.second.role[w];
    }
    for (const auto &kv : st.raw) {
        int c = context::find(ctx, kv.first.c_str());
        if (c < 0) {
            const RawEntry *any = nullptr;
            for (const RawEntry &re : kv.second.inputs)
                if (re.json && !any)
                    any = &re;
            issue(st, true, "bind.unknown_context", any ? any->origin : std::string("bindings"),
                  "$.contexts", "unknown context '" + kv.first + "'");
            continue;
        }
        bool rv = revert.count(kv.first) != 0;
        Role rs = role_in_chain(st, ctx, c, 1);
        for (int in = 0; in < kInputs; ++in) {
            const RawEntry &re = rv ? kv.second.base_inputs[in] : kv.second.inputs[in];
            if (!re.json)
                continue;
            Binding b;
            bool ok = compile_entry(ctx, st, c, in, rs, re, &b);
            if (!ok && !re.base && kv.second.base_inputs[in].json) {
                /* a broken user/mod entry falls back to the default one */
                ok = compile_entry(ctx, st, c, in, rs, kv.second.base_inputs[in], &b);
            }
            if (!ok)
                continue;
            b.spec.binding = st.id_base + int32_t(st.table.size()) + 1;
            st.cell[size_t(c) * kInputs + size_t(in)] = int(st.table.size());
            st.table.push_back(b);
        }
    }
}

/* Contexts whose chain lacks a required action. */
std::vector<std::pair<int, std::string>> missing_required(Ctx &ctx, State &st) {
    std::vector<std::pair<int, std::string>> out;
    int nctx = context::count(ctx);
    for (int c = 0; c < nctx; ++c) {
        const context::Def *d = context::def(ctx, c);
        if (d->overlay)
            continue;
        const context::Def *r = d;
        for (size_t steps = 0; r && !r->has_requires && steps <= size_t(nctx); ++steps)
            r = context::def(ctx, r->parent_index);
        if (!r)
            continue;
        for (const std::string &id : r->required) {
            bool found = false;
            for (int in = 0; in < kInputs && !found; ++in) {
                const Binding *b = lookup_static(ctx, st, c, in);
                for (int s = 0; b && s < int(Slot::Count) && !found; ++s)
                    found = binds(b->act[s], id);
            }
            if (!found)
                out.push_back({c, id});
        }
    }
    return out;
}

void load(Ctx &ctx, State &st) {
    st.issues.clear();
    st.raw.clear();
    for (int i = 0; i < kInputs; ++i)
        st.remap[i] = i;
    st.remapped = false;
    st.swap_sticks = false;
    const std::vector<config::Doc> &docs = config::docs(ctx);

    /* preset choice: session override, else the highest layer that names one */
    std::string preset = st.preset_override;
    std::string preset_where;
    for (size_t i = docs.size(); preset.empty() && i-- > 0;) {
        const cJSON *b = cJSON_GetObjectItemCaseSensitive(docs[i].root, "bindings");
        const cJSON *p = cJSON_GetObjectItemCaseSensitive(b, "preset");
        if (cJSON_IsString(p)) {
            preset = p->valuestring;
            preset_where = docs[i].origin;
        }
    }
    if (preset.empty())
        preset = kDefaultPreset;

    if (!st.default_doc && !(ctx.init_flags & FGP_IF_NO_EMBEDDED_DATA))
        st.default_doc = load_embedded(ctx, st, kDefaultPreset);
    if (st.default_doc)
        merge_source(st, st.default_doc, "bindings/default.json", "$", true);
    if (preset != kDefaultPreset) {
        if (st.preset_doc_name != preset) {
            cJSON_Delete(st.preset_doc);
            st.preset_doc = load_embedded(ctx, st, preset);
            st.preset_doc_name = preset;
        }
        if (st.preset_doc) {
            merge_source(st, st.preset_doc, "bindings/" + preset + ".json", "$", true);
        } else {
            issue(st, true, "bind.unknown_preset",
                  preset_where.empty() ? std::string("set_preset") : preset_where,
                  "$.bindings.preset", "no binding preset '" + preset + "'");
            preset = kDefaultPreset;
        }
    }
    st.preset_name = preset;
    for (const config::Doc &d : docs) {
        const cJSON *b = cJSON_GetObjectItemCaseSensitive(d.root, "bindings");
        if (b)
            merge_source(st, b, d.origin, "$.bindings", false);
    }

    std::set<std::string> revert;
    compile(ctx, st, revert);
    auto missing = missing_required(ctx, st);
    if (!missing.empty()) {
        /* revert user/mod changes on every context of each failing chain, then re-check */
        for (const auto &m : missing)
            for (int c = m.first; c >= 0; c = context::def(ctx, c)->parent_index)
                revert.insert(context::id_of(ctx, c));
        std::vector<Issue> keep = st.issues;
        st.issues.clear();
        compile(ctx, st, revert);
        st.issues = keep;
        for (const auto &m : missing) {
            bool still = false;
            for (const auto &n : missing_required(ctx, st))
                still = still || (n.first == m.first && n.second == m.second);
            issue(st, true, "bind.required_unbound", "bindings",
                  std::string("$.contexts[\"") + context::id_of(ctx, m.first) + "\"]",
                  "'" + m.second + "' must stay bound in '" + context::id_of(ctx, m.first) + "'" +
                      (still ? "" : "; the layered changes to its chain were dropped"));
        }
    }
    log_issues(ctx, st);
    st.loaded = true;
    st.specs_dirty = true;
    ++st.generation;
}

const Binding *find_binding(State &st, int32_t id) {
    if (id > st.id_base && id <= st.id_base + int32_t(st.table.size()))
        return &st.table[size_t(id - st.id_base - 1)];
    if (id > st.prev_base && id <= st.prev_base + int32_t(st.prev_table.size()))
        return &st.prev_table[size_t(id - st.prev_base - 1)];
    return nullptr;
}

void ensure_loaded(Ctx &ctx, State &st) {
    uint32_t cg = config::generation(ctx), dg = context::data_generation(ctx),
             tg = tunables::generation(ctx);
    if (st.loaded && cg == st.cfg_gen && dg == st.ctx_data_gen && tg == st.tun_gen)
        return;
    st.cfg_gen = cg;
    st.ctx_data_gen = dg;
    st.tun_gen = tg;
    load(ctx, st);
}

void apply_specs(Ctx &ctx, State &st) {
    uint32_t g = context::generation(ctx);
    if (!st.specs_dirty && g == st.chain_gen)
        return;
    gesture::Engine *eng = gesture::engine(ctx);
    if (!eng)
        return;
    st.chain_gen = g;
    st.specs_dirty = false;
    for (int in = 0; in < kInputs; ++in) {
        const Binding *b = lookup(ctx, in);
        gesture::Spec s;
        if (b) {
            s = b->spec;
            s.threshold = b->threshold.empty() ? nullptr : b->threshold.c_str();
            s.confirm = b->confirm.empty() ? nullptr : b->confirm.c_str();
            /* the shortcuts wheel is steered by the stick(s) wheel.steer names (UX §2.5) */
            if (s.kind == gesture::Kind::HoldRelease && s.aim != gesture::AimStick::None &&
                b->act[int(Slot::Wheel)].text == "radial.open:shortcuts") {
                const tunables::Def *d = tunables::def(ctx, st.t_wheel_steer);
                int v = st.t_wheel_steer >= 0 ? int(tunables::value(ctx, st.t_wheel_steer)) : -1;
                if (d && v >= 0 && size_t(v) < d->values.size()) {
                    const std::string &n = d->values[size_t(v)];
                    s.aim = n == "left"    ? gesture::AimStick::Left
                            : n == "right" ? gesture::AimStick::Right
                                           : gesture::AimStick::Either;
                }
            }
        }
        eng->set_spec(ctx, in, s);
    }
}

/* ---- dispatch ---- */

void emit_action(Ctx &ctx, const Action &a, Phase p, int cidx) {
    if (!ctx.event_sink)
        return;
    cJSON *o = cJSON_CreateObject();
    if (!o)
        return;
    cJSON_AddStringToObject(o, "event", "action");
    cJSON_AddStringToObject(o, "action", a.text.c_str());
    cJSON_AddStringToObject(o, "phase", phase_name(p));
    cJSON_AddStringToObject(o, "context", context::id_of(ctx, cidx));
    char *s = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    if (s) {
        emit_event(ctx, s);
        cJSON_free(s);
    }
}

void queue_command(Ctx &ctx, State &st, int32_t type, int32_t arg, int32_t arg2) {
    fgp_command c;
    std::memset(&c, 0, sizeof c);
    c.struct_size = sizeof c;
    c.type = type;
    c.target = FGP_HANDLE_NONE;
    c.arg = arg;
    c.arg2 = arg2;
    c.phases = FGP_PHASE_WORLD | FGP_PHASE_COMBAT_TURN | FGP_PHASE_WORLDMAP;
    c.map_generation = ctx.host_state.map_generation;
    st.queue.push_back(c);
}

bool is_trigger(Phase p) {
    return p == Phase::Press || p == Phase::Repeat || p == Phase::Tap || p == Phase::Hold ||
           p == Phase::Confirm;
}

void key_up_all(Ctx &ctx, State &st) {
    for (int32_t k : st.keys_down)
        ctx.host.inject_key(ctx.host.user, k, 0);
    st.keys_down.clear();
}

/* A wheel closed: the stick that may have been steering it counts again only after it has been
 * neutral, so walking never resumes, and no browse starts, under a deflected stick. */
void gate_ls_after_wheel(Ctx &ctx) {
    if (gesture::Engine *eng = gesture::engine(ctx)) {
        eng->gate_ls();
        eng->gate_rs();
    }
}

/* Overlays pushed/popped by a named action. */
void overlay_for(Ctx &ctx, const Action &a, Phase p, bool aimed) {
    bool begin = is_trigger(p) || p == Phase::Open || p == Phase::Enter;
    bool end = p == Phase::Exit || p == Phase::Cancel || (p == Phase::Release && aimed);
    if (p == Phase::Release && !aimed &&
        a.text.compare(0, std::strlen(kWheelPrefix), kWheelPrefix) == 0) {
        /* released with nothing highlighted: the action wheel (hold RB, the right stick steers)
         * closes; (hold A or hold RB); the shortcuts wheel (hold Menu, under the right thumb) stays
         * open for A to pick */
        const char *key = a.text == "radial.open:object" || a.text == "radial.open:item"
                              ? "wheel.action_stay_open"
                              : "wheel.stay_open";
        int t = tunables::find(ctx, key);
        end = t >= 0 && tunables::value(ctx, t) == 0;
    }
    if (end && a.text.compare(0, std::strlen(kWheelPrefix), kWheelPrefix) == 0)
        gate_ls_after_wheel(ctx);
    if (!begin && !end)
        return;
    int n = context::count(ctx);
    for (int c = 0; c < n; ++c) {
        const context::Def *d = context::def(ctx, c);
        if (!d->overlay)
            continue;
        for (const std::string &pb : d->pushed_by) {
            if (pb != a.text)
                continue;
            if (begin && p != Phase::Repeat)
                context::push(ctx, c);
            else if (end)
                context::pop(ctx, c);
        }
    }
}

void pop_wheels(Ctx &ctx) {
    gate_ls_after_wheel(ctx);
    int n = context::count(ctx);
    for (int c = 0; c < n; ++c) {
        const context::Def *d = context::def(ctx, c);
        for (const std::string &pb : d->pushed_by)
            if (d->overlay && pb.compare(0, std::strlen(kWheelPrefix), kWheelPrefix) == 0)
                context::pop(ctx, c);
    }
}

void run(Ctx &ctx, State &st, const Action &a, Phase p, const gesture::Event &e, int cidx) {
    switch (a.kind) {
    case ActKind::None:
        return;
    case ActKind::Key:
        if (!a.resolved)
            return;
        if (is_trigger(p)) {
            ctx.host.inject_key(ctx.host.user, a.code, 1);
            ctx.host.inject_key(ctx.host.user, a.code, 0);
        } else if (p == Phase::Enter || p == Phase::Open) {
            ctx.host.inject_key(ctx.host.user, a.code, 1);
            st.keys_down.push_back(a.code);
        } else {
            for (size_t i = 0; i < st.keys_down.size(); ++i) {
                if (st.keys_down[i] == a.code) {
                    ctx.host.inject_key(ctx.host.user, a.code, 0);
                    st.keys_down.erase(st.keys_down.begin() + std::ptrdiff_t(i));
                    break;
                }
            }
        }
        emit_action(ctx, a, p, cidx);
        return;
    case ActKind::Host:
        if (a.resolved && is_trigger(p)) {
            queue_command(ctx, st, FGP_CMD_HOST_ACTION, a.code, 0);
            emit_action(ctx, a, p, cidx);
        }
        return;
    case ActKind::Cmd:
        if (is_trigger(p)) {
            queue_command(ctx, st, a.code, a.arg, a.arg2);
            emit_action(ctx, a, p, cidx);
        }
        return;
    case ActKind::Seq:
        for (const Action &i : a.items)
            run(ctx, st, i, p, e, cidx);
        return;
    case ActKind::MovieSkip: {
        if (p != Phase::Press && p != Phase::Tap)
            return;
        uint64_t now = ctx.now_us;
        if (st.movie_armed && now <= st.movie_until) {
            st.movie_armed = false;
            logf(ctx, FGP_LOG_INFO, "bindings: movie skip confirmed");
            run(ctx, st, a.items[0], Phase::Press, e, cidx);
        } else {
            st.movie_armed = true;
            st.movie_until = now + uint64_t(tunables::value(ctx, st.t_skip_window) * kUsPerMs);
            overlay::hud::toast(ctx, "Press again to skip");
        }
        emit_action(ctx, a, p, cidx);
        return;
    }
    case ActKind::Named:
        break;
    }
    /* named actions */
    if (is_trigger(p) && a.name == "radial.close") {
        pop_wheels(ctx);
    } else if (is_trigger(p) && a.name == "select.cancel") {
        gesture::Engine *eng = gesture::engine(ctx);
        if (eng && eng->held_mode() >= 0)
            eng->cancel(eng->held_mode(), ctx.now_us);
    }
    ActionEvent ev{&a, p, e.input, cidx, e.aimed, e.ax, e.ay, e.t_us};
    st.events.push_back(ev);
    emit_action(ctx, a, p, cidx);
    if (is_trigger(p) && a.name == "radial.pick")
        pop_wheels(ctx);
    overlay_for(ctx, a, p, e.aimed);
}

bool slot_for(const Binding &b, gesture::Ev t, Slot *slot, Phase *phase) {
    switch (t) {
    case gesture::Ev::Press:
        *slot = Slot::Press, *phase = Phase::Press;
        return true;
    case gesture::Ev::Repeat:
        *slot = Slot::Press, *phase = Phase::Repeat;
        return true;
    case gesture::Ev::Tap:
        *slot = Slot::Tap, *phase = Phase::Tap;
        return true;
    case gesture::Ev::Hold:
        *slot = Slot::Hold, *phase = Phase::Hold;
        return true;
    case gesture::Ev::Confirm:
        *slot = Slot::Confirm, *phase = Phase::Confirm;
        return true;
    case gesture::Ev::Open:
        *slot = Slot::Wheel, *phase = Phase::Open;
        return true;
    case gesture::Ev::Release:
        *slot = Slot::Wheel, *phase = Phase::Release;
        return true;
    case gesture::Ev::Enter:
        *slot = Slot::Held, *phase = Phase::Enter;
        return true;
    case gesture::Ev::Exit:
        *slot = Slot::Held, *phase = Phase::Exit;
        return true;
    case gesture::Ev::Cancel:
        *phase = Phase::Cancel;
        switch (b.spec.kind) {
        case gesture::Kind::HoldRelease:
            *slot = Slot::Wheel;
            return true;
        case gesture::Kind::HeldMode:
            *slot = Slot::Held;
            return true;
        case gesture::Kind::HoldConfirm:
            *slot = Slot::Confirm;
            return true;
        default:
            return false;
        }
    case gesture::Ev::Chord:
        return false;
    }
    return false;
}

void dispatch(Ctx &ctx, State &st) {
    gesture::Engine *eng = gesture::engine(ctx);
    const std::vector<gesture::Event> &evs = gesture::events(ctx);
    if (!eng || evs.empty())
        return;
    /* A base change this tick: the inputs belonged to the previous screen (entry suppression);
       the gesture engine already suppressed whatever is still held. */
    if (context::base_changed_this_tick(ctx))
        return;
    const context::Def *bd = context::def(ctx, context::base(ctx));
    bool guarded = false;
    if (bd && !bd->entry_guard.empty()) {
        double ms = tunables::get(ctx, bd->entry_guard.c_str(), 0);
        guarded = double(ctx.now_us - context::base_since(ctx)) < ms * kUsPerMs;
    }
    for (const gesture::Event &e : evs) {
        if (e.type == gesture::Ev::Chord)
            continue;
        if (guarded && e.type != gesture::Ev::Cancel) {
            eng->cancel(e.input, ctx.now_us);
            continue;
        }
        const Binding *b = find_binding(st, e.binding);
        if (!b)
            continue;
        /* stick clicks are ignored while their stick has a job (UX §2.2) */
        if (e.input == FGP_BTN_RSTICK &&
            (stick_role(ctx, Stick::Right) != Role::Off || eng->held_mode() >= 0))
            continue;
        if (e.input == FGP_BTN_LSTICK && stick_role(ctx, Stick::Left) != Role::Off)
            continue;
        Slot slot;
        Phase phase;
        if (!slot_for(*b, e.type, &slot, &phase))
            continue;
        run(ctx, st, b->act[int(slot)], phase, e, b->context);
    }
}

/* ---- remapping (gesture frame filter) ---- */

void frame_filter(Ctx &ctx, gesture::Frame &f) {
    State *st = st_of(ctx);
    if (!st || (!st->remapped && !st->swap_sticks))
        return;
    uint64_t in = f.down, out = 0;
    const uint64_t one = 1;
    if (st->swap_sticks) {
        /* left-stick directions come from the right stick now, with the device's hysteresis
           and dominant-axis rule */
        const uint64_t ls_dirs = in & ((one << gesture::kLsUp) | (one << gesture::kLsDown));
        in &= ~((one << gesture::kLsUp) | (one << gesture::kLsDown) | (one << gesture::kLsLeft) |
                (one << gesture::kLsRight) | (one << gesture::kRsUp) | (one << gesture::kRsDown));
        /* the right stick's up / down come from the left stick (the device's menu directions) */
        if (ls_dirs & (one << gesture::kLsUp))
            in |= one << gesture::kRsUp;
        if (ls_dirs & (one << gesture::kLsDown))
            in |= one << gesture::kRsDown;
        float eng = float(tunables::value(ctx, st->t_menu_engage));
        float rel = float(tunables::value(ctx, st->t_menu_release));
        float ax = f.rx < 0 ? -f.rx : f.rx, ay = f.ry < 0 ? -f.ry : f.ry;
        const struct {
            uint32_t bit;
            int input;
            float v;
            bool dominant;
        } dirs[] = {{device::kMenuUp, gesture::kLsUp, -f.ry, ay >= ax},
                    {device::kMenuDown, gesture::kLsDown, f.ry, ay >= ax},
                    {device::kMenuLeft, gesture::kLsLeft, -f.rx, ax > ay},
                    {device::kMenuRight, gesture::kLsRight, f.rx, ax > ay}};
        uint32_t next = 0;
        for (const auto &d : dirs) {
            bool was = (st->rs_dirs & d.bit) != 0;
            bool on = device::hysteresis(was, d.v, eng, rel);
            if (!was && on && !d.dominant)
                on = false;
            if (on) {
                next |= d.bit;
                in |= one << d.input;
            }
        }
        st->rs_dirs = next;
        float lx = f.lx, ly = f.ly;
        f.lx = f.rx, f.ly = f.ry;
        f.rx = lx, f.ry = ly;
        bool l3 = (in >> FGP_BTN_LSTICK) & 1, r3 = (in >> FGP_BTN_RSTICK) & 1;
        in &= ~((one << FGP_BTN_LSTICK) | (one << FGP_BTN_RSTICK));
        if (l3)
            in |= one << FGP_BTN_RSTICK;
        if (r3)
            in |= one << FGP_BTN_LSTICK;
    }
    for (int i = 0; i < kInputs; ++i)
        if ((in >> i) & 1)
            out |= one << st->remap[i];
    f.down = out;
}

/* ---- module hooks ---- */

bool b_init(Ctx &ctx, void **out) {
    State *st = new (std::nothrow) State();
    if (!st)
        return fail(ctx, FGP_E_NO_MEMORY, "bindings: out of memory"), false;
    for (int i = 0; i < kInputs; ++i)
        st->remap[i] = i;
    *out = st;
    return true;
}

void b_start(Ctx &ctx, void *p) {
    State &st = *static_cast<State *>(p);
    st.t_skip_window = tunables::find(ctx, "guard.movie_skip_window_ms");
    st.t_menu_engage = tunables::find(ctx, "stick.menu_engage");
    st.t_menu_release = tunables::find(ctx, "stick.menu_release");
    st.t_wheel_steer = tunables::find(ctx, "wheel.steer");
    gesture::set_frame_filter(ctx, frame_filter);
    ensure_loaded(ctx, st);
    apply_specs(ctx, st);
}

void b_tick(Ctx &ctx, void *p, uint64_t) {
    State &st = *static_cast<State *>(p);
    st.events.clear();
    ensure_loaded(ctx, st);
    dispatch(ctx, st);
    if (st.movie_armed && ctx.now_us > st.movie_until)
        st.movie_armed = false;
    apply_specs(ctx, st); /* after dispatch: overlays pushed this tick take effect */
}

void b_safe_point(Ctx &ctx, void *p, fgp_phase phase) {
    State &st = *static_cast<State *>(p);
    std::vector<fgp_command> keep;
    std::vector<fgp_command> run_now;
    /* F1: in the other combatants' turns the engine reads no player input. What was queued then
       without the COMBAT_WAIT bit is dropped, not run on the player's next turn. */
    const bool wait = phase == FGP_PHASE_COMBAT_WAIT;
    uint64_t dropped = 0;
    for (const fgp_command &c : st.queue) {
        if (c.map_generation != ctx.host_state.map_generation)
            continue; /* stale: the map changed since it was issued */
        if (c.phases & uint32_t(phase))
            run_now.push_back(c);
        else if (wait)
            ++dropped;
        else
            keep.push_back(c);
    }
    st.queue.swap(keep);
    if (dropped) {
        st.wait_dropped += dropped;
        logf(ctx, FGP_LOG_DEBUG, "bindings: %llu command(s) dropped in an enemy turn",
             static_cast<unsigned long long>(dropped));
        overlay::hud::toast(ctx,
                            "Enemy turn"); /* UX 2.3: nothing can act until the player's turn */
    }
    for (const fgp_command &c : run_now)
        ctx.host.perform(ctx.host.user, &c);
}

void b_reset(Ctx &ctx, void *p, ResetReason) {
    State &st = *static_cast<State *>(p);
    key_up_all(ctx, st);
    st.queue.clear();
    st.movie_armed = false;
}

void b_dump(Ctx &ctx, void *p, cJSON *obj) {
    State &st = *static_cast<State *>(p);
    cJSON_AddStringToObject(obj, "preset", st.preset_name.c_str());
    cJSON_AddBoolToObject(obj, "swap_sticks", st.swap_sticks);
    cJSON_AddStringToObject(obj, "ls", role_name(stick_role(ctx, Stick::Left)));
    cJSON_AddStringToObject(obj, "rs", role_name(stick_role(ctx, Stick::Right)));
    cJSON *active = cJSON_AddObjectToObject(obj, "active");
    for (int in = 0; in < kInputs; ++in) {
        const Binding *b = lookup(ctx, in);
        if (!b)
            continue;
        cJSON *o = cJSON_AddObjectToObject(active, gesture::input_name(in));
        cJSON_AddStringToObject(o, "shape", gesture::kind_name(b->spec.kind));
        cJSON_AddStringToObject(o, "context", context::id_of(ctx, b->context));
        for (int s = 0; s < int(Slot::Count); ++s)
            if (b->act[s].kind != ActKind::None)
                cJSON_AddStringToObject(o, slot_name(Slot(s)), b->act[s].text.c_str());
    }
    cJSON *ev = cJSON_AddArrayToObject(obj, "actions");
    for (const ActionEvent &e : st.events) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "action", e.action->text.c_str());
        cJSON_AddStringToObject(o, "phase", phase_name(e.phase));
        cJSON_AddItemToArray(ev, o);
    }
    cJSON_AddNumberToObject(obj, "queued_commands", double(st.queue.size()));
    cJSON_AddNumberToObject(obj, "wait_dropped", double(st.wait_dropped));
    cJSON_AddBoolToObject(obj, "movie_skip_armed", st.movie_armed);
    int errors = 0, warnings = 0;
    for (const Issue &is : st.issues)
        (is.error ? errors : warnings) += 1;
    cJSON_AddNumberToObject(obj, "errors", errors);
    cJSON_AddNumberToObject(obj, "warnings", warnings);
}

void b_shutdown(Ctx &, void *p) {
    State *st = static_cast<State *>(p);
    cJSON_Delete(st->default_doc);
    cJSON_Delete(st->preset_doc);
    delete st;
}

} // namespace

const char *slot_name(Slot s) {
    static const char *const kNames[] = {"press", "tap", "hold", "hold_confirm", "wheel", "held"};
    return int(s) < int(Slot::Count) ? kNames[int(s)] : "?";
}

const char *phase_name(Phase p) {
    static const char *const kNames[] = {"press", "repeat",  "tap",   "hold", "confirm",
                                         "open",  "release", "enter", "exit", "cancel"};
    return kNames[int(p)];
}

const char *role_name(Role r) {
    return size_t(r) < sizeof kRoleNames / sizeof kRoleNames[0] ? kRoleNames[size_t(r)] : "?";
}

int input_index(const char *name) {
    if (!name)
        return -1;
    for (int i = 0; i < kInputs; ++i)
        if (!std::strcmp(gesture::input_name(i), name))
            return i;
    return -1;
}

const std::vector<ActionEvent> &actions(Ctx &ctx) {
    State *st = st_of(ctx);
    return st ? st->events : kNoEvents;
}

bool fired(Ctx &ctx, const char *id, Phase phase) {
    for (const ActionEvent &e : actions(ctx))
        if (e.phase == phase && e.action->text == id)
            return true;
    return false;
}

const Binding *lookup_in(Ctx &ctx, int c, int input) {
    State *st = st_of(ctx);
    if (!st || input < 0 || input >= kInputs || st->cell.empty())
        return nullptr;
    return lookup_static(ctx, *st, c, input);
}

const Binding *lookup(Ctx &ctx, int input) {
    State *st = st_of(ctx);
    if (!st || input < 0 || input >= kInputs || st->cell.empty())
        return nullptr;
    for (int c : context::chain(ctx)) {
        if (size_t(c) * kInputs >= st->cell.size())
            continue;
        int t = st->cell[size_t(c) * kInputs + size_t(input)];
        if (t >= 0) {
            const Binding *b = &st->table[size_t(t)];
            return b->none ? nullptr : b;
        }
    }
    return nullptr;
}

Role stick_role(Ctx &ctx, Stick s) {
    State *st = st_of(ctx);
    if (!st || st->roles.empty())
        return Role::Off;
    for (int c : context::chain(ctx)) {
        size_t i = size_t(c) * kSticks + size_t(s);
        if (i < st->roles.size() && st->roles[i] != Role::Inherit)
            return st->roles[i];
    }
    return Role::Off;
}

Role stick_role_in(Ctx &ctx, int context_index, Stick s) {
    State *st = st_of(ctx);
    if (!st || st->roles.empty() || context_index < 0 ||
        size_t(context_index) * kSticks >= st->roles.size())
        return Role::Off;
    return role_in_chain(*st, ctx, context_index, int(s));
}

uint32_t generation(Ctx &ctx) {
    State *st = st_of(ctx);
    return st ? st->generation : 0;
}

bool stick(Ctx &ctx, Role role, float *x, float *y) {
    State *st = st_of(ctx);
    float ox = 0, oy = 0;
    bool found = false;
    if (st && role != Role::Off && role != Role::Inherit) {
        const device::Input &in = device::input(ctx);
        for (Stick s : {Stick::Left, Stick::Right}) {
            if (stick_role(ctx, s) != role)
                continue;
            bool physical_left = (s == Stick::Left) != st->swap_sticks;
            ox = physical_left ? in.lx : in.rx;
            oy = physical_left ? in.ly : in.ry;
            gesture::Engine *eng = gesture::engine(ctx);
            if (s == Stick::Left && eng && !eng->ls_live())
                ox = oy = 0; /* held until neutral (release-all, a closed wheel) */
            if (s == Stick::Right && eng && !eng->rs_live())
                ox = oy = 0; /* held until neutral (release-all, a closed wheel) */
            found = true;
            break;
        }
    }
    if (x)
        *x = ox;
    if (y)
        *y = oy;
    return found;
}

const char *preset(Ctx &ctx) {
    State *st = st_of(ctx);
    return st ? st->preset_name.c_str() : kDefaultPreset;
}

int set_preset(Ctx &ctx, const char *name) {
    State *st = st_of(ctx);
    if (!st)
        return FGP_E_UNSUPPORTED;
    std::string n = name ? name : "";
    if (!n.empty() && n != kDefaultPreset) {
        std::string path = "bindings/" + n + ".json";
        if (!embedded::find(path.c_str()))
            return fail(ctx, FGP_E_NOT_FOUND, "bindings: no preset '%s'", n.c_str());
    }
    st->preset_override = n;
    st->loaded = false;
    ensure_loaded(ctx, *st);
    return FGP_OK;
}

const std::vector<Issue> &issues(Ctx &ctx) {
    State *st = st_of(ctx);
    return st ? st->issues : kNoIssues;
}

int physical_input(Ctx &ctx, int logical, bool *right_stick) {
    State *st = st_of(ctx);
    if (right_stick)
        *right_stick = false;
    if (logical < 0 || logical >= kInputs)
        return -1;
    const bool ls_dir = logical == gesture::kLsUp || logical == gesture::kLsDown ||
                        logical == gesture::kLsLeft || logical == gesture::kLsRight;
    if (st && st->swap_sticks && ls_dir) {
        if (right_stick)
            *right_stick = true;
        return logical; /* the right stick's direction, before the remap */
    }
    /* the right stick's steps come from the left stick's up / down (frame_filter) */
    if (st && st->swap_sticks && (logical == gesture::kRsUp || logical == gesture::kRsDown))
        return logical == gesture::kRsUp ? gesture::kLsUp : gesture::kLsDown;
    if (st && st->swap_sticks && (logical == FGP_BTN_LSTICK || logical == FGP_BTN_RSTICK))
        logical = logical == FGP_BTN_LSTICK ? FGP_BTN_RSTICK : FGP_BTN_LSTICK;
    if (!st || !st->remapped)
        return logical;
    for (int i = 0; i < kInputs; ++i)
        if (st->remap[i] == logical)
            return i;
    return -1;
}

int physical_button_for_held(Ctx &ctx, const char *context_id, const char *action) {
    const int c = context::find(ctx, context_id);
    if (c < 0 || !action)
        return -1;
    for (int logical = 0; logical < FGP_BTN_COUNT; ++logical) {
        const Binding *b = lookup_in(ctx, c, logical);
        if (!b || b->none)
            continue;
        const Action &a = b->act[int(Slot::Held)];
        if (a.kind != ActKind::Named || a.name != action)
            continue;
        const int phys = physical_input(ctx, logical, nullptr);
        if (phys >= 0 && phys < FGP_BTN_COUNT)
            return phys;
    }
    return -1;
}

bool sticks_swapped(Ctx &ctx) {
    const State *st = st_of(ctx);
    return st && st->swap_sticks;
}

std::string physical_name(Ctx &ctx, int logical, bool *right_stick) {
    State *st = st_of(ctx);
    if (right_stick)
        *right_stick = false;
    if (logical < 0 || logical >= kInputs)
        return std::string();
    /* frame_filter: logical = remap[swap(physical)]. Undo the remap first, then the swap. */
    int p = logical;
    if (st && st->remapped) {
        p = -1;
        for (int i = 0; i < kInputs && p < 0; ++i)
            if (st->remap[i] == logical)
                p = i;
        if (p < 0)
            return std::string();
    }
    if (st && st->swap_sticks) {
        static const char *const kRsDirs[] = {"rs_up", "rs_down", "rs_left", "rs_right"};
        if (p >= gesture::kLsUp && p <= gesture::kLsRight) {
            if (right_stick)
                *right_stick = true;
            return kRsDirs[p - gesture::kLsUp]; /* the right stick's direction */
        }
        if (p == gesture::kRsUp)
            return gesture::input_name(gesture::kLsUp); /* the left stick's menu direction */
        if (p == gesture::kRsDown)
            return gesture::input_name(gesture::kLsDown);
        if (p == FGP_BTN_LSTICK || p == FGP_BTN_RSTICK)
            p = p == FGP_BTN_LSTICK ? FGP_BTN_RSTICK : FGP_BTN_LSTICK;
    }
    if (right_stick)
        *right_stick = p == gesture::kRsUp || p == gesture::kRsDown;
    return gesture::input_name(p);
}

void close_wheels(Ctx &ctx) {
    pop_wheels(ctx);
}

bool logical_stick(Ctx &ctx, Stick logical, float *x, float *y) {
    State *st = st_of(ctx);
    float ox = 0, oy = 0;
    if (st) {
        const device::Input &in = device::input(ctx);
        bool physical_left = (logical == Stick::Left) != st->swap_sticks;
        ox = physical_left ? in.lx : in.rx;
        oy = physical_left ? in.ly : in.ry;
    }
    if (x)
        *x = ox;
    if (y)
        *y = oy;
    return st != nullptr;
}

bool run_text(Ctx &ctx, const char *text, std::string *err) {
    State *st = module_state<State>(ctx, fgp_module_bindings);
    if (!st || !text) {
        if (err)
            *err = "bindings module not running";
        return false;
    }
    const std::string origin = "run_text";
    const size_t before = st->issues.size();
    Action a;
    bool ok = parse_action(ctx, *st, Where{origin, "$", false}, text, &a);
    if (st->issues.size() > before) {
        if (err)
            *err = st->issues.back().message;
        st->issues.resize(before); /* a run-time request is not a data problem */
    }
    if (!ok)
        return false;
    bool named = a.kind == ActKind::Named || a.kind == ActKind::MovieSkip;
    for (const Action &i : a.items)
        named = named || i.kind == ActKind::Named;
    if (named) {
        if (err)
            *err = std::string("'") + text + "': named actions cannot be run this way";
        return false;
    }
    gesture::Event e{};
    e.input = -1;
    e.t_us = ctx.now_us;
    run(ctx, *st, a, Phase::Press, e, context::base(ctx));
    return true;
}

bool enqueue(Ctx &ctx, const fgp_command &cmd) {
    State *st = st_of(ctx);
    if (!st)
        return false;
    st->queue.push_back(cmd);
    return true;
}

int queued_commands(Ctx &ctx) {
    State *st = st_of(ctx);
    return st ? int(st->queue.size()) : 0;
}

} // namespace bindings
} // namespace fgp

extern const fgp::Module fgp_module_bindings = {
    "bindings",
    fgp::bindings::b_init,
    fgp::bindings::b_start,
    fgp::bindings::b_tick,
    nullptr,
    fgp::bindings::b_safe_point,
    fgp::bindings::b_reset,
    fgp::bindings::b_dump,
    fgp::bindings::b_shutdown,
};
