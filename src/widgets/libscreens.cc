/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Library-drawn screens: Controller settings, the Tuning page and Controls help. See
   libscreens.h. */

#include "widgets/libscreens.h"

#include "config/config.h"
#include "config/embedded.h"
#include "context/context.h"
#include "focus/fallback.h"
#include "focus/runtime.h"
#include "input/bindings.h"
#include "overlay/drawlist.h"
#include "overlay/hud.h"
#include "pointer/arbiter.h"
#include "tuning/report.h"
#include "tuning/tunables.h"
#include "widgets/help.h"

#include "cJSON.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <new>

namespace fgp {
namespace libscreens {

namespace {

/* ---- page model ------------------------------------------------------------------------- */

const char kVar[] = "libscreen";
const char kPageController[] = "controller";
const char kPageTuning[] = "tuning";
const char kPageHelp[] = "help";
constexpr int32_t kCodeBase = 1000;

/* Look (not feel): a Controls help section with more rows than this is split into parts,
   "<title> (1/2)", so a part fits the panel at 640x480. The shipped data's largest table has
   about 14 rows. */
constexpr int kHelpRowsPerPart = 16;

/* Tunable groups in the order of architecture §3.15; groups not listed follow in declaration
   order. */
const char *const kGroupOrder[] = {
    "walk",   "camera", "ambient", "cycle",  "select", "focus", "dest",    "worldmap", "hold",
    "repeat", "stick",  "trigger", "radial", "wheel",  "guard", "overlay", "describe", "pointer"};

/* Colours a colour tunable steps through (overlay.* colours). */
const uint32_t kPalette[] = {0xFFB000FFu, 0xFFFFFFFFu, 0x40FF40FFu, 0x40E0FFFFu, 0xFF4040FFu,
                             0xFFFF40FFu, 0xFF40FFFFu, 0x101010FFu, 0x000000FFu};
constexpr int kPaletteCount = static_cast<int>(sizeof kPalette / sizeof kPalette[0]);

/* Look (not feel): panel colours. */
constexpr uint32_t kBg = 0x0A120AF6u;
constexpr uint32_t kBorder = 0x3C783CFFu;
constexpr uint32_t kText = 0x7CD47CFFu;
constexpr uint32_t kDim = 0x4A844AFFu;
constexpr uint32_t kAmber = 0xFFB000FFu;
constexpr uint32_t kBarBg = 0x1C301CFFu;

enum class ItemKind { Header, Value, Button, Row };
enum class ValKind { None, Tunable, PresetA, PresetB, Layout, Swap };

struct Item {
    ItemKind kind = ItemKind::Value;
    ValKind vk = ValKind::None;
    std::string node, label, verb, help;
    int code = 0;
    int section = -1;
    int slot = 0; /* values: row within the section; buttons: column */
    int tunable = -1;
    int hsec = -1, hrow = -1; /* help rows: section and row of Model::help */
};

struct Section {
    std::string id, title;
    int header = -1;
    std::vector<int> values, buttons;
};

struct Model {
    std::string page, title;
    std::vector<Item> items;
    std::vector<Section> secs;
    int max_values = 0, max_buttons = 0, button_cols = 0;
    int entry = -1;
    /* Controls help: the table, the help section of each model section, the glyph height */
    help::Table help;
    std::vector<int> part_of;
    int glyph_h = 0;
    int lead_px = 0, lead_chars = 0; /* widest row glyph (px), longest name drawn instead */
    int find(const std::string &node) const {
        for (size_t i = 0; i < items.size(); ++i)
            if (items[i].node == node)
                return static_cast<int>(i);
        return -1;
    }
};

std::string sanitize(const std::string &s) {
    return help::sanitize(s);
}

int add_item(Model &m, Item it) {
    it.code = kCodeBase + static_cast<int>(m.items.size());
    m.items.push_back(it);
    return static_cast<int>(m.items.size()) - 1;
}

int add_value(Model &m, int sec, ValKind vk, const std::string &node, const std::string &label,
              int tunable, const std::string &help) {
    Item it;
    it.kind = ItemKind::Value;
    it.vk = vk;
    it.node = node;
    it.label = label;
    it.tunable = tunable;
    it.help = help;
    it.section = sec;
    it.slot = static_cast<int>(m.secs[static_cast<size_t>(sec)].values.size());
    int i = add_item(m, it);
    m.secs[static_cast<size_t>(sec)].values.push_back(i);
    return i;
}

/* The node id is b_<section>_<verb up to the first ':'> unless `node` names one. */
void add_button(Model &m, int sec, const std::string &verb, const std::string &label,
                const std::string &help, const std::string &node = std::string()) {
    Section &s = m.secs[static_cast<size_t>(sec)];
    Item it;
    it.kind = ItemKind::Button;
    it.section = sec;
    std::string v = verb.substr(0, verb.find(':'));
    it.node = node.empty() ? "b_" + s.id + "_" + sanitize(v) : node;
    it.verb = verb;
    it.label = label;
    it.help = help;
    it.slot = static_cast<int>(s.buttons.size());
    int i = add_item(m, it);
    m.secs[static_cast<size_t>(sec)].buttons.push_back(i);
}

int add_section(Model &m, const std::string &id, const std::string &title, bool header) {
    Section s;
    s.id = id;
    s.title = title;
    m.secs.push_back(s);
    int sec = static_cast<int>(m.secs.size()) - 1;
    if (header) {
        Item it;
        it.kind = ItemKind::Header;
        it.node = "h_" + id;
        it.label = title;
        it.section = sec;
        it.help = "Left/right or LB/RB: another group";
        int i = add_item(m, it);
        m.secs[static_cast<size_t>(sec)].header = i;
    }
    return sec;
}

void build_tuning(Ctx &ctx, Model &m) {
    m.title = "TUNING";
    const int n = tunables::count(ctx);
    std::vector<std::string> groups;
    for (const char *g : kGroupOrder)
        for (int i = 0; i < n; ++i)
            if (tunables::def(ctx, i)->group == g) {
                groups.push_back(g);
                break;
            }
    for (int i = 0; i < n; ++i) {
        const std::string &g = tunables::def(ctx, i)->group;
        if (std::find(groups.begin(), groups.end(), g) == groups.end())
            groups.push_back(g);
    }

    int ps = add_section(m, "presets", "presets", true);
    add_value(m, ps, ValKind::PresetA, "c_a", "Compare A", -1,
              "Preset for slot A. A applies it now; Switch A/B alternates A and B");
    add_value(m, ps, ValKind::PresetB, "c_b", "Compare B", -1,
              "Preset for slot B. A applies it now; Switch A/B alternates A and B");
    add_button(m, ps, "ab", "Switch A/B", "Apply the other compare preset");
    add_button(m, ps, "clear", "Drop session changes",
               "Forget every unsaved change and preset: back to the file and defaults");
    add_button(m, ps, "save", "Save to file", "Write every changed value to the tuning file");
    add_button(m, ps, "back", "Close", "Leave the Tuning page (unsaved changes stay this session)");

    std::map<std::string, int> used;
    for (const std::string &g : groups) {
        int sec = add_section(m, sanitize(g), g, true);
        for (int i = 0; i < n; ++i) {
            const tunables::Def *d = tunables::def(ctx, i);
            if (d->group != g)
                continue;
            std::string node = "v_" + sanitize(d->key);
            if (used[node]++)
                node += "_" + std::to_string(used[node]);
            std::string label = d->key;
            if (label.compare(0, g.size() + 1, g + ".") == 0)
                label = label.substr(g.size() + 1);
            int it = add_value(m, sec, ValKind::Tunable, node, label, i, d->doc);
            if (m.entry < 0 && g == groups.front())
                m.entry = it;
        }
        add_button(m, sec, "reset:" + sanitize(g), "Reset group",
                   "Set every value of this group back to its default");
        add_button(m, sec, "save", "Save to file", "Write every changed value to the tuning file");
        add_button(m, sec, "report", "Write report", "Write the session report now");
        add_button(m, sec, "back", "Close", "Leave the Tuning page (unsaved changes stay)");
    }
}

void build_controller(Ctx &ctx, Model &m) {
    m.title = "CONTROLLER SETTINGS";
    int sec = add_section(m, "settings", "settings", false);
    struct Row {
        const char *key, *node, *label;
    };
    static const Row rows[] = {{"overlay.glyph_set", "v_glyph", "Glyph family"},
                               {"overlay.glyph_style", "v_glyph_style", "Glyph style"},
                               {"overlay.badges", "v_badges", "Button badges"},
                               {"overlay.large_badges", "v_large", "Large badges"},
                               {"hold.scale", "v_hold", "Hold time"},
                               {"rumble.strength", "v_rumble", "Rumble strength"}};
    for (const Row &r : rows) {
        int i = tunables::find(ctx, r.key);
        if (i >= 0)
            add_value(m, sec, ValKind::Tunable, r.node, r.label, i, tunables::def(ctx, i)->doc);
    }
    add_value(m, sec, ValKind::Layout, "c_layout", "Button layout", -1,
              "Binding preset: default, southpaw (left-handed mirror), x-wheel. Applies on Done");
    add_value(m, sec, ValKind::Swap, "c_swap", "Swap confirm/cancel", -1,
              "Positional A/B swap (UX §7 Remapping). Applies on Done");
    add_button(m, sec, "open:tuning", "Tuning...", "Every feel value, by group");
    /* explicit id: the derived one (b_settings_open) is Tuning...'s, which scripts rely on */
    add_button(m, sec, "open:help", "Controls help...", "What every button does, screen by screen",
               "b_settings_help");
    add_button(m, sec, "back", "Done", "Close and save these settings");
    m.entry = m.secs[0].values.empty() ? m.secs[0].buttons[0] : m.secs[0].values[0];
}

/* Controls help (UX §4.22): one section per help section (split into parts of
   kHelpRowsPerPart rows), each a header, its rows (info nodes) and Close. */
void build_help(Ctx &ctx, Model &m) {
    m.title = "CONTROLS HELP";
    m.help = help::build(ctx);
    int gw = 0, gh = 0;
    if (overlay::hud::glyph_size(ctx, "a", &gw, &gh))
        m.glyph_h = gh;
    const char kHeaderHelp[] = "Left/right or LB/RB: another section";
    for (size_t k = 0; k < m.help.sections.size(); ++k) {
        const help::Section &hs = m.help.sections[k];
        const int n = static_cast<int>(hs.rows.size());
        const int parts = std::max(1, (n + kHelpRowsPerPart - 1) / kHelpRowsPerPart);
        for (int p = 0; p < parts; ++p) {
            std::string id = hs.id, title = hs.title;
            if (parts > 1) {
                id += "_" + std::to_string(p + 1);
                title += " (" + std::to_string(p + 1) + "/" + std::to_string(parts) + ")";
            }
            const int sec = add_section(m, id, title, true);
            m.items[static_cast<size_t>(m.secs[static_cast<size_t>(sec)].header)].help =
                kHeaderHelp;
            m.part_of.push_back(static_cast<int>(k));
            for (int r = p * kHelpRowsPerPart; r < std::min(n, (p + 1) * kHelpRowsPerPart); ++r) {
                const help::Row &row = hs.rows[static_cast<size_t>(r)];
                int rw = 0, rh = 0;
                if (!row.glyph.empty() && overlay::hud::glyph_size(ctx, row.glyph, &rw, &rh))
                    m.lead_px = std::max(m.lead_px, rw);
                else
                    m.lead_chars = std::max(m.lead_chars, static_cast<int>(row.input_text.size()));
                Item it;
                it.kind = ItemKind::Row;
                it.node = "r_" + id + "_" + row.id;
                it.label = row.text;
                it.help = row.detail;
                it.section = sec;
                it.hsec = static_cast<int>(k);
                it.hrow = r;
                it.slot = static_cast<int>(m.secs[static_cast<size_t>(sec)].values.size());
                const int i = add_item(m, it);
                m.secs[static_cast<size_t>(sec)].values.push_back(i);
            }
            add_button(m, sec, "back", "Close", "Close Controls help");
        }
    }
    if (m.secs.empty()) { /* nothing bound anywhere: still a page that closes */
        const int sec = add_section(m, "none", "No bound inputs", true);
        m.part_of.push_back(-1);
        add_button(m, sec, "back", "Close", "Close Controls help");
    }
    m.entry = m.secs[0].header;
}

/* ---- per-context state ------------------------------------------------------------------- */

struct Cached {
    uint32_t gen = 0, bind_gen = 0, tun_gen = 0;
    std::unique_ptr<Model> model;
};

struct State {
    std::vector<std::string> stack; /* open pages, bottom first */
    std::map<std::string, Cached> models;
    std::map<std::string, int> shown; /* page -> section on display */
    int preset_a = 0, preset_b = 1;
    int ab = 0; /* 0 none, 1 A applied, 2 B applied */
    std::string status;
    uint64_t status_us = 0;
    /* Layout and swap are applied when Controller settings closes, not while it is open: a
       live A/B swap would turn the next press on the page into the other button. */
    std::string pend_layout; /* empty = unchanged */
    int pend_swap = -1;      /* -1 unchanged, else 0/1 */
    /* Controls help entry: the context it was opened for, the last play context (base context
       outside ui while no page was open), and a pending focus request on its section */
    int help_origin = -1, last_play = -1;
    int help_land = 0;    /* ticks left to retry the request, 0 = none pending */
    uint32_t src_gen = 1; /* bumped when a rebuilt page has other nodes (sources_generation) */
};

State *st_of(Ctx &ctx);

const Model *model(Ctx &ctx, const std::string &page) {
    State *st = st_of(ctx);
    if (!st)
        return nullptr;
    Cached &c = st->models[page];
    const uint32_t gen = config::generation(ctx);
    /* Controls help also follows the binding tables and the tunables (variants, hold times) */
    const bool is_help = page == kPageHelp;
    const uint32_t bgen = is_help ? bindings::generation(ctx) : 0;
    const uint32_t tgen = is_help ? tunables::generation(ctx) : 0;
    if (!c.model || c.gen != gen || c.bind_gen != bgen || c.tun_gen != tgen) {
        std::unique_ptr<Model> m(new (std::nothrow) Model());
        if (!m)
            return nullptr;
        m->page = page;
        if (page == kPageTuning)
            build_tuning(ctx, *m);
        else if (page == kPageController)
            build_controller(ctx, *m);
        else if (is_help)
            build_help(ctx, *m);
        else
            return nullptr;
        for (const Section &s : m->secs) {
            m->max_values = std::max(m->max_values, static_cast<int>(s.values.size()));
            m->max_buttons = std::max(m->max_buttons, static_cast<int>(s.buttons.size()));
        }
        for (const Item &it : m->items)
            if (it.kind == ItemKind::Button)
                m->button_cols = std::max(m->button_cols, static_cast<int>(it.label.size()) + 2);
        if (m->entry < 0 && !m->items.empty())
            m->entry = 0;
        /* other node ids than the graph compiled from the old model: recompile it */
        if (c.model) {
            bool same = c.model->items.size() == m->items.size();
            for (size_t i = 0; same && i < m->items.size(); ++i)
                same = c.model->items[i].node == m->items[i].node;
            if (!same)
                ++st->src_gen;
        }
        c.model = std::move(m);
        c.gen = gen;
        c.bind_gen = bgen;
        c.tun_gen = tgen;
    }
    return c.model.get();
}

void set_status(Ctx &ctx, const std::string &s) {
    if (State *st = st_of(ctx)) {
        st->status = s;
        st->status_us = ctx.now_us;
    }
    logf(ctx, FGP_LOG_INFO, "libscreens: %s", s.c_str());
}

/* ---- values -------------------------------------------------------------------------------- */

constexpr double kPosPerStep = 100; /* query resolution: 1/100 of a UI step */

int decimals_of(double step) {
    int d = 0;
    while (d < 6 &&
           std::fabs(step * std::pow(10.0, d) - std::round(step * std::pow(10.0, d))) > 1e-9)
        ++d;
    return d;
}

/* About 40 steps over the range, on the 1-2-5 series (UI step, not a feel value). A bound that
   names another tunable counts as that tunable's static bound, so the step does not move when the
   other value changes. */
double step_of(Ctx &ctx, const tunables::Def &d) {
    if (d.type != tunables::Type::Float && d.type != tunables::Type::Int)
        return 1;
    double lo = d.lo, hi = d.hi;
    if (!d.lo_ref.empty())
        if (const tunables::Def *r = tunables::def(ctx, tunables::find(ctx, d.lo_ref.c_str())))
            lo = r->lo;
    if (!d.hi_ref.empty())
        if (const tunables::Def *r = tunables::def(ctx, tunables::find(ctx, d.hi_ref.c_str())))
            hi = r->hi;
    double range = hi - lo;
    if (!(range > 0) || !std::isfinite(range))
        return 1;
    double raw = range / 40.0;
    double p = std::pow(10.0, std::floor(std::log10(raw)));
    double best = p;
    const double mult[] = {1, 2, 5, 10};
    for (double k : mult)
        if (std::fabs(std::log(k * p / raw)) < std::fabs(std::log(best / raw)))
            best = k * p;
    if (d.type == tunables::Type::Int)
        best = std::max(1.0, std::round(best));
    return best;
}

int palette_index(double v) {
    for (int i = 0; i < kPaletteCount; ++i)
        if (static_cast<uint32_t>(v) == kPalette[i])
            return i;
    return -1;
}

std::vector<std::string> binding_presets() {
    std::vector<std::string> out;
    static const char kDir[] = "bindings/";
    const size_t n = sizeof kDir - 1;
    for (const embedded::File *f = embedded::kFiles; f->path; ++f) {
        std::string p = f->path;
        if (p.compare(0, n, kDir) == 0 && p.size() > n + 5 &&
            p.compare(p.size() - 5, 5, ".json") == 0 && p.find('/', n) == std::string::npos)
            out.push_back(p.substr(n, p.size() - n - 5));
    }
    std::sort(out.begin(), out.end());
    auto it = std::find(out.begin(), out.end(), "default");
    if (it != out.end())
        std::rotate(out.begin(), it, it + 1); /* default first */
    return out;
}

/* The user settings document's "bindings" member (may be null). */
const cJSON *user_bindings(Ctx &ctx) {
    return cJSON_GetObjectItemCaseSensitive(config::user_settings(ctx), "bindings");
}

bool swap_on(Ctx &ctx) {
    const cJSON *rm = cJSON_GetObjectItemCaseSensitive(user_bindings(ctx), "remap");
    const cJSON *a = cJSON_GetObjectItemCaseSensitive(rm, "a");
    const cJSON *b = cJSON_GetObjectItemCaseSensitive(rm, "b");
    return cJSON_IsString(a) && cJSON_IsString(b) && !std::strcmp(a->valuestring, "b") &&
           !std::strcmp(b->valuestring, "a");
}

/* The remap a binding preset brings (a new object; empty when none). */
cJSON *preset_remap(const std::string &preset) {
    std::string path = "bindings/" + preset + ".json";
    cJSON *out = nullptr;
    if (const embedded::File *f = embedded::find(path.c_str())) {
        cJSON *root = cJSON_ParseWithLength(reinterpret_cast<const char *>(f->data), *f->len);
        const cJSON *rm = cJSON_GetObjectItemCaseSensitive(root, "remap");
        if (cJSON_IsObject(rm))
            out = cJSON_Duplicate(rm, 1);
        cJSON_Delete(root);
    }
    return out ? out : cJSON_CreateObject();
}

/* Rewrite the user settings layer with the layout and swap choice; write it with `write`. */
bool apply_settings(Ctx &ctx, const std::string &layout, bool swap, bool write) {
    const cJSON *cur = config::user_settings(ctx);
    cJSON *doc = cur ? cJSON_Duplicate(cur, 1) : cJSON_CreateObject();
    cJSON *b = cJSON_GetObjectItemCaseSensitive(doc, "bindings");
    if (!cJSON_IsObject(b)) {
        cJSON_DeleteItemFromObjectCaseSensitive(doc, "bindings");
        b = cJSON_AddObjectToObject(doc, "bindings");
    }
    cJSON_DeleteItemFromObjectCaseSensitive(b, "preset");
    if (layout != "default")
        cJSON_AddStringToObject(b, "preset", layout.c_str());
    /* A layer's remap replaces the preset's whole remap: carry the preset's pairs over. */
    cJSON_DeleteItemFromObjectCaseSensitive(b, "remap");
    if (swap) {
        cJSON *rm = preset_remap(layout);
        cJSON_DeleteItemFromObjectCaseSensitive(rm, "a");
        cJSON_DeleteItemFromObjectCaseSensitive(rm, "b");
        cJSON_AddStringToObject(rm, "a", "b");
        cJSON_AddStringToObject(rm, "b", "a");
        cJSON_AddItemToObject(b, "remap", rm);
    }
    if (!b->child)
        cJSON_DeleteItemFromObjectCaseSensitive(doc, "bindings");
    return config::set_user_settings(ctx, doc, write);
}

std::string cur_layout(Ctx &ctx) {
    State *st = st_of(ctx);
    return st && !st->pend_layout.empty() ? st->pend_layout : bindings::preset(ctx);
}

bool cur_swap(Ctx &ctx) {
    State *st = st_of(ctx);
    return st && st->pend_swap >= 0 ? st->pend_swap != 0 : swap_on(ctx);
}

struct ValueView {
    std::string text, range, detail;
    double frac = -1; /* bar position, -1 = no bar */
    bool modified = false, session = false;
    int32_t pos = 0;
};

ValueView view(Ctx &ctx, const Item &it) {
    ValueView v;
    State *st = st_of(ctx);
    switch (it.vk) {
    case ValKind::Tunable: {
        const tunables::Def *d = tunables::def(ctx, it.tunable);
        if (!d)
            return v;
        const double x = tunables::value(ctx, it.tunable);
        double lo = d->lo, hi = d->hi;
        tunables::bounds(ctx, it.tunable, &lo, &hi);
        char buf[96];
        if (d->type == tunables::Type::Float || d->type == tunables::Type::Int) {
            const double s = step_of(ctx, *d);
            const int dec = d->type == tunables::Type::Int ? 0 : decimals_of(s);
            std::snprintf(buf, sizeof buf, "%.*f %s", dec, x, d->unit.c_str());
            v.text = buf;
            std::snprintf(buf, sizeof buf, "%.*f..%.*f", dec, lo, dec, hi);
            v.range = buf;
            v.frac = hi > lo ? (x - lo) / (hi - lo) : 0;
            /* the walker's value query: monotonic in the value, finer than one step so a
               clamped step at a bound still reads as a change */
            v.pos = static_cast<int32_t>(std::lround((x - lo) / s * kPosPerStep));
            std::snprintf(buf, sizeof buf, "step %.*f", dec, s);
            v.detail = buf;
        } else {
            v.text = tunables::format(*d, x);
            if (d->type == tunables::Type::Enum) {
                v.range = std::to_string(static_cast<int>(x) + 1) + "/" +
                          std::to_string(d->values.size());
                v.pos = static_cast<int32_t>(x);
            } else if (d->type == tunables::Type::Bool) {
                v.range = "off/on";
                v.pos = x != 0;
            } else {
                int p = palette_index(x);
                v.range = p >= 0 ? std::to_string(p + 1) + "/" + std::to_string(kPaletteCount)
                                 : std::string("custom");
                v.pos = p;
            }
        }
        v.modified = x != d->def;
        v.session = tunables::source(ctx, it.tunable) == "session";
        v.detail = d->key + "  default " + tunables::format(*d, d->def) + "  " + v.detail +
                   "  from " + tunables::source(ctx, it.tunable) + "  " + d->ux;
        return v;
    }
    case ValKind::PresetA:
    case ValKind::PresetB: {
        std::vector<std::string> names = tunables::preset_names();
        int i = it.vk == ValKind::PresetA ? st->preset_a : st->preset_b;
        if (names.empty()) {
            v.text = "(no presets)";
            return v;
        }
        i = std::min(std::max(i, 0), static_cast<int>(names.size()) - 1);
        v.text = names[static_cast<size_t>(i)];
        v.range = std::to_string(i + 1) + "/" + std::to_string(names.size());
        v.pos = i;
        v.modified = (it.vk == ValKind::PresetA && st->ab == 1) ||
                     (it.vk == ValKind::PresetB && st->ab == 2);
        return v;
    }
    case ValKind::Layout: {
        std::vector<std::string> names = binding_presets();
        std::string cur = cur_layout(ctx);
        auto f = std::find(names.begin(), names.end(), cur);
        v.pos = f == names.end() ? 0 : static_cast<int32_t>(f - names.begin());
        v.text = cur;
        v.range = std::to_string(v.pos + 1) + "/" + std::to_string(names.size());
        v.modified = cur != "default";
        v.session = cur != bindings::preset(ctx);
        return v;
    }
    case ValKind::Swap:
        v.pos = cur_swap(ctx) ? 1 : 0;
        v.session = (v.pos != 0) != swap_on(ctx);
        v.text = v.pos ? "on" : "off";
        v.range = "off/on";
        v.modified = v.pos != 0;
        return v;
    case ValKind::None:
        break;
    }
    return v;
}

/* Step a value by n. true when it changed. */
bool adjust(Ctx &ctx, const Item &it, int n) {
    State *st = st_of(ctx);
    switch (it.vk) {
    case ValKind::Tunable: {
        const tunables::Def *d = tunables::def(ctx, it.tunable);
        if (!d)
            return false;
        const double x = tunables::value(ctx, it.tunable);
        double lo = d->lo, hi = d->hi;
        tunables::bounds(ctx, it.tunable, &lo, &hi);
        double nx = x;
        switch (d->type) {
        case tunables::Type::Bool:
            nx = n > 0 ? 1 : 0;
            break;
        case tunables::Type::Enum:
            nx = std::min(std::max(x + n, lo), hi);
            break;
        case tunables::Type::Color: {
            int p = palette_index(x);
            int np = p < 0 ? (n > 0 ? 0 : kPaletteCount - 1) : p + n;
            np = std::min(std::max(np, 0), kPaletteCount - 1);
            nx = kPalette[np];
            break;
        }
        default: {
            const double s = step_of(ctx, *d);
            const double k = std::pow(10.0, decimals_of(s));
            nx = std::round((x + n * s) / s) * s;
            nx = std::round(nx * k) / k;
            nx = std::min(std::max(nx, lo), hi);
        }
        }
        if (nx == x)
            return false;
        tunables::set(ctx, it.tunable, nx);
        return tunables::value(ctx, it.tunable) != x;
    }
    case ValKind::PresetA:
    case ValKind::PresetB: {
        const int count = static_cast<int>(tunables::preset_names().size());
        int &i = it.vk == ValKind::PresetA ? st->preset_a : st->preset_b;
        int ni = std::min(std::max(i + n, 0), std::max(count - 1, 0));
        if (ni == i)
            return false;
        i = ni;
        return true;
    }
    case ValKind::Layout: {
        std::vector<std::string> names = binding_presets();
        ValueView v = view(ctx, it);
        int ni = std::min(std::max(v.pos + n, 0), static_cast<int>(names.size()) - 1);
        if (ni == v.pos || names.empty())
            return false;
        st->pend_layout = names[static_cast<size_t>(ni)];
        return true;
    }
    case ValKind::Swap: {
        bool want = n > 0;
        if (want == cur_swap(ctx))
            return false;
        st->pend_swap = want ? 1 : 0;
        return true;
    }
    case ValKind::None:
        break;
    }
    return false;
}

bool apply_compare(Ctx &ctx, int which) {
    State *st = st_of(ctx);
    std::vector<std::string> names = tunables::preset_names();
    int i = which == 1 ? st->preset_a : st->preset_b;
    if (i < 0 || i >= static_cast<int>(names.size()))
        return false;
    const std::string &name = names[static_cast<size_t>(i)];
    if (tunables::apply_preset(ctx, name.c_str()) != FGP_OK) {
        set_status(ctx, "Preset " + name + " not applied: " + ctx.last_error);
        return false;
    }
    st->ab = which;
    set_status(ctx, std::string("Applied ") + (which == 1 ? "A: " : "B: ") + name);
    return true;
}

/* A on a value row. */
bool activate(Ctx &ctx, const Item &it) {
    switch (it.vk) {
    case ValKind::Tunable: {
        const tunables::Def *d = tunables::def(ctx, it.tunable);
        if (!d)
            return false;
        const double x = tunables::value(ctx, it.tunable);
        if (d->type == tunables::Type::Bool) {
            tunables::set(ctx, it.tunable, x != 0 ? 0 : 1);
            return true;
        }
        if (d->type == tunables::Type::Enum && !d->values.empty()) {
            tunables::set(ctx, it.tunable, std::fmod(x + 1, static_cast<double>(d->values.size())));
            return true;
        }
        return false;
    }
    case ValKind::PresetA:
        return apply_compare(ctx, 1);
    case ValKind::PresetB:
        return apply_compare(ctx, 2);
    case ValKind::Layout: {
        std::vector<std::string> names = binding_presets();
        if (names.empty())
            return false;
        ValueView v = view(ctx, it);
        st_of(ctx)->pend_layout = names[static_cast<size_t>(v.pos + 1) % names.size()];
        return true;
    }
    case ValKind::Swap:
        return adjust(ctx, it, cur_swap(ctx) ? -1 : 1);
    case ValKind::None:
        break;
    }
    return false;
}

/* ---- open / close -------------------------------------------------------------------------- */

void sync_var(Ctx &ctx) {
    State *st = st_of(ctx);
    context::set_var(ctx, kVar, st && !st->stack.empty() ? 1 : 0);
}

void save_controller(Ctx &ctx) {
    State *st = st_of(ctx);
    const Model *m = model(ctx, kPageController);
    if (!st || !m)
        return;
    std::vector<int> only;
    for (const Item &it : m->items)
        if (it.vk == ValKind::Tunable)
            only.push_back(it.tunable);
    std::string err;
    tunables::SaveFail why = tunables::SaveFail::None;
    /* F5: only a real change is written (owner answer 16), so a read-only install doesn't
     * toast on every Done. The settings file below already writes only on a change. */
    const bool tuning_ok = tunables::save_user_file(ctx, &only, &err, &why, /*if_changed=*/true);
    const std::string layout = cur_layout(ctx);
    const bool swap = cur_swap(ctx);
    st->pend_layout.clear();
    st->pend_swap = -1;
    bool settings_ok = true;
    if (layout != bindings::preset(ctx) || swap != swap_on(ctx))
        settings_ok = apply_settings(ctx, layout, swap, true);
    if (tuning_ok && settings_ok)
        return;
    logf(ctx, FGP_LOG_WARN, "libscreens: controller settings not saved%s%s",
         err.empty() ? "" : ": ", err.c_str());
    /* The page has closed, so its status line can't say it: toast (ux-spec §6.3). The values
     * stay applied for this session. No module means there was nothing to save. */
    const bool tuning_unparsable = why == tunables::SaveFail::Unparsable;
    const bool tuning_unwritten =
        why == tunables::SaveFail::Write || why == tunables::SaveFail::OutOfMemory;
    std::string text;
    if (!settings_ok && tuning_unwritten)
        text = std::string("can't write ") + config::kUserSettingsFile + ", " +
               config::kUserTuningFile;
    else if (!settings_ok && tuning_unparsable)
        text = std::string("can't write ") + config::kUserSettingsFile + "; " +
               config::kUserTuningFile + " has an error";
    else if (!settings_ok)
        text = std::string("can't write ") + config::kUserSettingsFile;
    else if (tuning_unwritten)
        text = std::string("can't write ") + config::kUserTuningFile;
    else if (tuning_unparsable)
        text = std::string(config::kUserTuningFile) + " has an error";
    if (!text.empty())
        overlay::hud::toast(ctx, "Settings not saved: " + text);
}

void close_top(Ctx &ctx) {
    State *st = st_of(ctx);
    if (!st || st->stack.empty())
        return;
    if (st->stack.back() == kPageController)
        save_controller(ctx);
    logf(ctx, FGP_LOG_INFO, "libscreens: close %s", st->stack.back().c_str());
    st->stack.pop_back();
    sync_var(ctx);
}

/* ---- layout and drawing --------------------------------------------------------------------- */

struct Layout {
    int s = 1, cw = 6, ch = 10, rh = 14, pad = 12;
    int vrh = 14; /* value / help row height (help rows fit a glyph) */
    fgp_rect panel{0, 0, 0, 0};
    int x0 = 0, x1 = 0;
    int y_title = 0, y_header = 0, y_also = 0, y_rows = 0, y_buttons = 0, y_desc = 0, y_status = 0;
    int c_val = 0, c_bar = 0, bar_w = 0, c_range = 0, c_text = 0;
    std::vector<fgp_rect> rect; /* per item */
};

Layout layout(const Model &m, int sw, int sh) {
    Layout L;
    if (sw <= 0)
        sw = 640;
    if (sh <= 0)
        sh = 480;
    L.s = sh >= 700 ? 2 : 1;
    L.cw = overlay::kFontCellW * L.s;
    L.ch = overlay::kFontCellH * L.s;
    L.rh = L.ch + 4 * L.s;
    L.pad = 2 * L.cw;
    const int cols = 100;
    const int w = std::min(sw - 16, cols * L.cw + 2 * L.pad);
    const bool headers = !m.secs.empty() && m.secs[0].header >= 0;
    const bool help = m.page == kPageHelp;
    const int fixed = 1 + (headers ? 1 : 0) + (help ? 1 : 0) + m.max_buttons + 2 + 1;
    const int gap = 3 * L.s;
    L.vrh = L.rh;
    if (help && m.max_values > 0) {
        /* a row fits its glyph, unless that would push the panel off the screen (large
           badges at 480 lines): then the glyphs overlap a little */
        const int room = (sh - 8 - fixed * L.rh - 5 * gap - L.pad) / m.max_values;
        L.vrh = std::max(L.rh, std::min(m.glyph_h + 2 * L.s, room));
    }
    const int h = fixed * L.rh + m.max_values * L.vrh + 5 * gap + L.pad;
    L.panel = {(sw - w) / 2, std::max(0, (sh - h) / 2), w, h};
    L.x0 = L.panel.x + L.pad;
    L.x1 = L.panel.x + L.panel.w - L.pad;
    L.y_title = L.panel.y + L.pad / 2;
    L.y_header = L.y_title + L.rh + gap;
    L.y_also = L.y_header + L.rh;
    L.y_rows = (headers ? L.y_header + L.rh : L.y_title + L.rh) + (help ? L.rh : 0) + gap;
    L.y_buttons = L.y_rows + m.max_values * L.vrh + gap;
    L.y_desc = L.y_buttons + m.max_buttons * L.rh + gap;
    L.y_status = L.y_desc + 2 * L.rh;
    const int inner = L.x1 - L.x0;
    L.c_val = L.x0 + inner * 38 / 100;
    L.c_bar = L.x0 + inner * 56 / 100;
    L.bar_w = inner * 15 / 100;
    L.c_range = L.x0 + inner * 74 / 100;
    /* help: the text column starts after the widest glyph or input name of the page */
    L.c_text = L.x0 + L.cw + std::max(m.lead_px, m.lead_chars * L.cw) + 2 * L.cw;
    L.rect.assign(m.items.size(), fgp_rect{0, 0, 0, 0});
    for (const Section &sec : m.secs) {
        if (sec.header >= 0)
            L.rect[static_cast<size_t>(sec.header)] = {L.x0, L.y_header, inner, L.rh};
        for (int i : sec.values)
            L.rect[static_cast<size_t>(i)] = {
                L.x0, L.y_rows + m.items[static_cast<size_t>(i)].slot * L.vrh, inner, L.vrh};
        for (int i : sec.buttons)
            L.rect[static_cast<size_t>(i)] = {
                L.x0, L.y_buttons + m.items[static_cast<size_t>(i)].slot * L.rh,
                m.button_cols * L.cw, L.rh};
    }
    return L;
}

/* The built-in font is ASCII: the section sign becomes "S", the middle dot "|", other UTF-8
   sequences one "?". */
std::string ascii(const std::string &in) {
    std::string s;
    for (size_t i = 0; i < in.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(in[i]);
        if (c < 0x80) {
            s += static_cast<char>(c);
            continue;
        }
        size_t len = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : 2;
        const unsigned char c2 = i + 1 < in.size() ? static_cast<unsigned char>(in[i + 1]) : 0;
        s += c == 0xC2 && c2 == 0xA7 ? "S" : c == 0xC2 && c2 == 0xB7 ? "|" : "?";
        i += len - 1;
    }
    return s;
}

std::string fit(const std::string &raw, int px, int cw) {
    const std::string s = ascii(raw);
    const size_t n = static_cast<size_t>(std::max(0, px / std::max(cw, 1)));
    if (s.size() <= n)
        return s;
    return n > 2 ? s.substr(0, n - 2) + ".." : s.substr(0, n);
}

int text_y(const Layout &L, int y) {
    return y + (L.rh - L.ch) / 2;
}

/* The page on top and its model, plus where focus is on it. */
struct Top {
    const Model *m = nullptr;
    int focused = -1; /* item index, -1 when focus is elsewhere */
};

Top top_of(Ctx &ctx) {
    Top t;
    State *st = st_of(ctx);
    if (!st || st->stack.empty())
        return t;
    t.m = model(ctx, st->stack.back());
    focus::FocusInfo fi;
    if (t.m && focus::current(ctx, &fi) && fi.screen && fi.node >= 0 &&
        fi.screen->id == "lib_" + t.m->page)
        t.focused = t.m->find(fi.screen->nodes[static_cast<size_t>(fi.node)].id);
    return t;
}

void draw(Ctx &ctx) {
    State *st = st_of(ctx);
    overlay::OverlayState *ov = overlay::state(ctx);
    Top t = top_of(ctx);
    if (!st || !ov || !t.m)
        return;
    const Model &m = *t.m;
    int &shown = st->shown[m.page];
    if (t.focused >= 0)
        shown = m.items[static_cast<size_t>(t.focused)].section;
    shown = std::min(std::max(shown, 0), static_cast<int>(m.secs.size()) - 1);
    const Section &sec = m.secs[static_cast<size_t>(shown)];
    const Layout L = layout(m, ctx.host_state.screen_w, ctx.host_state.screen_h);
    overlay::DrawList &dl = ov->list;
    const int sp = FGP_SPACE_LOGICAL;

    dl.rect_fill(sp, L.panel, kBg);
    dl.rect_outline(sp, L.panel, kBorder, L.s);
    dl.text(sp, L.x0, text_y(L, L.y_title), m.title.c_str(), kAmber, L.s);
    if (m.page == kPageTuning) {
        std::string right = std::string("preset: ") +
                            (*tunables::active_preset(ctx) ? tunables::active_preset(ctx) : "-");
        if (st->ab)
            right += st->ab == 1 ? "  (A)" : "  (B)";
        int w = static_cast<int>(right.size()) * L.cw;
        dl.text(sp, L.x1 - w, text_y(L, L.y_title), right.c_str(), kText, L.s);
    }
    const bool help = m.page == kPageHelp;
    if (help) {
        const std::string right = std::string("preset: ") + bindings::preset(ctx);
        const int w = static_cast<int>(right.size()) * L.cw;
        dl.text(sp, L.x1 - w, text_y(L, L.y_title), right.c_str(), kText, L.s);
    }
    if (sec.header >= 0) {
        char buf[160];
        if (help) {
            std::snprintf(buf, sizeof buf, "<  %s  >", ascii(sec.title).c_str());
            dl.text(sp, L.x0 + L.cw, text_y(L, L.y_header),
                    fit(buf, L.c_range - L.x0 - 2 * L.cw, L.cw).c_str(), kAmber, L.s);
        } else {
            std::snprintf(buf, sizeof buf, "<  %s  >", sec.title.c_str());
            dl.text(sp, L.x0 + L.cw, text_y(L, L.y_header), buf, kAmber, L.s);
        }
        std::snprintf(buf, sizeof buf, "%s %d / %d", help ? "section" : "group", shown + 1,
                      static_cast<int>(m.secs.size()));
        dl.text(sp, help ? L.c_range : L.c_val, text_y(L, L.y_header), buf, kDim, L.s);
    }
    if (help) {
        const int k = m.part_of[static_cast<size_t>(shown)];
        if (k >= 0)
            dl.text(
                sp, L.x0 + L.cw, text_y(L, L.y_also),
                fit(m.help.sections[static_cast<size_t>(k)].also, L.x1 - L.x0 - L.cw, L.cw).c_str(),
                kDim, L.s);
    }
    for (int i : sec.values) {
        if (help) {
            const Item &it = m.items[static_cast<size_t>(i)];
            const fgp_rect &r = L.rect[static_cast<size_t>(i)];
            const help::Row &row =
                m.help.sections[static_cast<size_t>(it.hsec)].rows[static_cast<size_t>(it.hrow)];
            const int ty = r.y + (r.h - L.ch) / 2;
            int gw = 0, gh = 0;
            int drawn = 0;
            if (!row.glyph.empty() && overlay::hud::glyph_size(ctx, row.glyph, &gw, &gh))
                drawn = overlay::hud::draw_glyph(ctx, row.glyph, r.x + L.cw, r.y + (r.h - gh) / 2,
                                                 i == t.focused);
            if (!drawn)
                dl.text(sp, r.x + L.cw, ty,
                        fit(row.input_text, L.c_text - r.x - 2 * L.cw, L.cw).c_str(), kText, L.s);
            std::string text = row.text;
            if (row.dim)
                text += " " + m.help.dim_word;
            dl.text(sp, L.c_text, ty, fit(text, L.x1 - L.c_text, L.cw).c_str(),
                    row.dim ? kDim : kText, L.s);
            continue;
        }
        const Item &it = m.items[static_cast<size_t>(i)];
        const fgp_rect &r = L.rect[static_cast<size_t>(i)];
        ValueView v = view(ctx, it);
        const int ty = text_y(L, r.y);
        if (v.modified)
            dl.text(sp, r.x, ty, "*", v.session ? kAmber : kText, L.s);
        dl.text(sp, r.x + L.cw, ty, fit(it.label, L.c_val - r.x - 2 * L.cw, L.cw).c_str(),
                v.modified ? kText : kDim, L.s);
        dl.text(sp, L.c_val, ty, fit(v.text, L.c_bar - L.c_val - L.cw, L.cw).c_str(),
                v.session ? kAmber : kText, L.s);
        if (v.frac >= 0) {
            fgp_rect bar = {L.c_bar, r.y + L.rh / 3, L.bar_w, std::max(2, L.rh / 3)};
            dl.rect_fill(sp, bar, kBarBg);
            fgp_rect fill = bar;
            fill.w =
                static_cast<int32_t>(std::lround(bar.w * std::min(std::max(v.frac, 0.0), 1.0)));
            if (fill.w > 0)
                dl.rect_fill(sp, fill, kText);
        }
        dl.text(sp, L.c_range, ty, fit(v.range, L.x1 - L.c_range, L.cw).c_str(), kDim, L.s);
    }
    for (int i : sec.buttons) {
        const Item &it = m.items[static_cast<size_t>(i)];
        const fgp_rect &r = L.rect[static_cast<size_t>(i)];
        fgp_rect box = {r.x, r.y + L.s, r.w, r.h - 2 * L.s};
        dl.rect_outline(sp, box, kBorder, L.s);
        dl.text(sp, r.x + L.cw, text_y(L, r.y), it.label.c_str(), kText, L.s);
    }
    if (t.focused >= 0) {
        const Item &it = m.items[static_cast<size_t>(t.focused)];
        std::string l1 = it.help, l2;
        if (it.kind == ItemKind::Row) {
            const help::Row &row =
                m.help.sections[static_cast<size_t>(it.hsec)].rows[static_cast<size_t>(it.hrow)];
            l1 = row.input_text + ": " + row.text;
            l2 = row.detail;
        } else if (it.kind == ItemKind::Value) {
            ValueView v = view(ctx, it);
            l2 = v.detail;
        }
        dl.text(sp, L.x0, text_y(L, L.y_desc), fit(l1, L.x1 - L.x0, L.cw).c_str(), kText, L.s);
        dl.text(sp, L.x0, text_y(L, L.y_desc + L.rh), fit(l2, L.x1 - L.x0, L.cw).c_str(), kDim,
                L.s);
    }
    const double show_ms = tunables::get(ctx, "overlay.toast_ms", 0) * 2;
    if (!st->status.empty() && static_cast<double>(ctx.now_us - st->status_us) < show_ms * 1000.0)
        dl.text(sp, L.x0, text_y(L, L.y_status), fit(st->status, L.x1 - L.x0, L.cw).c_str(), kAmber,
                L.s);
    /* The focus module drew its frame before the panel covered it: draw it again on top. */
    if (t.focused >= 0 && pointer::input_mode(ctx) == pointer::InputMode::Pad)
        ov->frame.emit(dl, L.rect[static_cast<size_t>(t.focused)], ctx.now_us);
}

/* ---- graph documents --------------------------------------------------------------------- */

cJSON *edges(const char *up, const char *down, const char *left, const char *right) {
    cJSON *e = cJSON_CreateObject();
    cJSON_AddStringToObject(e, "up", up);
    cJSON_AddStringToObject(e, "down", down);
    cJSON_AddStringToObject(e, "left", left);
    cJSON_AddStringToObject(e, "right", right);
    return e;
}

cJSON *graph(const Model &m) {
    cJSON *doc = cJSON_CreateObject();
    cJSON_AddStringToObject(doc, "$comment",
                            "Generated by widgets/libscreens.cc (library-drawn screen, task T01)");
    cJSON_AddStringToObject(doc, "screen", ("lib_" + m.page).c_str());
    cJSON_AddStringToObject(doc, "context", "libscreen");
    cJSON *match = cJSON_AddObjectToObject(doc, "match");
    cJSON_AddStringToObject(match, "window_tag", ("fgp." + m.page).c_str());
    const std::string entry = m.items[static_cast<size_t>(m.entry)].node;
    cJSON *en = cJSON_AddObjectToObject(doc, "entry");
    cJSON_AddStringToObject(en, "memory", entry.c_str());
    cJSON *fc = cJSON_AddArrayToObject(doc, "fallback_chain");
    cJSON_AddItemToArray(fc, cJSON_CreateString(entry.c_str()));
    cJSON *nodes = cJSON_AddObjectToObject(doc, "nodes");
    const int nsec = static_cast<int>(m.secs.size());
    auto node_of = [&](int i) { return m.items[static_cast<size_t>(i)].node.c_str(); };
    for (int si = 0; si < nsec; ++si) {
        const Section &s = m.secs[static_cast<size_t>(si)];
        /* the vertical ring: header, values, the button row */
        std::vector<int> ring;
        if (s.header >= 0)
            ring.push_back(s.header);
        ring.insert(ring.end(), s.values.begin(), s.values.end());
        ring.insert(ring.end(), s.buttons.begin(), s.buttons.end());
        const int rn = static_cast<int>(ring.size());
        auto above = [&](int k) { return node_of(ring[static_cast<size_t>((k + rn - 1) % rn)]); };
        auto below = [&](int k) { return node_of(ring[static_cast<size_t>((k + 1) % rn)]); };
        auto ring_pos = [&](int item) {
            for (int k = 0; k < rn; ++k)
                if (ring[static_cast<size_t>(k)] == item)
                    return k;
            return -1;
        };
        if (s.header >= 0) {
            const Item &it = m.items[static_cast<size_t>(s.header)];
            const Section &prev = m.secs[static_cast<size_t>((si + nsec - 1) % nsec)];
            const Section &next = m.secs[static_cast<size_t>((si + 1) % nsec)];
            cJSON *n = cJSON_AddObjectToObject(nodes, it.node.c_str());
            cJSON_AddStringToObject(n, "type", "info");
            cJSON_AddStringToObject(n, "label", it.label.c_str());
            cJSON *bind = cJSON_AddObjectToObject(n, "bind");
            cJSON_AddNumberToObject(cJSON_AddObjectToObject(bind, "element"), "code_up", it.code);
            const int k = ring_pos(s.header);
            cJSON_AddItemToObject(n, "edges",
                                  edges(above(k), below(k),
                                        nsec > 1 ? node_of(prev.header) : "edge",
                                        nsec > 1 ? node_of(next.header) : "edge"));
            cJSON *g = cJSON_AddObjectToObject(n, "glyph");
            cJSON_AddStringToObject(g, "anchor", "ends");
            cJSON_AddStringToObject(g, "focus", "nav.right");
        }
        for (int i : s.values) {
            const Item &it = m.items[static_cast<size_t>(i)];
            if (it.kind == ItemKind::Row) {
                /* a help row: nothing to do on it; left/right change section as on the header */
                const Section &prev = m.secs[static_cast<size_t>((si + nsec - 1) % nsec)];
                const Section &next = m.secs[static_cast<size_t>((si + 1) % nsec)];
                cJSON *n = cJSON_AddObjectToObject(nodes, it.node.c_str());
                cJSON_AddStringToObject(n, "type", "info");
                cJSON_AddStringToObject(n, "label", it.label.c_str());
                cJSON *bind = cJSON_AddObjectToObject(n, "bind");
                cJSON_AddNumberToObject(cJSON_AddObjectToObject(bind, "element"), "code_up",
                                        it.code);
                const int k = ring_pos(i);
                cJSON_AddItemToObject(n, "edges",
                                      edges(above(k), below(k),
                                            nsec > 1 ? node_of(prev.header) : "edge",
                                            nsec > 1 ? node_of(next.header) : "edge"));
                cJSON *g = cJSON_AddObjectToObject(n, "glyph");
                cJSON_AddStringToObject(g, "anchor", "none");
                cJSON_AddStringToObject(g, "reason",
                                        "a help row only shows a binding: it draws that "
                                        "input's glyph itself and does nothing on A");
                continue;
            }
            cJSON *n = cJSON_AddObjectToObject(nodes, it.node.c_str());
            cJSON_AddStringToObject(n, "type", "adjuster");
            cJSON_AddStringToObject(n, "label", it.label.c_str());
            cJSON *bind = cJSON_AddObjectToObject(n, "bind");
            cJSON_AddNumberToObject(cJSON_AddObjectToObject(bind, "element"), "code_up", it.code);
            const int k = ring_pos(i);
            cJSON *e = edges(above(k), below(k), "adjust:-1", "adjust:+1");
            cJSON_AddStringToObject(e, "page_up", "adjust:-10");
            cJSON_AddStringToObject(e, "page_down", "adjust:+10");
            cJSON_AddItemToObject(n, "edges", e);
            cJSON_AddStringToObject(n, "inc", ("lib:adj:" + it.node + ":+1").c_str());
            cJSON_AddStringToObject(n, "dec", ("lib:adj:" + it.node + ":-1").c_str());
            cJSON_AddStringToObject(n, "value_query", ("lib:" + it.node).c_str());
            cJSON_AddStringToObject(n, "activate", ("lib:act:" + it.node).c_str());
            cJSON_AddStringToObject(n, "secondary", ("lib:def:" + it.node).c_str());
            cJSON *g = cJSON_AddObjectToObject(n, "glyph");
            cJSON_AddStringToObject(g, "anchor", "ends");
            cJSON_AddStringToObject(g, "focus", "nav.left");
        }
        const int nb = static_cast<int>(s.buttons.size());
        for (int b = 0; b < nb; ++b) {
            const Item &it = m.items[static_cast<size_t>(s.buttons[static_cast<size_t>(b)])];
            cJSON *n = cJSON_AddObjectToObject(nodes, it.node.c_str());
            cJSON_AddStringToObject(n, "type", "button");
            cJSON_AddStringToObject(n, "label", it.label.c_str());
            cJSON *bind = cJSON_AddObjectToObject(n, "bind");
            cJSON_AddNumberToObject(cJSON_AddObjectToObject(bind, "element"), "code_up", it.code);
            const int k = ring_pos(s.buttons[static_cast<size_t>(b)]);
            cJSON_AddItemToObject(n, "edges", edges(above(k), below(k), "edge", "edge"));
            cJSON_AddStringToObject(n, "activate", ("lib:" + it.verb).c_str());
            cJSON *g = cJSON_AddObjectToObject(n, "glyph");
            cJSON_AddStringToObject(g, "anchor", "on_button");
            cJSON_AddStringToObject(g, "focus", "nav.activate");
            if (it.verb == "back") /* B is this button's own shortcut: it always wears it */
                cJSON_AddStringToObject(g, "always", "nav.back");
        }
    }
    if (nsec > 1) {
        cJSON *regions = cJSON_AddArrayToObject(doc, "regions");
        for (const Section &s : m.secs) {
            cJSON *r = cJSON_CreateObject();
            cJSON_AddStringToObject(r, "id", ("r_" + s.id).c_str());
            cJSON *ns = cJSON_AddArrayToObject(r, "nodes");
            if (s.header >= 0)
                cJSON_AddItemToArray(ns, cJSON_CreateString(node_of(s.header)));
            for (int i : s.values)
                cJSON_AddItemToArray(ns, cJSON_CreateString(node_of(i)));
            for (int i : s.buttons)
                cJSON_AddItemToArray(ns, cJSON_CreateString(node_of(i)));
            const int land = !s.values.empty() ? s.values[0] : s.header;
            if (land >= 0)
                cJSON_AddStringToObject(r, "entry", node_of(land));
            cJSON_AddItemToArray(regions, r);
        }
    }
    cJSON_AddStringToObject(doc, "back", "lib:back");
    return doc;
}

/* ---- module hooks ---------------------------------------------------------------------------- */

bool ls_init(Ctx &ctx, void **state) {
    State *s = new (std::nothrow) State();
    if (!s)
        return fail(ctx, FGP_E_NO_MEMORY, "libscreens: out of memory") == FGP_OK;
    *state = s;
    return true;
}

/* True when the chain from context `c` up contains `ui` (a menu screen, not play). */
bool under_ui(Ctx &ctx, int c) {
    for (int n = 0; c >= 0 && n <= context::count(ctx); ++n) {
        const context::Def *d = context::def(ctx, c);
        if (!d)
            break;
        if (d->id == "ui")
            return true;
        c = d->parent_index;
    }
    return false;
}

/* Land Controls help on the section of help_origin (once, when its frame is up). */
void help_land(Ctx &ctx, State &st) {
    if (!st.help_land || st.stack.empty() || st.stack.back() != kPageHelp)
        return;
    const Model *m = model(ctx, kPageHelp);
    if (!m || m->secs.empty()) {
        st.help_land = 0;
        return;
    }
    const int k = help::section_of(m->help, st.help_origin);
    size_t sec = 0;
    for (size_t i = 0; k >= 0 && i < m->part_of.size(); ++i)
        if (m->part_of[i] == k) {
            sec = i;
            break;
        }
    const int h = m->secs[sec].header;
    focus::FocusInfo fi;
    const bool on_page = focus::current(ctx, &fi) && fi.screen && fi.screen->id == "lib_help";
    if (on_page && h >= 0 &&
        focus::request_focus(ctx, m->items[static_cast<size_t>(h)].node.c_str(), -1)) {
        st.help_land = 0;
        return;
    }
    --st.help_land; /* the frame is not up yet: retry for a while */
}

void ls_tick(Ctx &ctx, void *p, uint64_t) {
    State &st = *static_cast<State *>(p);
    if (st.stack.empty()) {
        const int b = context::base(ctx);
        if (b >= 0 && !under_ui(ctx, b))
            st.last_play = b;
    }
    for (const bindings::ActionEvent &e : bindings::actions(ctx)) {
        if (e.action->kind != bindings::ActKind::Named ||
            (e.phase != bindings::Phase::Press && e.phase != bindings::Phase::Tap))
            continue;
        const std::string &n = e.action->name;
        static const char kOpen[] = "libscreen.open:";
        if (n.compare(0, sizeof kOpen - 1, kOpen) == 0)
            open(ctx, n.c_str() + sizeof kOpen - 1);
    }
    help_land(ctx, st);
    if (!st.stack.empty())
        draw(ctx);
}

void ls_reset(Ctx &ctx, void *p, ResetReason why) {
    State &st = *static_cast<State *>(p);
    if (why == ResetReason::RecoveryChord && !st.stack.empty()) {
        logf(ctx, FGP_LOG_INFO, "libscreens: recovery chord closes the library pages");
        st.stack.clear();
        sync_var(ctx);
    }
}

void ls_dump(Ctx &ctx, void *p, cJSON *obj) {
    State &st = *static_cast<State *>(p);
    cJSON *stack = cJSON_AddArrayToObject(obj, "open");
    for (const std::string &s : st.stack)
        cJSON_AddItemToArray(stack, cJSON_CreateString(s.c_str()));
    cJSON_AddStringToObject(obj, "top", st.stack.empty() ? "" : st.stack.back().c_str());
    cJSON_AddNumberToObject(obj, "depth", static_cast<double>(st.stack.size()));
    Top t = top_of(ctx);
    if (t.m) {
        auto it = st.shown.find(t.m->page);
        if (it != st.shown.end() && it->second >= 0 &&
            it->second < static_cast<int>(t.m->secs.size()))
            cJSON_AddStringToObject(obj, "section",
                                    t.m->secs[static_cast<size_t>(it->second)].id.c_str());
        if (t.m->page == kPageHelp) {
            cJSON *h = cJSON_AddObjectToObject(obj, "help");
            const int shown = it != st.shown.end() ? it->second : 0;
            if (shown >= 0 && shown < static_cast<int>(t.m->secs.size())) {
                const Section &sec = t.m->secs[static_cast<size_t>(shown)];
                cJSON_AddStringToObject(h, "section", sec.id.c_str());
                const int k = t.m->part_of[static_cast<size_t>(shown)];
                cJSON *cs = cJSON_AddArrayToObject(h, "contexts");
                if (k >= 0)
                    for (const std::string &c :
                         t.m->help.sections[static_cast<size_t>(k)].context_ids)
                        cJSON_AddItemToArray(cs, cJSON_CreateString(c.c_str()));
                cJSON_AddNumberToObject(h, "rows", static_cast<double>(sec.values.size()));
            }
            cJSON_AddStringToObject(h, "origin", context::id_of(ctx, st.help_origin));
            cJSON_AddStringToObject(h, "last_play", context::id_of(ctx, st.last_play));
            cJSON_AddNumberToObject(h, "signature_lo",
                                    static_cast<double>(t.m->help.signature & 0xFFFFFFFFu));
            const Item *fr = t.focused >= 0 ? &t.m->items[static_cast<size_t>(t.focused)] : nullptr;
            if (fr && fr->kind == ItemKind::Row) {
                const help::Row &row = t.m->help.sections[static_cast<size_t>(fr->hsec)]
                                           .rows[static_cast<size_t>(fr->hrow)];
                cJSON_AddStringToObject(h, "row", row.text.c_str());
                cJSON_AddStringToObject(h, "glyph", row.glyph.c_str());
                cJSON_AddStringToObject(h, "input", row.input_text.c_str());
                cJSON_AddStringToObject(h, "detail", row.detail.c_str());
            } else {
                cJSON_AddStringToObject(h, "row", "");
            }
        }
        if (t.focused >= 0) {
            const Item &item = t.m->items[static_cast<size_t>(t.focused)];
            cJSON_AddStringToObject(obj, "item", item.node.c_str());
            if (item.kind == ItemKind::Value) {
                ValueView v = view(ctx, item);
                cJSON_AddStringToObject(obj, "value", v.text.c_str());
                if (item.tunable >= 0)
                    cJSON_AddStringToObject(obj, "key",
                                            tunables::def(ctx, item.tunable)->key.c_str());
            }
        }
    }
    cJSON_AddStringToObject(obj, "status", st.status.c_str());
}

void ls_shutdown(Ctx &, void *p) {
    delete static_cast<State *>(p);
}

} // namespace

} // namespace libscreens
} // namespace fgp

extern const fgp::Module fgp_module_libscreens;
const fgp::Module fgp_module_libscreens = {
    "libscreens",
    fgp::libscreens::ls_init,
    nullptr,
    fgp::libscreens::ls_tick,
    nullptr,
    nullptr,
    fgp::libscreens::ls_reset,
    fgp::libscreens::ls_dump,
    fgp::libscreens::ls_shutdown,
};

namespace fgp {
namespace libscreens {

namespace {
State *st_of(Ctx &ctx) {
    return module_state<State>(ctx, fgp_module_libscreens);
}
} // namespace

const std::vector<std::string> &page_ids() {
    static const std::vector<std::string> kIds = {kPageController, kPageTuning, kPageHelp};
    return kIds;
}

uint32_t sources_generation(Ctx &ctx) {
    State *st = st_of(ctx);
    if (!st)
        return 0;
    model(ctx, kPageHelp); /* rebuilt here when the bindings or tunables changed */
    return st->src_gen;
}

std::string screen_json(Ctx &ctx, const std::string &page) {
    const Model *m = model(ctx, page);
    if (!m || m->items.empty())
        return std::string();
    cJSON *doc = graph(*m);
    char *s = cJSON_Print(doc);
    cJSON_Delete(doc);
    std::string out = s ? s : "";
    cJSON_free(s);
    return out;
}

void add_sources(Ctx &ctx, focus::SourceSet &src, const std::string &profile) {
    for (const std::string &page : page_ids()) {
        const Model *m = model(ctx, page);
        if (!m || m->items.empty())
            continue;
        src.add(profile, "lib_" + page, "libscreens:" + page, graph(*m));
    }
}

void add_windows(Ctx &ctx, focus::UiState *ui) {
    State *st = st_of(ctx);
    if (!st || st->stack.empty())
        return;
    std::vector<focus::UiWindow> wins;
    for (size_t k = st->stack.size(); k-- > 0;) {
        const Model *m = model(ctx, st->stack[k]);
        if (!m)
            continue;
        const bool top = k + 1 == st->stack.size();
        const Layout L = layout(*m, ui->screen_w, ui->screen_h);
        focus::UiWindow w;
        w.win.window_id = kWindowBase + static_cast<int32_t>(k);
        w.win.flags = FGP_WIN_MODAL | (top ? 0u : static_cast<uint32_t>(FGP_WIN_HIDDEN));
        w.win.rect = L.panel;
        w.win.z = static_cast<int32_t>(wins.size());
        w.tag = "fgp." + m->page;
        for (size_t i = 0; i < m->items.size(); ++i) {
            fgp_ui_element e;
            std::memset(&e, 0, sizeof e);
            e.window_id = w.win.window_id;
            e.element_id = static_cast<int32_t>(i);
            e.rect = L.rect[i];
            e.code_enter = e.code_exit = e.code_down = e.code_rdown = e.code_rup = -1;
            e.code_up = m->items[i].code;
            if (top &&
                focus::rect_contains(e.rect, ctx.host_state.cursor_x, ctx.host_state.cursor_y))
                e.flags |= FGP_EL_HOVERED;
            w.elements.push_back(e);
        }
        wins.push_back(w);
    }
    for (focus::UiWindow &w : ui->windows)
        w.win.z += static_cast<int32_t>(wins.size());
    ui->windows.insert(ui->windows.begin(), wins.begin(), wins.end());
}

bool any_open(Ctx &ctx) {
    State *st = st_of(ctx);
    return st && !st->stack.empty();
}

std::string top_page(Ctx &ctx) {
    State *st = st_of(ctx);
    return st && !st->stack.empty() ? st->stack.back() : std::string();
}

bool open(Ctx &ctx, const char *page) {
    State *st = st_of(ctx);
    if (!st || !page)
        return false;
    if (std::find(page_ids().begin(), page_ids().end(), page) == page_ids().end()) {
        logf(ctx, FGP_LOG_WARN, "libscreens: no page '%s'", page);
        return false;
    }
    if (!st->stack.empty() && st->stack.back() == page)
        return true;
    if (!std::strcmp(page, kPageHelp)) {
        /* Entry section: the context help was opened for; through a menu (help.via_menu) or
           from another page, the last play context; neither known: the first section. */
        const Model *m = model(ctx, kPageHelp);
        const int b = context::base(ctx);
        const bool via_menu = m && std::find(m->help.via_menu.begin(), m->help.via_menu.end(),
                                             context::id_of(ctx, b)) != m->help.via_menu.end();
        st->help_origin = st->stack.empty() && b >= 0 && !via_menu ? b : st->last_play;
        st->help_land = 60;
        if (!st->pend_layout.empty() || st->pend_swap >= 0)
            set_status(ctx, "Layout change applies on Done; this page shows the current one");
    }
    /* a page already open further down: back to it */
    auto it = std::find(st->stack.begin(), st->stack.end(), page);
    if (it != st->stack.end())
        st->stack.erase(it + 1, st->stack.end());
    else
        st->stack.push_back(page);
    logf(ctx, FGP_LOG_INFO, "libscreens: open %s", page);
    sync_var(ctx);
    return true;
}

void close_all(Ctx &ctx) {
    State *st = st_of(ctx);
    if (!st)
        return;
    st->stack.clear();
    st->pend_layout.clear(); /* not through Done: unsaved layout/swap choices are dropped */
    st->pend_swap = -1;
    sync_var(ctx);
}

bool run(Ctx &ctx, const std::string &verb) {
    State *st = st_of(ctx);
    if (!st)
        return false;
    const Model *m = st->stack.empty() ? nullptr : model(ctx, st->stack.back());
    auto arg = [&](size_t from) {
        size_t c = verb.find(':', from);
        return c == std::string::npos ? std::string() : verb.substr(c + 1);
    };
    auto item_of = [&](const std::string &node) -> const Item * {
        int i = m ? m->find(node) : -1;
        return i >= 0 ? &m->items[static_cast<size_t>(i)] : nullptr;
    };
    const std::string head = verb.substr(0, verb.find(':'));
    if (head == "open")
        return open(ctx, arg(0).c_str());
    if (head == "back") {
        close_top(ctx);
        return true;
    }
    if (head == "close") {
        if (!st->stack.empty() &&
            std::find(st->stack.begin(), st->stack.end(), kPageController) != st->stack.end())
            save_controller(ctx);
        close_all(ctx);
        return true;
    }
    if (head == "adj") {
        std::string rest = arg(0);
        size_t c = rest.rfind(':');
        const Item *it = c == std::string::npos ? nullptr : item_of(rest.substr(0, c));
        if (!it)
            return false;
        return adjust(ctx, *it, std::atoi(rest.c_str() + c + 1));
    }
    if (head == "act") {
        const Item *it = item_of(arg(0));
        return it && activate(ctx, *it);
    }
    if (head == "def") {
        const Item *it = item_of(arg(0));
        if (it && it->vk == ValKind::Layout) {
            const bool changed = cur_layout(ctx) != "default";
            st->pend_layout = "default";
            return changed;
        }
        if (it && it->vk == ValKind::Swap) {
            const bool changed = cur_swap(ctx);
            st->pend_swap = 0;
            return changed;
        }
        if (!it || it->vk != ValKind::Tunable)
            return false;
        const tunables::Def *d = tunables::def(ctx, it->tunable);
        const double before = tunables::value(ctx, it->tunable);
        tunables::set(ctx, it->tunable, d->def);
        return tunables::value(ctx, it->tunable) != before;
    }
    if (head == "reset") {
        const std::string sid = arg(0);
        int n = 0;
        for (const Section &s : m ? m->secs : std::vector<Section>()) {
            if (s.id != sid)
                continue;
            for (int i : s.values) {
                const Item &it = m->items[static_cast<size_t>(i)];
                if (it.vk != ValKind::Tunable)
                    continue;
                tunables::set(ctx, it.tunable, tunables::def(ctx, it.tunable)->def);
                ++n;
            }
        }
        set_status(ctx, sid + ": " + std::to_string(n) + " value(s) back to their defaults");
        return true;
    }
    if (head == "save") {
        std::string err;
        if (tunables::save_user_file(ctx, nullptr, &err))
            set_status(ctx, std::string("Saved to ") + config::kUserTuningFile);
        else
            set_status(ctx, "Not saved: " + err);
        return true;
    }
    if (head == "report") {
        std::string path, err;
        if (report::write(ctx, "on_demand", &path, &err))
            set_status(ctx, "Report written: " + path);
        else
            set_status(ctx, "No report: " + err);
        return true;
    }
    if (head == "ab")
        return apply_compare(ctx, st->ab == 1 ? 2 : 1);
    if (head == "clear") {
        tunables::clear_overrides(ctx);
        st->ab = 0;
        st->pend_layout.clear();
        st->pend_swap = -1;
        set_status(ctx, "Session changes dropped");
        return true;
    }
    logf(ctx, FGP_LOG_WARN, "libscreens: unknown verb '%s'", verb.c_str());
    return false;
}

bool query_value(Ctx &ctx, const char *name, int32_t *out) {
    State *st = st_of(ctx);
    if (!st || st->stack.empty() || !name)
        return false;
    const Model *m = model(ctx, st->stack.back());
    int i = m ? m->find(name) : -1;
    if (i < 0 || m->items[static_cast<size_t>(i)].kind != ItemKind::Value)
        return false;
    *out = view(ctx, m->items[static_cast<size_t>(i)]).pos;
    return true;
}

} // namespace libscreens
} // namespace fgp
