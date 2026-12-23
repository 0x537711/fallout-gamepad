/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* `.fgps` v1 parser. See script.h for the grammar. */

#include "harness/script.h"

#include "fallout_gamepad/fallout_gamepad.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace fgp {
namespace harness {
namespace {

constexpr int kMaxPressCount = 100;
constexpr uint64_t kMaxDurationUs = 24ull * 3600 * 1000000; /* sanity bound: a day */

struct NamedValue {
    const char *name;
    int value;
};

const NamedValue kButtons[] = {
    {"a", FGP_BTN_SOUTH},
    {"south", FGP_BTN_SOUTH},
    {"b", FGP_BTN_EAST},
    {"east", FGP_BTN_EAST},
    {"x", FGP_BTN_WEST},
    {"west", FGP_BTN_WEST},
    {"y", FGP_BTN_NORTH},
    {"north", FGP_BTN_NORTH},
    {"view", FGP_BTN_BACK},
    {"back", FGP_BTN_BACK},
    {"guide", FGP_BTN_GUIDE},
    {"menu", FGP_BTN_START},
    {"start", FGP_BTN_START},
    {"ls", FGP_BTN_LSTICK},
    {"rs", FGP_BTN_RSTICK},
    {"lb", FGP_BTN_LSHOULDER},
    {"rb", FGP_BTN_RSHOULDER},
    {"dpad_up", FGP_BTN_DPAD_UP},
    {"dpad_down", FGP_BTN_DPAD_DOWN},
    {"dpad_left", FGP_BTN_DPAD_LEFT},
    {"dpad_right", FGP_BTN_DPAD_RIGHT},
    {"misc1", FGP_BTN_MISC1},
    {"paddle_l4", FGP_BTN_PADDLE_L4},
    {"paddle_r4", FGP_BTN_PADDLE_R4},
    {"paddle_l5", FGP_BTN_PADDLE_L5},
    {"paddle_r5", FGP_BTN_PADDLE_R5},
    {"touchpad", FGP_BTN_TOUCHPAD},
};

const NamedValue kFamilies[] = {
    {"generic", FGP_FAMILY_GENERIC},         {"xbox", FGP_FAMILY_XBOX},
    {"playstation", FGP_FAMILY_PLAYSTATION}, {"nintendo", FGP_FAMILY_NINTENDO},
    {"steamdeck", FGP_FAMILY_STEAMDECK},     {"steam_controller", FGP_FAMILY_STEAM_CONTROLLER},
};

template <size_t N> int lookup(const NamedValue (&table)[N], const std::string &name) {
    for (const NamedValue &nv : table)
        if (name == nv.name)
            return nv.value;
    return -1;
}

struct Token {
    std::string text;
    bool quoted;
};

/* Split a line into tokens. Returns false (with *msg) on an unterminated quote. Stops at a
   comment. */
bool tokenize(const std::string &line, std::vector<Token> *out, std::string *msg) {
    out->clear();
    size_t i = 0;
    const size_t n = line.size();
    while (i < n) {
        while (i < n && (line[i] == ' ' || line[i] == '\t' || line[i] == '\r'))
            ++i;
        if (i >= n || line[i] == '#')
            break;
        Token t{std::string(), false};
        while (i < n && line[i] != ' ' && line[i] != '\t' && line[i] != '\r') {
            if (line[i] == '"') {
                size_t close = line.find('"', i + 1);
                if (close == std::string::npos) {
                    *msg = "unterminated quote";
                    return false;
                }
                t.text.append(line, i + 1, close - i - 1);
                t.quoted = true;
                i = close + 1;
            } else {
                t.text.push_back(line[i++]);
            }
        }
        out->push_back(t);
    }
    return true;
}

bool parse_float(const std::string &s, float lo, float hi, float *out) {
    if (s.empty())
        return false;
    char *end = nullptr;
    const double v = std::strtod(s.c_str(), &end);
    if (!end || *end != '\0' || !std::isfinite(v) || v < lo || v > hi)
        return false;
    *out = static_cast<float>(v);
    return true;
}

bool parse_int(const std::string &s, long lo, long hi, int32_t *out) {
    if (s.empty())
        return false;
    char *end = nullptr;
    const long v = std::strtol(s.c_str(), &end, 10);
    if (!end || *end != '\0' || v < lo || v > hi)
        return false;
    *out = static_cast<int32_t>(v);
    return true;
}

bool valid_name(const std::string &s) {
    if (s.empty() || s.size() > 63)
        return false;
    for (char c : s) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                        (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.';
        if (!ok)
            return false;
    }
    return s[0] != '.';
}

bool parse_predicate(const std::string &tok, Predicate *p, std::string *msg) {
    size_t i = tok.find_first_of("!<>=");
    if (i == std::string::npos || i == 0) {
        *msg = "expected a predicate PATH=VALUE (or != < <= > >=), got '" + tok + "'";
        return false;
    }
    p->path = tok.substr(0, i);
    size_t vstart;
    if (tok.compare(i, 2, "!=") == 0) {
        p->cmp = Cmp::Ne;
        vstart = i + 2;
    } else if (tok.compare(i, 2, "<=") == 0) {
        p->cmp = Cmp::Le;
        vstart = i + 2;
    } else if (tok.compare(i, 2, ">=") == 0) {
        p->cmp = Cmp::Ge;
        vstart = i + 2;
    } else if (tok[i] == '=') {
        p->cmp = Cmp::Eq;
        vstart = i + 1;
    } else if (tok[i] == '<') {
        p->cmp = Cmp::Lt;
        vstart = i + 1;
    } else if (tok[i] == '>') {
        p->cmp = Cmp::Gt;
        vstart = i + 1;
    } else {
        *msg = "bad operator in predicate '" + tok + "'";
        return false;
    }
    p->value = tok.substr(vstart);
    if (p->value.empty()) {
        *msg = "predicate '" + tok + "' has no value (use null for a missing value)";
        return false;
    }
    for (char c : p->path) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                        (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.' || c == '[' ||
                        c == ']';
        if (!ok) {
            *msg = "bad character in predicate path '" + p->path + "'";
            return false;
        }
    }
    return true;
}

/* ---- per-command argument parsers ------------------------------------------------------- */

using Args = std::vector<Token>; /* without the command word */
using ParseFn = bool (*)(const Args &a, Command *c, std::string *msg);

bool want(const Args &a, size_t lo, size_t hi, const char *usage, std::string *msg) {
    if (a.size() >= lo && a.size() <= hi)
        return true;
    *msg = std::string("usage: ") + usage;
    return false;
}

bool name_arg(const Token &t, const char *what, std::string *out, std::string *msg) {
    if (!valid_name(t.text)) {
        *msg = std::string("invalid ") + what + " '" + t.text + "' (1-63 chars of [A-Za-z0-9_.-])";
        return false;
    }
    *out = t.text;
    return true;
}

bool dur_arg(const Token &t, uint64_t *us, std::string *msg) {
    if (!parse_duration(t.text, us)) {
        *msg = "invalid duration '" + t.text + "' (e.g. 500ms, 1.5s, 2m)";
        return false;
    }
    return true;
}

bool button_arg(const Token &t, int32_t *out, std::string *msg) {
    const int b = button_from_name(t.text);
    if (b < 0) {
        if (t.text == "lt" || t.text == "rt")
            *msg = "'" + t.text + "' is a trigger: use 'trigger " + t.text + " VALUE DUR'";
        else
            *msg = "unknown button '" + t.text + "'";
        return false;
    }
    *out = b;
    return true;
}

bool p_profile(const Args &a, Command *c, std::string *msg) {
    return want(a, 1, 1, "profile NAME", msg) && name_arg(a[0], "profile", &c->name, msg);
}

bool p_device(const Args &a, Command *c, std::string *msg) {
    if (!want(a, 1, 1, "device FAMILY", msg))
        return false;
    c->ival = family_from_name(a[0].text);
    if (c->ival < 0) {
        *msg = "unknown device family '" + a[0].text +
               "' (generic xbox playstation nintendo steamdeck steam_controller)";
        return false;
    }
    c->name = a[0].text;
    return true;
}

bool p_timeout(const Args &a, Command *c, std::string *msg) {
    return want(a, 1, 1, "timeout DUR", msg) && dur_arg(a[0], &c->dur_us, msg);
}

bool p_preset(const Args &a, Command *c, std::string *msg) {
    return want(a, 1, 1, "preset NAME", msg) && name_arg(a[0], "preset", &c->name, msg);
}

bool preds(const Args &a, size_t n, Command *c, std::string *msg) {
    for (size_t i = 0; i < n; ++i) {
        Predicate p;
        if (!parse_predicate(a[i].text, &p, msg))
            return false;
        c->preds.push_back(p);
    }
    return true;
}

bool p_wait_until(const Args &a, Command *c, std::string *msg) {
    if (!want(a, 1, 64, "wait_until PRED... [DUR]", msg))
        return false;
    size_t n = a.size();
    uint64_t us = 0;
    if (n > 1 && !a[n - 1].quoted && a[n - 1].text.find_first_of("!<>=") == std::string::npos) {
        if (!dur_arg(a[n - 1], &us, msg))
            return false;
        c->dur_us = us;
        c->has_dur = true;
        --n;
    }
    return preds(a, n, c, msg);
}

bool p_expect(const Args &a, Command *c, std::string *msg) {
    return want(a, 1, 64, "expect PRED...", msg) && preds(a, a.size(), c, msg);
}

bool p_wait(const Args &a, Command *c, std::string *msg) {
    if (!want(a, 1, 2, "wait DUR | wait N polls", msg))
        return false;
    if (a.size() == 2) {
        if (a[1].text != "polls" && a[1].text != "poll") {
            *msg = "usage: wait DUR | wait N polls";
            return false;
        }
        if (!parse_int(a[0].text, 1, 1000000, &c->ival)) {
            *msg = "invalid poll count '" + a[0].text + "'";
            return false;
        }
        c->polls = true;
        return true;
    }
    return dur_arg(a[0], &c->dur_us, msg);
}

bool p_press(const Args &a, Command *c, std::string *msg) {
    if (!want(a, 1, 2, "press BUTTON [COUNT]", msg))
        return false;
    int32_t btn;
    if (!button_arg(a[0], &btn, msg))
        return false;
    int32_t count = 1;
    if (a.size() == 2 && !parse_int(a[1].text, 1, kMaxPressCount, &count)) {
        *msg = "invalid press count '" + a[1].text + "' (1..100)";
        return false;
    }
    c->ival = btn;
    c->count = count;
    return true;
}

/* A trailing `nowait` (hold, stick, trigger): schedule the input and go on at once (K01: LT
   held while the right stick pans). Removes the token from the argument count. */
size_t nowait_arg(const Args &a, Command *c) {
    if (!a.empty() && a.back().text == "nowait") {
        c->nowait = true;
        return a.size() - 1;
    }
    return a.size();
}

bool p_hold(const Args &a0, Command *c, std::string *msg) {
    const Args a(a0.begin(), a0.begin() + static_cast<long>(nowait_arg(a0, c)));
    return want(a, 2, 2, "hold BUTTON DUR [nowait]", msg) && button_arg(a[0], &c->ival, msg) &&
           dur_arg(a[1], &c->dur_us, msg);
}

bool side_arg(const Token &t, const char *l, const char *r, int32_t *out, std::string *msg) {
    if (t.text == l || t.text == "left") {
        *out = 0;
        return true;
    }
    if (t.text == r || t.text == "right") {
        *out = 1;
        return true;
    }
    *msg = "expected left/right (or " + std::string(l) + "/" + r + "), got '" + t.text + "'";
    return false;
}

bool p_stick(const Args &a0, Command *c, std::string *msg) {
    const Args a(a0.begin(), a0.begin() + static_cast<long>(nowait_arg(a0, c)));
    if (!want(a, 4, 4, "stick left|right X Y DUR [nowait]", msg) ||
        !side_arg(a[0], "l", "r", &c->ival, msg))
        return false;
    if (!parse_float(a[1].text, -1.0f, 1.0f, &c->x) ||
        !parse_float(a[2].text, -1.0f, 1.0f, &c->y)) {
        *msg = "stick X and Y must be numbers in -1..1";
        return false;
    }
    return dur_arg(a[3], &c->dur_us, msg);
}

bool p_trigger(const Args &a0, Command *c, std::string *msg) {
    const Args a(a0.begin(), a0.begin() + static_cast<long>(nowait_arg(a0, c)));
    if (!want(a, 3, 3, "trigger lt|rt VALUE DUR [nowait]", msg) ||
        !side_arg(a[0], "lt", "rt", &c->ival, msg))
        return false;
    if (!parse_float(a[1].text, 0.0f, 1.0f, &c->x)) {
        *msg = "trigger VALUE must be a number in 0..1";
        return false;
    }
    return dur_arg(a[2], &c->dur_us, msg);
}

bool p_key(const Args &a, Command *c, std::string *msg) {
    if (!want(a, 1, 2, "key NAME [down|up]", msg) || !name_arg(a[0], "key name", &c->name, msg))
        return false;
    c->ival = 0;
    if (a.size() == 2) {
        if (a[1].text == "down")
            c->ival = 1;
        else if (a[1].text == "up")
            c->ival = 2;
        else {
            *msg = "usage: key NAME [down|up]";
            return false;
        }
    }
    return true;
}

bool p_host(const Args &a, Command *c, std::string *msg) {
    return want(a, 1, 1, "host ACTION", msg) && name_arg(a[0], "host action", &c->name, msg);
}

bool p_dump(const Args &a, Command *c, std::string *msg) {
    if (!want(a, 0, 1, "dump [NAME]", msg))
        return false;
    return a.empty() || name_arg(a[0], "dump name", &c->name, msg);
}

bool p_snapshot(const Args &a, Command *c, std::string *msg) {
    if (!want(a, 2, 2, "snapshot ui|scene NAME", msg))
        return false;
    if (a[0].text == "ui")
        c->op = Op::SnapshotUi;
    else if (a[0].text == "scene")
        c->op = Op::SnapshotScene;
    else {
        *msg = "usage: snapshot ui|scene NAME";
        return false;
    }
    return name_arg(a[1], "snapshot name", &c->name, msg);
}

bool p_step(const Args &a, Command *c, std::string *msg) {
    if (!want(a, 0, 1, "step [N]", msg))
        return false;
    c->ival = 0; /* runner default */
    if (a.size() == 1 && !parse_int(a[0].text, 1, 100000, &c->ival)) {
        *msg = "invalid step count '" + a[0].text + "'";
        return false;
    }
    return true;
}

bool p_walk_graph(const Args &a, Command *c, std::string *msg) {
    if (!want(a, 0, 6,
              "walk_graph [report=FILE] [frames=on|off] [activate=none|safe] [safe=NODE,...] "
              "[screen=ID] [lists=node|run]",
              msg))
        return false;
    bool seen[6] = {false, false, false, false, false, false};
    static const char *const kKeys[] = {"report", "frames", "activate", "safe", "screen", "lists"};
    for (const Token &t : a) {
        const size_t eq = t.text.find('=');
        const std::string key = eq == std::string::npos ? t.text : t.text.substr(0, eq);
        const std::string val = eq == std::string::npos ? std::string() : t.text.substr(eq + 1);
        int k = -1;
        for (int i = 0; i < 6; ++i)
            if (key == kKeys[i])
                k = i;
        if (k < 0 || eq == std::string::npos) {
            *msg = "walk_graph: expected OPTION=VALUE with OPTION report, frames, activate, safe, "
                   "screen or lists, got '" +
                   t.text + "'";
            return false;
        }
        if (seen[k]) {
            *msg = "walk_graph: " + key + "= given twice";
            return false;
        }
        seen[k] = true;
        Token v{val, t.quoted};
        switch (k) {
        case 0:
            if (!name_arg(v, "walk report file", &c->walk.report, msg))
                return false;
            break;
        case 1:
            if (val == "on")
                c->walk.frames = true;
            else if (val == "off")
                c->walk.frames = false;
            else {
                *msg = "walk_graph: frames=on|off, got '" + val + "'";
                return false;
            }
            break;
        case 2:
            if (val == "safe")
                c->walk.activate_safe = true;
            else if (val == "none")
                c->walk.activate_safe = false;
            else {
                *msg = "walk_graph: activate=none|safe, got '" + val + "'";
                return false;
            }
            break;
        case 3: {
            size_t pos = 0;
            while (pos <= val.size()) {
                size_t comma = val.find(',', pos);
                if (comma == std::string::npos)
                    comma = val.size();
                std::string id;
                if (!name_arg(Token{val.substr(pos, comma - pos), false}, "node id in safe=", &id,
                              msg))
                    return false;
                c->walk.safe.push_back(id);
                pos = comma + 1;
            }
            break;
        }
        case 4:
            if (!name_arg(v, "screen id", &c->walk.screen, msg))
                return false;
            break;
        default:
            if (val == "run")
                c->walk.list_runs = true;
            else if (val == "node")
                c->walk.list_runs = false;
            else {
                *msg = "walk_graph: lists=node|run, got '" + val + "'";
                return false;
            }
            break;
        }
    }
    if (c->walk.activate_safe && c->walk.safe.empty()) {
        *msg = "walk_graph: activate=safe needs the whitelist safe=NODE[,NODE...]";
        return false;
    }
    if (!c->walk.activate_safe && !c->walk.safe.empty()) {
        *msg = "walk_graph: safe= is only used with activate=safe";
        return false;
    }
    return true;
}

/* TILE: a tile number or @DX,DY (see script.h). */
bool tile_arg(const Token &t, Command *c, std::string *msg) {
    if (!t.text.empty() && t.text[0] == '@') {
        const size_t comma = t.text.find(',');
        if (comma != std::string::npos &&
            parse_int(t.text.substr(1, comma - 1), -100000, 100000, &c->tile_dx) &&
            parse_int(t.text.substr(comma + 1), -100000, 100000, &c->tile_dy)) {
            c->tile_rel = true;
            return true;
        }
    } else if (parse_int(t.text, 0, 1000000, &c->ival)) {
        return true;
    }
    *msg = "expected a tile number or @DX,DY, got '" + t.text + "'";
    return false;
}

bool p_move_to(const Args &a, Command *c, std::string *msg) {
    if (!want(a, 1, 2, "move_to TILE [walk|run]", msg) || !tile_arg(a[0], c, msg))
        return false;
    if (a.size() == 2) {
        if (a[1].text == "run")
            c->run = true;
        else if (a[1].text != "walk") {
            *msg = "usage: move_to TILE [walk|run]";
            return false;
        }
    }
    return true;
}

bool p_stop_move(const Args &a, Command *, std::string *msg) {
    return want(a, 0, 0, "stop_move", msg);
}

bool p_query_path(const Args &a, Command *c, std::string *msg) {
    return want(a, 1, 1, "query_path TILE", msg) && tile_arg(a[0], c, msg);
}

bool p_query_tile(const Args &a, Command *c, std::string *msg) {
    return want(a, 1, 1, "query_tile TILE", msg) && tile_arg(a[0], c, msg);
}

} // namespace

bool parse_tile_spec(const std::string &s, TileSpec *out) {
    TileSpec t;
    if (!s.empty() && s[0] == '@') {
        const size_t comma = s.find(',');
        if (comma == std::string::npos ||
            !parse_int(s.substr(1, comma - 1), -100000, 100000, &t.dx) ||
            !parse_int(s.substr(comma + 1), -100000, 100000, &t.dy))
            return false;
        t.kind = TileSpec::Player;
    } else {
        t.kind = TileSpec::Tile;
        if (!parse_int(s, 0, INT32_MAX, &t.tile))
            return false;
    }
    *out = t;
    return true;
}

namespace {

bool p_hex_probe(const Args &a, Command *c, std::string *msg) {
    if (!want(a, 1, 3, "hex_probe [cursor=TILE] [outline=TILE] [click=TILE] | hex_probe off", msg))
        return false;
    if (a.size() == 1 && a[0].text == "off") {
        c->probe_off = true;
        return true;
    }
    for (const Token &t : a) {
        const size_t eq = t.text.find('=');
        const std::string key = eq == std::string::npos ? t.text : t.text.substr(0, eq);
        const std::string val = eq == std::string::npos ? std::string() : t.text.substr(eq + 1);
        std::string *slot = key == "cursor"    ? &c->probe_cursor
                            : key == "outline" ? &c->probe_outline
                            : key == "click"   ? &c->probe_click
                                               : nullptr;
        TileSpec spec;
        if (!slot || eq == std::string::npos) {
            *msg =
                "hex_probe: expected cursor=TILE, outline=TILE or click=TILE, got '" + t.text + "'";
            return false;
        }
        if (!slot->empty()) {
            *msg = "hex_probe: " + key + "= given twice";
            return false;
        }
        if (!parse_tile_spec(val, &spec)) {
            *msg = "hex_probe: TILE is a tile number or @DX,DY, got '" + val + "'";
            return false;
        }
        *slot = val;
    }
    return true;
}

bool p_pin(const Args &a, Command *c, std::string *msg) {
    if (!want(a, 1, 1, "pin NAME", msg))
        return false;
    c->name = a[0].text;
    if (c->name.empty()) {
        *msg = "pin: empty name";
        return false;
    }
    return true;
}

bool p_open_screen(const Args &a, Command *c, std::string *msg) {
    return want(a, 1, 1, "open_screen PAGE", msg) && name_arg(a[0], "page", &c->name, msg);
}

bool p_focus(const Args &a, Command *c, std::string *msg) {
    return want(a, 1, 1, "focus NODE", msg) && name_arg(a[0], "node", &c->name, msg);
}

/* graph off|on SCREEN: ival 0 off, 1 on */
bool p_graph(const Args &a, Command *c, std::string *msg) {
    if (!want(a, 2, 2, "graph off|on SCREEN", msg))
        return false;
    if (a[0].text == "off")
        c->ival = 0;
    else if (a[0].text == "on")
        c->ival = 1;
    else {
        *msg = "graph: expected off or on, got '" + a[0].text + "'";
        return false;
    }
    return name_arg(a[1], "screen id", &c->name, msg);
}

bool p_report(const Args &a, Command *c, std::string *msg) {
    if (!want(a, 0, 1, "report [NAME]", msg))
        return false;
    return a.empty() || name_arg(a[0], "report name", &c->name, msg);
}

bool p_exit(const Args &a, Command *, std::string *msg) {
    return want(a, 0, 0, "exit", msg);
}

/* KEY=VALUE options; `keys` the allowed keys. false with *msg on an unknown or repeated key. */
bool options(const Args &a, size_t from, const char *cmd, const std::vector<std::string> &keys,
             std::vector<std::pair<std::string, Token>> *out, std::string *msg) {
    for (size_t i = from; i < a.size(); ++i) {
        const Token &t = a[i];
        const size_t eq = t.text.find('=');
        const std::string key = eq == std::string::npos ? t.text : t.text.substr(0, eq);
        if (eq == std::string::npos || std::find(keys.begin(), keys.end(), key) == keys.end()) {
            *msg = std::string(cmd) + ": unexpected '" + t.text + "'";
            return false;
        }
        for (const auto &o : *out)
            if (o.first == key) {
                *msg = std::string(cmd) + ": " + key + "= given twice";
                return false;
            }
        out->push_back({key, Token{t.text.substr(eq + 1), t.quoted}});
    }
    return true;
}

bool p_walk_route(const Args &a, Command *c, std::string *msg) {
    if (!want(a, 1, 3, "walk_route ROUTE [report=NAME] [trace_csv=on|off]", msg))
        return false;
    if (a[0].text.empty() || a[0].text.find('=') != std::string::npos) {
        *msg = "walk_route: the first argument is the route file";
        return false;
    }
    c->path = a[0].text;
    std::vector<std::pair<std::string, Token>> opts;
    if (!options(a, 1, "walk_route", {"report", "trace_csv"}, &opts, msg))
        return false;
    for (const auto &o : opts) {
        if (o.first == "report") {
            if (!name_arg(o.second, "report name", &c->name, msg))
                return false;
        } else if (o.second.text == "on" || o.second.text == "off") {
            c->trace_csv = o.second.text == "on";
        } else {
            *msg = "walk_route: trace_csv: expected on or off, got '" + o.second.text + "'";
            return false;
        }
    }
    return true;
}

/* trace start NAME (ival 1) | trace stop (ival 0) */
bool p_trace(const Args &a, Command *c, std::string *msg) {
    if (!want(a, 1, 2, "trace start NAME | trace stop", msg))
        return false;
    if (a[0].text == "start" && a.size() == 2) {
        c->ival = 1;
        return name_arg(a[1], "trace name", &c->name, msg);
    }
    if (a[0].text == "stop" && a.size() == 1) {
        c->ival = 0;
        return true;
    }
    *msg = "expected trace start NAME or trace stop";
    return false;
}

bool p_choose_audit(const Args &a, Command *c, std::string *msg) {
    if (!want(a, 0, 2, "choose_audit [report=NAME] [still=DUR]", msg))
        return false;
    std::vector<std::pair<std::string, Token>> opts;
    if (!options(a, 0, "choose_audit", {"report", "still"}, &opts, msg))
        return false;
    for (const auto &o : opts) {
        if (o.first == "report") {
            if (!name_arg(o.second, "report name", &c->name, msg))
                return false;
        } else if (!dur_arg(o.second, &c->dur_us, msg)) {
            return false;
        }
    }
    return true;
}

bool bool_arg(const Token &t, const char *what, bool *out, std::string *msg) {
    if (t.text == "on" || t.text == "off") {
        *out = t.text == "on";
        return true;
    }
    *msg = std::string(what) + ": expected on or off, got '" + t.text + "'";
    return false;
}

bool p_drill(const Args &a, Command *c, std::string *msg) {
    static const char *const kUsage =
        "drill choose SCENE [trials=N] [values=SET[,SET]...] [block=K] [seed=N] [walking=on] "
        "[human=on] [bot=on] [report=NAME]";
    if (a.empty() || a[0].text != "choose") {
        *msg = std::string("usage: ") + kUsage + " (only the choose drill exists)";
        return false;
    }
    if (a.size() < 2 || a[1].text.find('=') != std::string::npos) {
        *msg = std::string("usage: ") + kUsage;
        return false;
    }
    static const char *const kScenes[] = {"sparse", "row", "crowd", "stacked", "fight"};
    bool known = false;
    for (const char *s : kScenes)
        known = known || a[1].text == s;
    if (!known) {
        *msg = "drill choose: unknown scene '" + a[1].text +
               "' (sparse, row, crowd, stacked or fight)";
        return false;
    }
    DrillArgs &d = c->drill;
    d.scene = a[1].text;
    std::vector<std::pair<std::string, Token>> opts;
    if (!options(a, 2, "drill choose",
                 {"trials", "values", "block", "seed", "walking", "human", "bot", "report"}, &opts,
                 msg))
        return false;
    for (const auto &o : opts) {
        int v = 0;
        if (o.first == "trials" || o.first == "block") {
            if (!parse_int(o.second.text, 1, 1000, &v)) {
                *msg = "drill choose: " + o.first + " is a number from 1 to 1000";
                return false;
            }
            (o.first == "trials" ? d.trials : d.block) = v;
        } else if (o.first == "seed") {
            if (!parse_int(o.second.text, 1, INT32_MAX, &v)) {
                *msg = "drill choose: seed is a positive number";
                return false;
            }
            d.seed = uint64_t(v);
        } else if (o.first == "walking") {
            if (!bool_arg(o.second, "walking", &d.walking, msg))
                return false;
        } else if (o.first == "human") {
            if (!bool_arg(o.second, "human", &d.human, msg))
                return false;
        } else if (o.first == "bot") {
            if (!bool_arg(o.second, "bot", &d.bot, msg))
                return false;
        } else if (o.first == "report") {
            if (!name_arg(o.second, "report name", &d.report, msg))
                return false;
        } else { /* values */
            std::string cur;
            for (char ch : o.second.text + ",") {
                if (ch != ',') {
                    cur += ch;
                    continue;
                }
                if (cur.empty()) {
                    *msg = "drill choose: an empty value set in values=";
                    return false;
                }
                d.sets.push_back(cur);
                cur.clear();
            }
        }
    }
    if (d.block > d.trials) {
        *msg = "drill choose: block is larger than trials";
        return false;
    }
    return true;
}

bool p_frame_check(const Args &a, Command *c, std::string *msg) {
    static const char *const kUsage =
        "frame_check NAME [margin=N] [margins=black|skip] [exclude=on|off]";
    if (a.empty() || a.size() > 4 || a[0].text.find('=') != std::string::npos) {
        *msg = std::string("usage: ") + kUsage;
        return false;
    }
    if (!name_arg(a[0], "frame_check name", &c->name, msg))
        return false;
    std::vector<std::pair<std::string, Token>> opts;
    if (!options(a, 1, "frame_check", {"margin", "margins", "exclude"}, &opts, msg))
        return false;
    FrameCheckArgs &f = c->frame;
    for (const auto &o : opts) {
        if (o.first == "margin") {
            int32_t v = 0;
            if (!parse_int(o.second.text, 0, 64, &v)) {
                *msg = "frame_check: margin is a number of px from 0 to 64";
                return false;
            }
            f.margin = v;
        } else if (o.first == "margins") {
            if (o.second.text != "black" && o.second.text != "skip") {
                *msg = "frame_check: margins: expected black or skip, got '" + o.second.text + "'";
                return false;
            }
            f.margins_black = o.second.text == "black";
        } else if (!bool_arg(o.second, "frame_check: exclude", &f.exclude, msg)) {
            return false;
        }
    }
    return true;
}

struct CommandDef {
    const char *word;
    Op op;
    ParseFn parse;
};

bool p_hold_with(const Args &a, Command *c, std::string *msg) {
    static const char *const kUsage =
        "hold_with BUTTON PART [then PART]... (PART: stick left|right X Y DUR | press BUTTON [N] "
        "| hold BUTTON DUR | wait DUR)";
    if (a.size() < 2) {
        *msg = std::string("usage: ") + kUsage;
        return false;
    }
    if (!button_arg(a[0], &c->ival, msg))
        return false;
    uint64_t t = kHoldWithLeadUs;
    size_t i = 1;
    while (i <= a.size()) {
        size_t j = i;
        while (j < a.size() && a[j].text != "then")
            ++j;
        if (j == i) {
            *msg = std::string("empty part; usage: ") + kUsage;
            return false;
        }
        const std::string word = a[i].text;
        const Args rest(a.begin() + long(i) + 1, a.begin() + long(j));
        Command part;
        part.line = c->line;
        bool ok;
        if (word == "stick") {
            part.op = Op::Stick;
            ok = p_stick(rest, &part, msg);
            t += part.dur_us;
        } else if (word == "press") {
            part.op = Op::Press;
            ok = p_press(rest, &part, msg);
            t += uint64_t(part.count) * 2 * kHoldWithTapUs;
        } else if (word == "hold") {
            part.op = Op::Hold;
            ok = p_hold(rest, &part, msg);
            t += part.dur_us;
        } else if (word == "wait") {
            part.op = Op::Wait;
            ok = want(rest, 1, 1, "wait DUR", msg) && dur_arg(rest[0], &part.dur_us, msg);
            t += part.dur_us;
        } else {
            *msg = "hold_with: unknown part '" + word + "' (stick, press, hold, wait)";
            return false;
        }
        if (!ok) {
            *msg = "hold_with " + word + ": " + *msg;
            return false;
        }
        c->with.push_back(part);
        i = j + 1;
    }
    c->dur_us = t;
    return true;
}

const CommandDef kCommands[] = {
    {"profile", Op::Profile, p_profile},
    {"device", Op::Device, p_device},
    {"timeout", Op::Timeout, p_timeout},
    {"preset", Op::Preset, p_preset},
    {"wait_until", Op::WaitUntil, p_wait_until},
    {"wait", Op::Wait, p_wait},
    {"expect", Op::Expect, p_expect},
    {"press", Op::Press, p_press},
    {"hold", Op::Hold, p_hold},
    {"stick", Op::Stick, p_stick},
    {"trigger", Op::Trigger, p_trigger},
    {"key", Op::Key, p_key},
    {"host", Op::Host, p_host},
    {"dump", Op::Dump, p_dump},
    {"snapshot", Op::SnapshotUi, p_snapshot},
    {"step", Op::Step, p_step},
    {"walk_graph", Op::WalkGraph, p_walk_graph},
    {"move_to", Op::MoveTo, p_move_to},
    {"stop_move", Op::StopMove, p_stop_move},
    {"query_path", Op::QueryPath, p_query_path},
    {"query_tile", Op::QueryTile, p_query_tile},
    {"hex_probe", Op::HexProbe, p_hex_probe},
    {"pin", Op::Pin, p_pin},
    {"exit", Op::Exit, p_exit},
    {"open_screen", Op::OpenScreen, p_open_screen},
    {"focus", Op::Focus, p_focus},
    {"graph", Op::Graph, p_graph},
    {"report", Op::Report, p_report},
    {"hold_with", Op::HoldWith, p_hold_with},
    {"walk_route", Op::WalkRoute, p_walk_route},
    {"choose_audit", Op::ChooseAudit, p_choose_audit},
    {"drill", Op::Drill, p_drill},
    {"frame_check", Op::FrameCheck, p_frame_check},
    {"trace", Op::Trace, p_trace},
};

std::string trim(const std::string &s) {
    size_t b = 0, e = s.size();
    while (b < e && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r'))
        ++b;
    while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r'))
        --e;
    return s.substr(b, e - b);
}

/* "# fgps vN" -> N, or 0 when the comment is not a version header. */
int version_header(const std::string &line) {
    std::string t = trim(line);
    if (t.compare(0, 1, "#") != 0)
        return 0;
    t = trim(t.substr(1));
    if (t.compare(0, 6, "fgps v") != 0)
        return 0;
    int32_t v = 0;
    std::string num = trim(t.substr(6));
    if (!parse_int(num, 1, 1000, &v))
        return -1;
    return v;
}

} // namespace

const char *cmp_text(Cmp c) {
    switch (c) {
    case Cmp::Eq:
        return "=";
    case Cmp::Ne:
        return "!=";
    case Cmp::Lt:
        return "<";
    case Cmp::Le:
        return "<=";
    case Cmp::Gt:
        return ">";
    case Cmp::Ge:
        return ">=";
    }
    return "?";
}

bool parse_duration(const std::string &s, uint64_t *us) {
    size_t unit = s.find_first_not_of("0123456789.");
    if (unit == 0 || unit == std::string::npos)
        return false;
    const std::string num = s.substr(0, unit), u = s.substr(unit);
    double scale;
    if (u == "ms")
        scale = 1e3;
    else if (u == "s")
        scale = 1e6;
    else if (u == "m")
        scale = 60e6;
    else
        return false;
    char *end = nullptr;
    const double v = std::strtod(num.c_str(), &end);
    if (!end || *end != '\0' || !std::isfinite(v) || v < 0)
        return false;
    const double total = v * scale;
    if (total > static_cast<double>(kMaxDurationUs))
        return false;
    *us = static_cast<uint64_t>(std::llround(total));
    return true;
}

int button_from_name(const std::string &name) {
    return lookup(kButtons, name);
}

int family_from_name(const std::string &name) {
    return lookup(kFamilies, name);
}

bool parse(const char *text, size_t len, Script *out, ParseError *err) {
    out->cmds.clear();
    *err = ParseError();
    std::string src(text ? text : "", text ? len : 0);
    size_t pos = 0;
    int line_no = 0;
    std::vector<Token> toks;
    std::string msg;
    bool seen_command = false;
    bool trace_open = false;
    int trace_line = 0;
    while (pos <= src.size()) {
        size_t nl = src.find('\n', pos);
        if (nl == std::string::npos)
            nl = src.size();
        const std::string line = src.substr(pos, nl - pos);
        pos = nl + 1;
        ++line_no;

        if (!seen_command) {
            const int v = version_header(line);
            if (v != 0 && v != 1) {
                err->line = line_no;
                err->message = "unsupported script version (this runner reads '# fgps v1')";
                return false;
            }
        }
        if (line.find('\0') != std::string::npos) {
            err->line = line_no;
            err->message = "NUL byte in script";
            return false;
        }
        if (!tokenize(line, &toks, &msg)) {
            err->line = line_no;
            err->message = msg;
            return false;
        }
        if (toks.empty())
            continue;
        seen_command = true;

        const CommandDef *def = nullptr;
        if (!toks[0].quoted)
            for (const CommandDef &d : kCommands)
                if (toks[0].text == d.word)
                    def = &d;
        if (!def) {
            err->line = line_no;
            err->message = "unknown command '" + toks[0].text + "'";
            return false;
        }
        Command c;
        c.op = def->op;
        c.line = line_no;
        std::string body = line;
        size_t hash = std::string::npos;
        { /* cut the comment for `text` (a '#' starting a token outside quotes) */
            bool in_q = false;
            for (size_t i = 0; i < body.size(); ++i) {
                if (body[i] == '"')
                    in_q = !in_q;
                else if (!in_q && body[i] == '#' &&
                         (i == 0 || body[i - 1] == ' ' || body[i - 1] == '\t')) {
                    hash = i;
                    break;
                }
            }
        }
        c.text = trim(hash == std::string::npos ? body : body.substr(0, hash));
        const Args args(toks.begin() + 1, toks.end());
        if (!def->parse(args, &c, &msg)) {
            err->line = line_no;
            err->message = std::string(def->word) + ": " + msg;
            return false;
        }
        /* one trace at a time, and no walk_route (its own trace) inside one */
        if (c.op == Op::Trace && c.ival == 1 && trace_open) {
            err->line = line_no;
            err->message =
                "trace: a trace is already open (line " + std::to_string(trace_line) + ")";
            return false;
        }
        if (c.op == Op::Trace && c.ival == 0 && !trace_open) {
            err->line = line_no;
            err->message = "trace: stop without an open trace";
            return false;
        }
        if (c.op == Op::WalkRoute && trace_open) {
            err->line = line_no;
            err->message = "walk_route: not inside trace start/stop (line " +
                           std::to_string(trace_line) + "): the route has its own trace";
            return false;
        }
        if (c.op == Op::Trace) {
            trace_open = c.ival == 1;
            trace_line = line_no;
        }
        out->cmds.push_back(c);
        if (nl == src.size())
            break;
    }
    if (trace_open) {
        err->line = trace_line;
        err->message = "trace: started and never stopped";
        return false;
    }
    return true;
}

} // namespace harness
} // namespace fgp
