/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#include "widgets/wheel.h"

#include "cJSON.h"
#include "config/embedded.h"
#include "context/context.h"
#include "focus/runtime.h"
#include "input/bindings.h"
#include "input/gesture.h"
#include "overlay/drawlist.h"
#include "overlay/hud.h"
#include "tuning/tunables.h"
#include "world/candidates.h"
#include "world/combat.h"
#include "world/focus.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <new>
#include <string>
#include <vector>

namespace fgp {
namespace wheel {
namespace {

constexpr double kUsPerMs = 1000.0;
constexpr double kPi = 3.14159265358979323846;
constexpr double kWedgeDeg = 360.0 / kSlots;
constexpr int kMaxItems = 16; /* query_object_actions buffer (the host reports at most 8) */

/* presentation (not feel values) */
constexpr int kImageBase = 0x574800;          /* this module's overlay image ids */
constexpr int kIconImages = kImageBase;       /* + cache index */
constexpr int kLabelImages = kImageBase + 64; /* + slot */
constexpr int kNameImage = kImageBase + 80;
constexpr int kNoteImage = kImageBase + 81;
constexpr int kMaxIcons = 32;
constexpr int kInterfaceBarH = 100; /* the engine's interface bar under the play area */
constexpr int kPad = 3;             /* px round an icon and its word */
constexpr int kMargin = 4;          /* px between the wheel and the screen edge */
constexpr uint32_t kBoxRgba = 0x000000B0u;
constexpr uint32_t kDimRgba = 0x000000A0u; /* darkens a dimmed wedge's icon */
constexpr uint32_t kRingRgba = 0x00000080u;
constexpr uint32_t kTextRgba = 0xE8E8E8FFu;
constexpr uint32_t kDimTextRgba = 0x808080FFu;
constexpr uint32_t kBadgeRgba = 0xFF4040FFu;
constexpr uint32_t kFallbackRgba = 0x303030C0u; /* the box of a wedge without a host icon */
constexpr uint32_t kFallbackEdgeRgba = 0x808080FFu;
constexpr int kFallbackIcon = 20; /* px, its size when no wedge has an icon */
constexpr int kCellGap = 2;       /* px kept between wedges, and round the centre box */

const char *const kDirNames[kSlots] = {"up",   "up_right",  "right", "down_right",
                                       "down", "down_left", "left",  "up_left"};
const char *const kVerbNames[] = {"default", "use_item_on", "use_skill_on", "look",
                                  "push",    "rotate",      "approach",     "extra"};
constexpr int kVerbCount = int(sizeof kVerbNames / sizeof kVerbNames[0]);

/* ---- data ---- */

struct SlotDef {
    std::string label, reason, toast, badge_query, badge_text;
    std::string icon;    /* "game:<name>" (host query icon.<name> -> fetch_icon id) or
                            "lib:<glyph>" (our own atlas art); used when the host gives none */
    int verb = -1;       /* object: FGP_RADIAL_* */
    std::string verb_id; /* item: the hold_wheel verb id of the screen node */
    std::string action;  /* shortcuts: "host:<name>" */
    int32_t action_id = -1;
    bool combat = true;
};

struct WheelDef {
    bool loaded = false;
    SlotDef slots[kSlots];
};

/* ---- runtime ---- */

struct Slot {
    std::string label;
    bool enabled = false;
    bool badge = false;
    int32_t icon = -1;    /* fetch_icon id */
    std::string lib_icon; /* atlas glyph id, when there is no host icon */
    int32_t cmd_type = 0; /* object: FGP_CMD_RADIAL_PICK, or INTERACT/LOOK without the query */
    int32_t command = 0, arg = 0;
};

struct Raster {
    std::string text;
    uint32_t rgba = 0, palette = 0;
    int w = 0, h = 0;
    bool ok = false;
};

struct Icon {
    int32_t icon = -1;
    uint32_t palette = 0;
    int w = 0, h = 0;
    bool ok = false;
};

struct Record { /* drill-verb measurements of one opening */
    Kind kind = Kind::None;
    std::string opener, stick, result, label;
    int slot = -1;
    int steps = 0;  /* 1: picked by the release of the opening button; 2: opened, then A */
    int wedges = 0; /* highlight changes onto a wedge (1 = straight to it) */
    double ms = 0;  /* open to pick or close */
    bool dimmed = false;
};

struct State {
    WheelDef defs[3]; /* Object, Shortcuts, Item */
    std::string load_error;

    Kind kind = Kind::None;
    bool held = false;
    int opener = -1;
    gesture::AimStick held_aim = gesture::AimStick::None;
    fgp_handle target = FGP_HANDLE_NONE;
    std::string name;
    Slot slots[kSlots];
    /* item: where the focus screen's target is (its click rect's centre), the target token */
    int32_t ui_x = 0, ui_y = 0;
    uint32_t ui_token = 0;
    uint64_t opened_us = 0;
    uint32_t map_generation = 0;

    /* steering */
    bool aim_on = false, aim_valid = false;
    float ax = 0, ay = 0;
    uint64_t aim_off_us = 0;
    int highlight = -1;
    int wedges = 0;
    std::string stick_used;

    /* counters, last opening */
    int opens = 0, picks = 0, cancels = 0;
    Record last;

    /* drawing caches; the layout of the last draw (screen coordinates) */
    Raster labels[kSlots], name_r, note_r;
    Layout drawn;
    std::string drawn_icon[kSlots]; /* what the last draw showed: "host", "lib", "box" */
    std::vector<Icon> icons;

    int t_deadzone = -1, t_latch = -1, t_hyst = -1, t_radius = -1, t_steer = -1;
    int t_color = -1;
};

State *state(Ctx &ctx) {
    return module_state<State>(ctx, fgp_module_wheel);
}

int verb_index(const char *name) {
    for (int i = 0; i < kVerbCount; ++i)
        if (std::strcmp(kVerbNames[i], name) == 0)
            return i;
    return -1;
}

const char *str_of(const cJSON *o, const char *key) {
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, key);
    return cJSON_IsString(v) ? v->valuestring : nullptr;
}

bool load_def(Ctx &ctx, const char *path, Kind kind, WheelDef *out, std::string *err) {
    const embedded::File *f = embedded::find(path);
    if (!f) {
        *err = std::string(path) + ": not embedded in this build";
        return false;
    }
    cJSON *root = cJSON_ParseWithLength(reinterpret_cast<const char *>(f->data), *f->len);
    if (!root) {
        *err = std::string(path) + ": not valid JSON";
        return false;
    }
    bool ok = true;
    bool seen[kSlots] = {};
    const cJSON *slots = cJSON_GetObjectItemCaseSensitive(root, "slots");
    const cJSON *s = nullptr;
    cJSON_ArrayForEach(s, slots) {
        const char *dir = str_of(s, "dir");
        int d = dir ? dir_index(dir) : -1;
        if (d < 0 || seen[d]) {
            *err = std::string(path) + ": bad or repeated dir";
            ok = false;
            break;
        }
        seen[d] = true;
        SlotDef &sd = out->slots[d];
        const char *v = nullptr;
        sd.label = (v = str_of(s, "label")) ? v : "";
        sd.reason = (v = str_of(s, "reason")) ? v : "";
        sd.toast = (v = str_of(s, "toast")) ? v : "";
        sd.icon = (v = str_of(s, "icon")) ? v : "";
        const cJSON *c = cJSON_GetObjectItemCaseSensitive(s, "combat");
        sd.combat = !cJSON_IsBool(c) || cJSON_IsTrue(c);
        const cJSON *b = cJSON_GetObjectItemCaseSensitive(s, "badge");
        if (cJSON_IsObject(b)) {
            sd.badge_query = (v = str_of(b, "query")) ? v : "";
            sd.badge_text = (v = str_of(b, "text")) ? v : "";
        }
        if (kind == Kind::Item) {
            sd.verb_id = (v = str_of(s, "verb")) ? v : "";
            if (sd.verb_id.empty()) {
                *err = std::string(path) + ": slot " + kDirNames[d] + " has no verb";
                ok = false;
                break;
            }
        } else if (kind == Kind::Object) {
            sd.verb = (v = str_of(s, "verb")) ? verb_index(v) : -1;
            if (sd.verb < 0) {
                *err = std::string(path) + ": slot " + kDirNames[d] + " has no known verb";
                ok = false;
                break;
            }
        } else {
            sd.action = (v = str_of(s, "action")) ? v : "";
            const char *pre = "host:";
            if (sd.action.compare(0, std::strlen(pre), pre) == 0 && ctx.host.resolve_action)
                sd.action_id =
                    ctx.host.resolve_action(ctx.host.user, sd.action.c_str() + std::strlen(pre));
            if (sd.action_id < 0)
                logf(ctx, FGP_LOG_INFO, "wheel: %s is unknown to the host; its wedge is dimmed",
                     sd.action.c_str());
        }
    }
    for (int d = 0; ok && d < kSlots; ++d)
        if (!seen[d]) {
            *err = std::string(path) + ": direction " + kDirNames[d] + " missing";
            ok = false;
        }
    cJSON_Delete(root);
    out->loaded = ok;
    return ok;
}

bool in_combat(Ctx &ctx) {
    uint64_t bit = 0;
    return condition_bit(ctx, "combat", &bit) && (ctx.host_state.conditions & bit) != 0;
}

std::string upper_name(int input) {
    std::string n = gesture::input_name(input);
    for (char &c : n)
        if (c >= 'a' && c <= 'z')
            c = char(c - 'a' + 'A');
    return n;
}

gesture::AimStick steer_tunable(Ctx &ctx, State &s) {
    const tunables::Def *d = tunables::def(ctx, s.t_steer);
    int v = s.t_steer >= 0 ? int(tunables::value(ctx, s.t_steer)) : -1;
    if (d && v >= 0 && size_t(v) < d->values.size()) {
        if (d->values[size_t(v)] == "left")
            return gesture::AimStick::Left;
        if (d->values[size_t(v)] == "right")
            return gesture::AimStick::Right;
    }
    return gesture::AimStick::Either;
}

int def_index(Kind k) {
    return k == Kind::Object ? 0 : k == Kind::Shortcuts ? 1 : 2;
}

bool overlay_on(Ctx &ctx, Kind k) {
    const char *id = k == Kind::Object      ? "radial.object"
                     : k == Kind::Shortcuts ? "radial.shortcuts"
                                            : "radial.item";
    for (int c : context::overlays(ctx))
        if (std::strcmp(context::id_of(ctx, c), id) == 0)
            return true;
    return false;
}

/* ---- slots ---- */

/* The slot's data icon: the host's art for "game:<name>" (query icon.<name>), else our own. */
void data_icon(Ctx &ctx, const SlotDef &d, Slot &sl) {
    static const char kGame[] = "game:", kLib[] = "lib:";
    if (d.icon.compare(0, sizeof kGame - 1, kGame) == 0) {
        const std::string q = "icon." + d.icon.substr(sizeof kGame - 1);
        int32_t v = -1;
        if (ctx.host.query_int && ctx.host.query_int(ctx.host.user, q.c_str(), 0, &v) == 1 &&
            v >= 0)
            sl.icon = v;
    } else if (d.icon.compare(0, sizeof kLib - 1, kLib) == 0) {
        sl.lib_icon = d.icon.substr(sizeof kLib - 1);
    }
}

void fill_object(Ctx &ctx, State &s) {
    const WheelDef &def = s.defs[0];
    for (int i = 0; i < kSlots; ++i) {
        s.slots[i] = Slot();
        s.drawn_icon[i].clear();
        s.slots[i].label = def.slots[i].label;
        data_icon(ctx, def.slots[i], s.slots[i]);
    }
    fgp_radial_item items[kMaxItems];
    std::memset(items, 0, sizeof items);
    int n = -1;
    if (s.target != FGP_HANDLE_NONE && ctx.host.query_object_actions)
        n = ctx.host.query_object_actions(ctx.host.user, s.target, items, kMaxItems);
    if (n < 0 && s.target != FGP_HANDLE_NONE) {
        /* no verb list from the host: the default action and Look still work */
        fgp_target_info ti;
        std::memset(&ti, 0, sizeof ti);
        n = 0;
        if (ctx.host.query_target && ctx.host.query_target(ctx.host.user, s.target, &ti) &&
            ti.verb[0]) {
            items[n].slot = FGP_RADIAL_DEFAULT;
            std::snprintf(items[n].label, sizeof items[n].label, "%s", ti.verb);
            items[n].icon = -1;
            items[n].command = -FGP_CMD_INTERACT; /* marked: a plain command, see below */
            items[n].enabled = 1;
            ++n;
        }
        items[n].slot = FGP_RADIAL_LOOK;
        items[n].icon = -1;
        items[n].command = -FGP_CMD_LOOK;
        items[n].enabled = 1;
        ++n;
    }
    if (n > kMaxItems)
        n = kMaxItems;
    for (int k = 0; k < n; ++k) {
        const fgp_radial_item &it = items[k];
        for (int i = 0; i < kSlots; ++i) {
            if (def.slots[i].verb != it.slot)
                continue;
            Slot &sl = s.slots[i];
            size_t len = strnlen(it.label, sizeof it.label);
            if (len)
                sl.label.assign(it.label, len);
            sl.enabled = it.enabled != 0;
            if (it.icon >= 0) { /* the host's art for this verb wins over the data's */
                sl.icon = it.icon;
                sl.lib_icon.clear();
            }
            if (it.command < 0) {
                sl.cmd_type = -it.command;
                sl.command = sl.arg = 0;
            } else {
                sl.cmd_type = FGP_CMD_RADIAL_PICK;
                sl.command = it.command;
                sl.arg = it.arg;
            }
            break;
        }
    }
}

void fill_shortcuts(Ctx &ctx, State &s) {
    const WheelDef &def = s.defs[1];
    bool combat = in_combat(ctx);
    for (int i = 0; i < kSlots; ++i) {
        const SlotDef &d = def.slots[i];
        Slot &sl = s.slots[i];
        sl = Slot();
        s.drawn_icon[i].clear();
        sl.label = d.label;
        data_icon(ctx, d, sl);
        sl.enabled = d.action_id >= 0 && (d.combat || !combat);
        sl.cmd_type = FGP_CMD_HOST_ACTION;
        sl.command = d.action_id;
        int32_t v = 0;
        sl.badge = !d.badge_query.empty() && ctx.host.query_int &&
                   ctx.host.query_int(ctx.host.user, d.badge_query.c_str(), 0, &v) == 1 && v != 0;
    }
}

/* The item wheel: the data's slots, each offered when the focused node offers its verb. */
void fill_item(Ctx &ctx, State &s, const focus::WheelTarget &wt) {
    const WheelDef &def = s.defs[2];
    for (int i = 0; i < kSlots; ++i) {
        Slot &sl = s.slots[i];
        sl = Slot();
        s.drawn_icon[i].clear();
        sl.label = def.slots[i].label;
        data_icon(ctx, def.slots[i], sl);
        for (const focus::WheelVerbView &v : wt.verbs)
            if (v.id == def.slots[i].verb_id)
                sl.enabled = v.offered;
    }
}

const SlotDef &slot_def(State &s, int i) {
    return s.defs[def_index(s.kind)].slots[i];
}

/* ---- steering ---- */

/* Clockwise degrees from up, 0..360. */
double angle_of(float x, float y) {
    double a = std::atan2(double(x), double(-y)) * 180.0 / kPi;
    return a < 0 ? a + 360.0 : a;
}

double gap_deg(double a, double b) {
    double d = std::fabs(a - b);
    return d > 180.0 ? 360.0 - d : d;
}

int wedge_for(Ctx &ctx, State &s, float x, float y, int current) {
    double a = angle_of(x, y);
    if (current >= 0) {
        double keep = kWedgeDeg / 2 + tunables::value(ctx, s.t_hyst);
        if (gap_deg(a, current * kWedgeDeg) <= keep)
            return current;
    }
    return int(std::floor(a / kWedgeDeg + 0.5)) % kSlots;
}

gesture::AimStick steer_now(Ctx &ctx, State &s) {
    if (s.held)
        return s.held_aim;
    return s.kind == Kind::Shortcuts ? steer_tunable(ctx, s) : gesture::AimStick::Either;
}

void set_highlight(State &s, int h) {
    if (h >= 0 && h != s.highlight)
        ++s.wedges;
    s.highlight = h;
}

void steer(Ctx &ctx, State &s) {
    gesture::AimStick a = steer_now(ctx, s);
    float lx = 0, ly = 0, rx = 0, ry = 0;
    bindings::logical_stick(ctx, bindings::Stick::Left, &lx, &ly);
    bindings::logical_stick(ctx, bindings::Stick::Right, &rx, &ry);
    float x = 0, y = 0;
    const char *which = "";
    if (a == gesture::AimStick::Left ||
        (a == gesture::AimStick::Either && std::hypot(lx, ly) >= std::hypot(rx, ry))) {
        x = lx, y = ly, which = "left";
    } else if (a != gesture::AimStick::None) {
        x = rx, y = ry, which = "right";
    }
    float m = std::hypot(x, y);
    double engage = tunables::value(ctx, s.t_deadzone);
    if (m > 0 && m >= engage) {
        s.aim_on = s.aim_valid = true;
        s.ax = x / m;
        s.ay = y / m;
        if (s.stick_used.empty())
            s.stick_used = which;
        else if (s.stick_used != which)
            s.stick_used = "both";
    } else if (s.aim_on) {
        s.aim_on = false;
        s.aim_off_us = ctx.now_us;
    }
    bool latched = s.aim_on || (s.aim_valid && double(ctx.now_us - s.aim_off_us) <=
                                                   tunables::value(ctx, s.t_latch) * kUsPerMs);
    if (!latched)
        s.aim_valid = false;
    set_highlight(s, latched ? wedge_for(ctx, s, s.ax, s.ay, s.highlight) : -1);
}

/* ---- open / pick / close ---- */

const char *kind_name(Kind k) {
    return k == Kind::Object      ? "object"
           : k == Kind::Shortcuts ? "shortcuts"
           : k == Kind::Item      ? "item"
                                  : "";
}

void emit_record(Ctx &ctx, const Record &r) {
    cJSON *o = cJSON_CreateObject();
    if (!o)
        return;
    cJSON_AddStringToObject(o, "event", "wheel");
    cJSON_AddStringToObject(o, "wheel", kind_name(r.kind));
    cJSON_AddStringToObject(o, "result", r.result.c_str());
    cJSON_AddNumberToObject(o, "slot", r.slot);
    cJSON_AddStringToObject(o, "dir", r.slot >= 0 ? kDirNames[r.slot] : "");
    cJSON_AddStringToObject(o, "label", r.label.c_str());
    cJSON_AddBoolToObject(o, "dimmed", r.dimmed);
    cJSON_AddStringToObject(o, "opener", r.opener.c_str());
    cJSON_AddStringToObject(o, "stick", r.stick.c_str());
    cJSON_AddNumberToObject(o, "steps", r.steps);
    cJSON_AddNumberToObject(o, "wedges", r.wedges);
    cJSON_AddNumberToObject(o, "ms", r.ms);
    char *txt = cJSON_PrintUnformatted(o);
    cJSON_Delete(o);
    if (txt) {
        emit_event(ctx, txt);
        cJSON_free(txt);
    }
}

void emit_toast(Ctx &ctx, const std::string &text) {
    overlay::hud::toast(ctx, text); /* the event and the drawn line (G02) */
}

void reset_aim(State &s) {
    s.aim_on = s.aim_valid = false;
    s.highlight = -1;
    s.wedges = 0;
    s.stick_used.clear();
}

bool open(Ctx &ctx, State &s, Kind k, const bindings::ActionEvent &e, bool held) {
    focus::WheelTarget wt;
    if (k == Kind::Item && (!focus::wheel_target(ctx, &wt) || wt.wheel != "item")) {
        /* no wheel on this node (or a wheel we do not have): the hold is a plain A */
        if (!wt.wheel.empty())
            logf(ctx, FGP_LOG_WARN, "wheel: no wheel '%s'", wt.wheel.c_str());
        bindings::close_wheels(ctx);
        focus::request_activate(ctx);
        return false;
    }
    s.kind = k;
    s.held = held;
    s.opener = e.input;
    s.held_aim = gesture::AimStick::None;
    if (held) {
        const bindings::Binding *b = bindings::lookup_in(ctx, e.context, e.input);
        s.held_aim = b ? b->spec.aim : gesture::AimStick::Either;
        if (k == Kind::Shortcuts && s.held_aim != gesture::AimStick::None)
            s.held_aim = steer_tunable(ctx, s); /* as bindings.cc does for the gesture */
    }
    s.opened_us = ctx.now_us;
    s.map_generation = ctx.host_state.map_generation;
    reset_aim(s);
    s.name.clear();
    s.target = FGP_HANDLE_NONE;
    if (k == Kind::Object) {
        s.target = world::focus::press_target(ctx);
        if (s.target == world::combat::kGroundHandle)
            s.target = FGP_HANDLE_NONE; /* "Ground" is no object: the wheel for yourself */
        if (s.target == FGP_HANDLE_NONE && ctx.host.query_handle) {
            fgp_handle p = FGP_HANDLE_NONE;
            if (ctx.host.query_handle(ctx.host.user, "player", &p) == 1)
                s.target = p; /* no focus: the wheel for yourself (UX §2.4) */
        }
        fgp_object o;
        std::memset(&o, 0, sizeof o);
        if (s.target != FGP_HANDLE_NONE && ctx.host.query_object &&
            ctx.host.query_object(ctx.host.user, s.target, &o) == 1)
            s.name.assign(o.name, strnlen(o.name, sizeof o.name));
        fill_object(ctx, s);
    } else if (k == Kind::Item) {
        s.name = wt.name;
        s.ui_x = wt.rect.x + wt.rect.w / 2;
        s.ui_y = wt.rect.y + wt.rect.h / 2;
        s.ui_token = wt.token;
        fill_item(ctx, s, wt);
    } else {
        fill_shortcuts(ctx, s);
    }
    ++s.opens;
    logf(ctx, FGP_LOG_DEBUG, "wheel: %s opened by %s", kind_name(k),
         e.input >= 0 ? gesture::input_name(e.input) : "-");
    return true;
}

void finish(Ctx &ctx, State &s, const char *result, int slot, int steps, bool dimmed) {
    Record r;
    r.kind = s.kind;
    r.result = result;
    r.slot = slot;
    r.label = slot >= 0 ? s.slots[slot].label : "";
    r.dimmed = dimmed;
    r.opener = s.opener >= 0 ? gesture::input_name(s.opener) : "";
    r.stick = s.stick_used;
    r.steps = steps;
    r.wedges = s.wedges;
    r.ms = double(ctx.now_us - s.opened_us) / kUsPerMs;
    s.last = r;
    emit_record(ctx, r);
    s.kind = Kind::None;
    s.held = false;
    s.opener = -1;
    s.target = FGP_HANDLE_NONE;
    s.ui_token = 0;
    reset_aim(s);
}

void close(Ctx &ctx, State &s, const char *why) {
    if (s.kind == Kind::None)
        return;
    ++s.cancels;
    finish(ctx, s, why, -1, 0, false);
}

void pick(Ctx &ctx, State &s, int slot, int steps) {
    if (s.kind == Kind::None)
        return;
    if (slot < 0 || slot >= kSlots) {
        close(ctx, s, "nothing");
        return;
    }
    Slot &sl = s.slots[slot];
    if (!sl.enabled || (s.kind != Kind::Item && sl.cmd_type == 0) ||
        s.map_generation != ctx.host_state.map_generation) {
        ++s.cancels;
        finish(ctx, s, "dimmed", slot, steps, true);
        return;
    }
    if (s.kind == Kind::Item) {
        /* the focus runtime runs the node's verb on the target the wheel opened on */
        if (!focus::run_wheel_verb(ctx, s.ui_token, slot_def(s, slot).verb_id)) {
            ++s.cancels;
            finish(ctx, s, "gone", slot, steps, false);
            return;
        }
        ++s.picks;
        finish(ctx, s, "picked", slot, steps, false);
        return;
    }
    fgp_command c;
    std::memset(&c, 0, sizeof c);
    c.struct_size = sizeof c;
    c.type = sl.cmd_type;
    c.phases = FGP_PHASE_WORLD | FGP_PHASE_COMBAT_TURN;
    c.map_generation = ctx.host_state.map_generation;
    if (s.kind == Kind::Object) {
        if (s.target == FGP_HANDLE_NONE || !ctx.host.query_object) {
            ++s.cancels;
            finish(ctx, s, "gone", slot, steps, false);
            return;
        }
        fgp_object o;
        if (ctx.host.query_object(ctx.host.user, s.target, &o) != 1) {
            ++s.cancels;
            finish(ctx, s, "gone", slot, steps, false);
            return;
        }
        c.target = s.target;
        c.arg = sl.cmd_type == FGP_CMD_RADIAL_PICK ? sl.command : 0;
        c.arg2 = sl.cmd_type == FGP_CMD_RADIAL_PICK ? sl.arg : 0;
    } else {
        c.target = FGP_HANDLE_NONE;
        c.arg = sl.command;
        if (!slot_def(s, slot).toast.empty())
            emit_toast(ctx, slot_def(s, slot).toast);
    }
    bindings::enqueue(ctx, c);
    ++s.picks;
    finish(ctx, s, "picked", slot, steps, false);
}

Kind kind_of(const std::string &text) {
    if (text == "radial.open:object")
        return Kind::Object;
    if (text == "radial.open:shortcuts")
        return Kind::Shortcuts;
    if (text == "radial.open:item")
        return Kind::Item;
    return Kind::None;
}

void handle(Ctx &ctx, State &s, const bindings::ActionEvent &e) {
    const std::string &t = e.action->text;
    using bindings::Phase;
    Kind k = kind_of(t);
    if (k != Kind::None) {
        switch (e.phase) {
        case Phase::Open:
        case Phase::Tap:
        case Phase::Press:
            if (s.kind != Kind::None)
                close(ctx, s, "replaced");
            if (!overlay_on(ctx, k))
                return; /* the binding layer did not open it (e.g. a guarded context) */
            if (!open(ctx, s, k, e, e.phase == Phase::Open))
                s.kind = Kind::None;
            return;
        case Phase::Release:
            if (s.kind != k || !s.held || e.input != s.opener)
                return;
            if (e.aimed) {
                set_highlight(s, wedge_for(ctx, s, e.ax, e.ay, s.highlight));
                pick(ctx, s, s.highlight, 1);
            } else if (overlay_on(ctx, k)) {
                s.held = false; /* stays open: A picks, B closes */
            } else {
                close(ctx, s, "centred");
            }
            return;
        case Phase::Cancel:
            if (s.kind == k)
                close(ctx, s, "cancelled");
            return;
        default:
            return;
        }
    }
    if (s.kind == Kind::None)
        return;
    bool trigger = e.phase == Phase::Press || e.phase == Phase::Tap;
    if (trigger && t == "radial.pick")
        pick(ctx, s, s.highlight, 2);
    else if (trigger && t == "radial.close")
        close(ctx, s, "closed");
}

/* ---- drawing ---- */

bool raster(Ctx &ctx, overlay::OverlayState &ov, int id, Raster &r, const std::string &text,
            uint32_t rgba) {
    if (text.empty() || !ctx.host.rasterize_text || !ctx.host.free_buffer)
        return false;
    if (r.ok && r.text == text && r.rgba == rgba && r.palette == ctx.host_state.palette_generation)
        return true;
    void *px = nullptr;
    int32_t w = 0, h = 0;
    r.ok = false;
    if (ctx.host.rasterize_text(ctx.host.user, text.c_str(), 0, rgba, &px, &w, &h) && px && w > 0 &&
        h > 0) {
        ov.list.set_image(id, w, h, px);
        r.text = text;
        r.rgba = rgba;
        r.palette = ctx.host_state.palette_generation;
        r.w = w;
        r.h = h;
        r.ok = true;
    }
    if (px)
        ctx.host.free_buffer(ctx.host.user, px);
    return r.ok;
}

/* Size of a text drawn with raster() or, without it, the built-in font. */
void text_size(const Raster &r, bool ok, const std::string &text, int *w, int *h) {
    if (ok) {
        *w = r.w;
        *h = r.h;
    } else {
        *w = int(text.size()) * overlay::kFontCellW;
        *h = text.empty() ? 0 : overlay::kFontCellH;
    }
}

void draw_text(overlay::OverlayState &ov, int id, const Raster &r, bool ok, const std::string &text,
               int x, int y, uint32_t rgba) {
    if (ok)
        ov.list.image(FGP_SPACE_LOGICAL, id, {0, 0, r.w, r.h}, {x, y, r.w, r.h});
    else if (!text.empty())
        ov.list.text(FGP_SPACE_LOGICAL, x, y, text.c_str(), rgba);
}

const Icon *icon_for(Ctx &ctx, State &s, overlay::OverlayState &ov, int32_t icon, int *id) {
    if (icon < 0 || !ctx.host.fetch_icon || !ctx.host.free_buffer)
        return nullptr;
    size_t i = 0;
    for (; i < s.icons.size(); ++i)
        if (s.icons[i].icon == icon)
            break;
    if (i == s.icons.size()) {
        if (s.icons.size() >= size_t(kMaxIcons))
            return nullptr;
        s.icons.push_back(Icon());
        s.icons[i].icon = icon;
    }
    Icon &ic = s.icons[i];
    *id = kIconImages + int(i);
    if (ic.ok && ic.palette == ctx.host_state.palette_generation)
        return &ic;
    void *px = nullptr;
    int32_t w = 0, h = 0;
    ic.ok = false;
    if (ctx.host.fetch_icon(ctx.host.user, icon, &px, &w, &h) == 1 && px && w > 0 && h > 0) {
        ov.list.set_image(*id, w, h, px);
        ic.w = w;
        ic.h = h;
        ic.palette = ctx.host_state.palette_generation;
        ic.ok = true;
    }
    if (px)
        ctx.host.free_buffer(ctx.host.user, px);
    return ic.ok ? &ic : nullptr;
}

bool disjoint(const fgp_rect &a, const fgp_rect &b, int gap) {
    return a.x + a.w + gap <= b.x || b.x + b.w + gap <= a.x || a.y + a.h + gap <= b.y ||
           b.y + b.h + gap <= a.y;
}

fgp_rect shifted(fgp_rect r, int dx, int dy) {
    r.x += dx;
    r.y += dy;
    return r;
}

void draw(Ctx &ctx, State &s) {
    overlay::OverlayState *ov = overlay::state(ctx);
    if (!ov || ctx.host_state.overlay_suppressed)
        return;
    const uint32_t amber = uint32_t(tunables::value(ctx, s.t_color));
    const int base_radius = int(tunables::value(ctx, s.t_radius));

    /* measure the wedges and the centre first: the layout keeps them apart and on screen */
    CellSize sizes[kSlots];
    int icon_ids[kSlots];
    bool lib_icon[kSlots];
    bool label_ok[kSlots];
    uint32_t text_rgba[kSlots];
    std::string labels[kSlots];
    for (int i = 0; i < kSlots; ++i) {
        const Slot &sl = s.slots[i];
        CellSize &c = sizes[i];
        icon_ids[i] = -1;
        lib_icon[i] = false;
        label_ok[i] = false;
        text_rgba[i] = i == s.highlight ? amber : sl.enabled ? kTextRgba : kDimTextRgba;
        labels[i] = sl.label + (sl.badge ? " *" : "");
        c.present = !sl.label.empty();
        if (!c.present)
            continue;
        int id = -1;
        if (const Icon *ic = icon_for(ctx, s, *ov, sl.icon, &id)) {
            icon_ids[i] = id;
            c.iw = ic->w;
            c.ih = ic->h;
        } else if (!sl.lib_icon.empty() &&
                   overlay::hud::glyph_size(ctx, sl.lib_icon, &c.iw, &c.ih)) {
            lib_icon[i] = true; /* our own art (data/glyphs), drawn by the hud like a badge */
        }
        label_ok[i] = raster(ctx, *ov, kLabelImages + i, s.labels[i], labels[i], text_rgba[i]);
        text_size(s.labels[i], label_ok[i], labels[i], &c.lw, &c.lh);
    }

    /* centre: the target's name, then the button (or why the highlighted wedge is dimmed) */
    std::string note;
    if (s.highlight >= 0 && !s.slots[s.highlight].enabled)
        note = slot_def(s, s.highlight).reason;
    else if (s.highlight >= 0 && s.slots[s.highlight].badge)
        note = slot_def(s, s.highlight).badge_text;
    else
        note = s.opener >= 0 ? center_glyph(s.opener) : std::string("A");
    /* the opening button as its glyph (G02), the text only when there is no art */
    std::string glyph;
    if (!(s.highlight >= 0 && (!s.slots[s.highlight].enabled || s.slots[s.highlight].badge)))
        glyph = overlay::hud::glyph_for(ctx, s.opener >= 0 ? gesture::input_name(s.opener) : "a");
    int gw = 0, gh = 0;
    if (!glyph.empty() && overlay::hud::glyph_size(ctx, glyph, &gw, &gh))
        note.clear();
    else
        glyph.clear();
    std::string name = s.kind == Kind::Object || s.kind == Kind::Item ? s.name : std::string();
    bool name_ok = raster(ctx, *ov, kNameImage, s.name_r, name, kTextRgba);
    bool note_ok = raster(ctx, *ov, kNoteImage, s.note_r, note, amber);
    int nw = 0, nh = 0, tw = 0, th = 0;
    text_size(s.name_r, name_ok, name, &nw, &nh);
    text_size(s.note_r, note_ok, note, &tw, &th);
    if (!glyph.empty()) {
        tw = gw;
        th = gh + kPad;
    }
    const int bw = (nw > tw ? nw : tw) + 2 * kPad, bh = nh + th + 2 * kPad;

    const Layout lay = layout(sizes, base_radius, bw, bh);

    int cx = ctx.host_state.player_x, cy = ctx.host_state.player_y;
    if (s.kind == Kind::Item)
        cx = s.ui_x, cy = s.ui_y;
    if (s.kind == Kind::Object && s.target != FGP_HANDLE_NONE && ctx.host.query_object) {
        fgp_object o;
        std::memset(&o, 0, sizeof o);
        if (ctx.host.query_object(ctx.host.user, s.target, &o) == 1)
            cx = o.hot_x, cy = o.hot_y;
    }
    const int half_w = lay.radius + lay.cell_w / 2 + kMargin,
              half_h = lay.radius + lay.cell_h / 2 + kMargin;
    const int sw = ctx.host_state.screen_w, sh = ctx.host_state.screen_h - kInterfaceBarH;
    if (sw > 2 * half_w)
        cx = cx < half_w ? half_w : cx > sw - half_w ? sw - half_w : cx;
    else
        cx = sw / 2;
    if (sh > 2 * half_h)
        cy = cy < half_h ? half_h : cy > sh - half_h ? sh - half_h : cy;
    else
        cy = sh / 2;

    /* ring, and the highlighted direction on it */
    const fgp_rect ring = {cx - lay.radius, cy - lay.radius, 2 * lay.radius, 2 * lay.radius};
    ov->list.arc(FGP_SPACE_LOGICAL, ring, 0, 360000, kRingRgba, kPad);
    if (s.highlight >= 0) {
        const int sweep = int(kWedgeDeg * 1000);
        ov->list.arc(FGP_SPACE_LOGICAL, ring, s.highlight * sweep - sweep / 2, sweep, amber, kPad);
    }

    s.drawn = Layout();
    for (std::string &di : s.drawn_icon)
        di.clear();
    s.drawn.radius = lay.radius;
    s.drawn.cell_w = lay.cell_w;
    s.drawn.cell_h = lay.cell_h;
    s.drawn.centre = shifted(lay.centre, cx, cy);
    for (int i = 0; i < kSlots; ++i) {
        const SlotRects &r = lay.slots[i];
        if (!r.present)
            continue;
        const Slot &sl = s.slots[i];
        SlotRects &out = s.drawn.slots[i];
        out.present = true;
        out.cell = shifted(r.cell, cx, cy);
        out.icon = shifted(r.icon, cx, cy);
        out.label = shifted(r.label, cx, cy);
        ov->list.rect_fill(FGP_SPACE_LOGICAL, out.cell, kBoxRgba);
        s.drawn_icon[i] = icon_ids[i] >= 0 ? "host" : lib_icon[i] ? "lib" : "box";
        if (icon_ids[i] >= 0) {
            const fgp_rect dst = {out.icon.x + (out.icon.w - sizes[i].iw) / 2,
                                  out.icon.y + (out.icon.h - sizes[i].ih) / 2, sizes[i].iw,
                                  sizes[i].ih};
            ov->list.image(FGP_SPACE_LOGICAL, icon_ids[i], {0, 0, sizes[i].iw, sizes[i].ih}, dst);
        } else if (lib_icon[i]) {
            overlay::hud::draw_glyph(ctx, sl.lib_icon, out.icon.x + (out.icon.w - sizes[i].iw) / 2,
                                     out.icon.y + (out.icon.h - sizes[i].ih) / 2, i == s.highlight);
        } else { /* no icon from the host: a plain box keeps every wedge the same shape */
            ov->list.rect_fill(FGP_SPACE_LOGICAL, out.icon, kFallbackRgba);
            ov->list.rect_outline(FGP_SPACE_LOGICAL, out.icon, kFallbackEdgeRgba, 1);
        }
        if (!sl.enabled)
            ov->list.rect_fill(FGP_SPACE_LOGICAL, out.icon, kDimRgba);
        draw_text(*ov, kLabelImages + i, s.labels[i], label_ok[i], labels[i], out.label.x,
                  out.label.y, text_rgba[i]);
        if (sl.badge)
            ov->list.rect_outline(FGP_SPACE_LOGICAL, out.cell, kBadgeRgba, 1);
        if (i == s.highlight) {
            ov->list.rect_outline(FGP_SPACE_LOGICAL, out.cell, amber, kPad - 1);
            /* the button that picks it: letting go of the opening button while it is held,
               else what radial.pick is bound to (A) */
            if (sl.enabled) {
                std::string pick = s.held && s.opener >= 0
                                       ? overlay::hud::glyph_for(ctx, gesture::input_name(s.opener))
                                       : overlay::hud::glyph_for_action(ctx, "radial.pick");
                if (pick.empty())
                    pick = overlay::hud::glyph_for(ctx, "a");
                int pw = 0, ph = 0;
                if (overlay::hud::glyph_size(ctx, pick, &pw, &ph))
                    overlay::hud::draw_glyph(ctx, pick, out.cell.x + out.cell.w - pw - kPad,
                                             out.cell.y + kPad, true);
                s.drawn.pick_glyph = pick;
            }
        }
    }

    ov->list.rect_fill(FGP_SPACE_LOGICAL, s.drawn.centre, kBoxRgba);
    draw_text(*ov, kNameImage, s.name_r, name_ok, name, cx - nw / 2, cy - bh / 2 + kPad, kTextRgba);
    if (!glyph.empty())
        overlay::hud::draw_glyph(ctx, glyph, cx - tw / 2, cy - bh / 2 + kPad + nh + kPad / 2, true);
    else
        draw_text(*ov, kNoteImage, s.note_r, note_ok, note, cx - tw / 2, cy - bh / 2 + kPad + nh,
                  amber);
}

/* ---- module hooks ---- */

bool w_init(Ctx &, void **out) {
    State *s = new (std::nothrow) State();
    if (!s)
        return false;
    *out = s;
    return true;
}

void w_start(Ctx &ctx, void *p) {
    State &s = *static_cast<State *>(p);
    s.t_deadzone = tunables::find(ctx, "radial.deadzone");
    s.t_latch = tunables::find(ctx, "radial.latch_ms");
    s.t_hyst = tunables::find(ctx, "wheel.hysteresis_deg");
    s.t_radius = tunables::find(ctx, "wheel.radius_px");
    s.t_steer = tunables::find(ctx, "wheel.steer");
    s.t_color = tunables::find(ctx, "overlay.focus_color");
    std::string err;
    if (!load_def(ctx, "wheels/object.json", Kind::Object, &s.defs[0], &err) ||
        !load_def(ctx, "wheels/shortcuts.json", Kind::Shortcuts, &s.defs[1], &err) ||
        !load_def(ctx, "wheels/item.json", Kind::Item, &s.defs[2], &err)) {
        s.load_error = err;
        logf(ctx, FGP_LOG_WARN, "wheel: %s; wheels are off", err.c_str());
    }
}

void w_tick(Ctx &ctx, void *p, uint64_t) {
    State &s = *static_cast<State *>(p);
    if (!s.defs[0].loaded || !s.defs[1].loaded || !s.defs[2].loaded)
        return;
    for (const bindings::ActionEvent &e : bindings::actions(ctx))
        handle(ctx, s, e);
    if (s.kind == Kind::None)
        return;
    if (!overlay_on(ctx, s.kind) || s.map_generation != ctx.host_state.map_generation) {
        bindings::close_wheels(ctx);
        close(ctx, s, "closed");
        return;
    }
    gesture::Engine *eng = gesture::engine(ctx);
    if (s.held && (s.opener < 0 || !eng || !eng->down(s.opener)))
        s.held = false; /* toggle mode: the button was let go, the wheel stays open */
    steer(ctx, s);
    draw(ctx, s);
}

void w_reset(Ctx &ctx, void *p, ResetReason) {
    State &s = *static_cast<State *>(p);
    close(ctx, s, "reset");
}

void w_dump(Ctx &, void *p, cJSON *obj) {
    State &s = *static_cast<State *>(p);
    const char *kinds[] = {"", "object", "shortcuts", "item"};
    cJSON_AddBoolToObject(obj, "open", s.kind != Kind::None);
    cJSON_AddStringToObject(obj, "kind", kinds[int(s.kind)]);
    cJSON_AddStringToObject(obj, "phase", s.kind == Kind::None ? "" : s.held ? "held" : "open");
    char buf[24];
    std::snprintf(buf, sizeof buf, "0x%llx", static_cast<unsigned long long>(s.target));
    cJSON_AddStringToObject(obj, "target", buf);
    cJSON_AddStringToObject(obj, "name", s.name.c_str());
    cJSON_AddStringToObject(obj, "opener", s.opener >= 0 ? gesture::input_name(s.opener) : "");
    cJSON_AddNumberToObject(obj, "highlight", s.highlight);
    cJSON_AddStringToObject(obj, "highlight_label",
                            s.highlight >= 0 ? s.slots[s.highlight].label.c_str() : "");
    cJSON *arr = cJSON_AddArrayToObject(obj, "slots");
    for (int i = 0; s.kind != Kind::None && i < kSlots; ++i) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "dir", kDirNames[i]);
        cJSON_AddStringToObject(o, "label", s.slots[i].label.c_str());
        cJSON_AddBoolToObject(o, "enabled", s.slots[i].enabled);
        if (!s.drawn_icon[i].empty())
            cJSON_AddStringToObject(o, "icon", s.drawn_icon[i].c_str());
        if (s.slots[i].badge)
            cJSON_AddBoolToObject(o, "badge", true);
        if (!s.slots[i].enabled && !slot_def(s, i).reason.empty())
            cJSON_AddStringToObject(o, "reason", slot_def(s, i).reason.c_str());
        cJSON_AddItemToArray(arr, o);
    }
    cJSON_AddNumberToObject(obj, "opens", s.opens);
    cJSON_AddNumberToObject(obj, "picks", s.picks);
    cJSON_AddNumberToObject(obj, "cancels", s.cancels);
    cJSON *l = cJSON_AddObjectToObject(obj, "last");
    cJSON_AddStringToObject(l, "wheel", kinds[int(s.last.kind)]);
    cJSON_AddStringToObject(l, "result", s.last.result.c_str());
    cJSON_AddStringToObject(l, "label", s.last.label.c_str());
    cJSON_AddStringToObject(l, "dir", s.last.slot >= 0 ? kDirNames[s.last.slot] : "");
    cJSON_AddStringToObject(l, "opener", s.last.opener.c_str());
    cJSON_AddStringToObject(l, "stick", s.last.stick.c_str());
    cJSON_AddNumberToObject(l, "steps", s.last.steps);
    cJSON_AddNumberToObject(l, "wedges", s.last.wedges);
    cJSON_AddNumberToObject(l, "ms", s.last.ms);
    if (!s.load_error.empty())
        cJSON_AddStringToObject(obj, "error", s.load_error.c_str());
}

void w_shutdown(Ctx &, void *p) {
    delete static_cast<State *>(p);
}

} // namespace

int dir_index(const char *name) {
    for (int i = 0; name && i < kSlots; ++i)
        if (std::strcmp(kDirNames[i], name) == 0)
            return i;
    return -1;
}

Layout layout(const CellSize cells[kSlots], int base_radius, int centre_w, int centre_h) {
    Layout L;
    int iw = 0, ih = 0, lw = 0, lh = 0, n = 0;
    for (int i = 0; i < kSlots; ++i) {
        if (!cells[i].present)
            continue;
        ++n;
        iw = std::max(iw, cells[i].iw);
        ih = std::max(ih, cells[i].ih);
        lw = std::max(lw, cells[i].lw);
        lh = std::max(lh, cells[i].lh);
    }
    if (iw <= 0 || ih <= 0)
        iw = ih = kFallbackIcon;
    L.cell_w = std::max(iw, lw) + 2 * kPad;
    L.cell_h = ih + (lh ? kPad + lh : 0) + 2 * kPad;
    L.centre = {-centre_w / 2, -centre_h / 2, centre_w, centre_h};
    const int limit = std::max(base_radius, 1) * 8 + L.cell_w + L.cell_h + centre_w + centre_h;
    for (int R = std::max(base_radius, 1); R <= limit; ++R) {
        L.radius = R;
        for (int i = 0; i < kSlots; ++i) {
            SlotRects &r = L.slots[i];
            r = SlotRects();
            if (!cells[i].present)
                continue;
            const double a = i * kWedgeDeg * kPi / 180.0;
            const int x = int(std::lround(R * std::sin(a))) - L.cell_w / 2;
            const int y = -int(std::lround(R * std::cos(a))) - L.cell_h / 2;
            r.present = true;
            r.cell = {x, y, L.cell_w, L.cell_h};
            r.icon = {x + (L.cell_w - iw) / 2, y + kPad, iw, ih};
            r.label = {x + (L.cell_w - cells[i].lw) / 2, y + kPad + ih + kPad, cells[i].lw,
                       cells[i].lh};
        }
        bool ok = true;
        for (int i = 0; ok && i < kSlots; ++i) {
            if (!L.slots[i].present)
                continue;
            if (centre_w > 0 && centre_h > 0 && !disjoint(L.slots[i].cell, L.centre, kCellGap))
                ok = false;
            for (int j = i + 1; ok && j < kSlots; ++j)
                if (L.slots[j].present && !disjoint(L.slots[i].cell, L.slots[j].cell, kCellGap))
                    ok = false;
        }
        if (ok || n == 0)
            break;
    }
    return L;
}

Layout last_layout(Ctx &ctx) {
    State *s = state(ctx);
    return s && s->kind != Kind::None ? s->drawn : Layout();
}

std::string center_glyph(int input) {
    if (input < 0)
        return std::string();
    if (input == FGP_BTN_START)
        return "Menu";
    if (input == FGP_BTN_BACK)
        return "View";
    return upper_name(input);
}

View view(Ctx &ctx) {
    View v;
    State *s = state(ctx);
    if (!s || s->kind == Kind::None)
        return v;
    v.kind = s->kind;
    v.held = s->held;
    v.target = s->target;
    v.name = s->name;
    v.opener = s->opener;
    v.highlight = s->highlight;
    for (int i = 0; i < kSlots; ++i) {
        v.slots[i].label = s->slots[i].label;
        v.slots[i].enabled = s->slots[i].enabled;
        v.slots[i].badge = s->slots[i].badge;
        if (!s->slots[i].enabled)
            v.slots[i].reason = slot_def(*s, i).reason;
        v.slots[i].icon = s->drawn_icon[i];
    }
    return v;
}

bool is_open(Ctx &ctx) {
    State *s = state(ctx);
    return s && s->kind != Kind::None;
}

} // namespace wheel
} // namespace fgp

extern const fgp::Module fgp_module_wheel = {
    "wheel", fgp::wheel::w_init,  fgp::wheel::w_start, fgp::wheel::w_tick,    nullptr,
    nullptr, fgp::wheel::w_reset, fgp::wheel::w_dump,  fgp::wheel::w_shutdown};
