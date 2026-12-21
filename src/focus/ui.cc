/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#include "focus/ui.h"

#include "widgets/libscreens.h"

#include "cJSON.h"

#include <algorithm>
#include <cstring>

namespace fgp {
namespace focus {

namespace {

/* Generous bounds; a host returning more is truncated (and logged). */
constexpr int kMaxWindows = 256;
constexpr int kMaxElements = 1024;

bool reading_order(const fgp_ui_element &a, const fgp_ui_element &b) {
    if (a.rect.y != b.rect.y)
        return a.rect.y < b.rect.y;
    return a.rect.x < b.rect.x;
}

bool window_criteria(const Match &m) {
    return !m.window_tag.empty() || m.window_w >= 0 || m.modal >= 0 || !m.has_elements.empty();
}

bool window_matches(const Match &m, const UiWindow &w) {
    if (!m.window_tag.empty() && w.tag != m.window_tag)
        return false;
    if (m.window_w >= 0 && (w.win.rect.w != m.window_w || w.win.rect.h != m.window_h))
        return false;
    if (m.modal >= 0 && w.modal() != (m.modal == 1))
        return false;
    for (const ElementSel &sel : m.has_elements) {
        bool any = false;
        for (const fgp_ui_element &e : w.elements)
            any = any || sel.matches(e);
        if (!any)
            return false;
    }
    return true;
}

bool state_matches(const Match &m, const UiState &ui) {
    if (!m.screen_tag.empty() && ui.screen_tag != m.screen_tag)
        return false;
    for (const Match::Cond &c : m.conditions) {
        bool set = c.bit != 0 && (ui.conditions & c.bit) != 0;
        if (set == c.negate)
            return false;
    }
    return true;
}

int first_slot_with_range(const ElementSel &sel) {
    for (int i = 0; i < kCodeSlots; ++i)
        if (sel.codes[i].set && sel.codes[i].is_range())
            return i;
    return -1;
}

int find_window(const UiState &ui, const WindowRef &ref, int screen_window) {
    if (ref.kind == WindowRef::Screen)
        return screen_window;
    size_t end = ui.scope_end();
    for (size_t i = 0; i < end; ++i)
        if (!ui.windows[i].hidden() && (ref.kind == WindowRef::Any || ui.windows[i].tag == ref.tag))
            return static_cast<int>(i);
    return -1;
}

} // namespace

size_t UiState::scope_end() const {
    for (size_t i = 0; i < windows.size(); ++i)
        if (windows[i].modal() && !windows[i].hidden())
            return i + 1;
    return windows.size();
}

bool enumerate_ui(Ctx &ctx, UiState *out) {
    *out = UiState();
    const fgp_host_state &hs = ctx.host_state;
    out->screen_w = hs.screen_w;
    out->screen_h = hs.screen_h;
    out->screen_tag = hs.screen_tag ? hs.screen_tag : "";
    out->conditions = hs.conditions;
    if (!ctx.host.enum_windows || !ctx.host.enum_elements) {
        libscreens::add_windows(ctx, out); /* library pages work without engine enumeration */
        return !out->windows.empty();
    }
    std::vector<fgp_ui_window> wins(16);
    int n = 0;
    for (;;) {
        std::memset(wins.data(), 0, wins.size() * sizeof(fgp_ui_window));
        n = ctx.host.enum_windows(ctx.host.user, wins.data(), static_cast<int>(wins.size()));
        if (n < 0)
            return false;
        if (n <= static_cast<int>(wins.size()) || static_cast<int>(wins.size()) >= kMaxWindows)
            break;
        wins.resize(static_cast<size_t>(std::min(n, kMaxWindows)));
    }
    n = std::min(n, static_cast<int>(wins.size()));
    out->windows.resize(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) {
        UiWindow &w = out->windows[static_cast<size_t>(i)];
        w.win = wins[static_cast<size_t>(i)];
        w.tag = w.win.tag ? w.win.tag : "";
        w.win.tag = nullptr;
        std::vector<fgp_ui_element> els(32);
        int m = 0;
        for (;;) {
            std::memset(els.data(), 0, els.size() * sizeof(fgp_ui_element));
            m = ctx.host.enum_elements(ctx.host.user, w.win.window_id, els.data(),
                                       static_cast<int>(els.size()));
            if (m < 0) {
                m = 0;
                break;
            }
            if (m <= static_cast<int>(els.size()) || static_cast<int>(els.size()) >= kMaxElements)
                break;
            els.resize(static_cast<size_t>(std::min(m, kMaxElements)));
        }
        m = std::min(m, static_cast<int>(els.size()));
        w.elements.assign(els.begin(), els.begin() + m);
    }
    libscreens::add_windows(ctx, out); /* open library pages lie on top of the engine's */
    return true;
}

int match_window(const Screen &screen, const UiState &ui) {
    if (!state_matches(screen.match, ui))
        return -1;
    size_t end = ui.scope_end();
    bool need_window = window_criteria(screen.match);
    for (size_t i = 0; i < end; ++i) {
        const UiWindow &w = ui.windows[i];
        if (w.hidden())
            continue;
        if (!need_window)
            return static_cast<int>(i);
        if (window_matches(screen.match, w))
            return static_cast<int>(i);
    }
    return -1;
}

const Screen *find_screen(const GraphSet &set, const UiState &ui, int *window_index) {
    size_t end = ui.scope_end();
    for (size_t i = 0; i < end; ++i) {
        if (ui.windows[i].hidden())
            continue;
        for (const auto &s : set.screens) {
            if (match_window(*s, ui) == static_cast<int>(i)) {
                if (window_index)
                    *window_index = static_cast<int>(i);
                return s.get();
            }
        }
    }
    if (window_index)
        *window_index = -1;
    return nullptr;
}

void select_elements(const ElementSel &sel, const UiState &ui, int window_index,
                     std::vector<std::pair<int, int>> *out) {
    out->clear();
    size_t end = ui.scope_end();
    std::vector<std::pair<int, int>> found;
    for (size_t wi = 0; wi < end; ++wi) {
        const UiWindow &w = ui.windows[wi];
        if (w.hidden())
            continue;
        bool in = sel.window.kind == WindowRef::Any ||
                  (sel.window.kind == WindowRef::Screen && static_cast<int>(wi) == window_index) ||
                  (sel.window.kind == WindowRef::Tag && w.tag == sel.window.tag);
        if (!in)
            continue;
        for (size_t ei = 0; ei < w.elements.size(); ++ei)
            if (sel.matches(w.elements[ei]))
                found.emplace_back(static_cast<int>(wi), static_cast<int>(ei));
    }
    auto el = [&ui](const std::pair<int, int> &p) -> const fgp_ui_element & {
        return ui.windows[static_cast<size_t>(p.first)].elements[static_cast<size_t>(p.second)];
    };
    int slot = first_slot_with_range(sel);
    if (slot >= 0) {
        std::stable_sort(found.begin(), found.end(),
                         [&](const std::pair<int, int> &a, const std::pair<int, int> &b) {
                             return element_code(el(a), static_cast<CodeSlot>(slot)) <
                                    element_code(el(b), static_cast<CodeSlot>(slot));
                         });
    } else {
        std::stable_sort(found.begin(), found.end(),
                         [&](const std::pair<int, int> &a, const std::pair<int, int> &b) {
                             return reading_order(el(a), el(b));
                         });
    }
    if (sel.nth >= 0) {
        if (sel.nth < static_cast<int>(found.size()))
            out->push_back(found[static_cast<size_t>(sel.nth)]);
        return;
    }
    *out = found;
}

void resolve_nodes(const Screen &screen, const UiState &ui, int window_index, QueryIntFn query,
                   void *query_user, std::vector<Resolved> *out) {
    out->clear();
    if (window_index < 0 || window_index >= static_cast<int>(ui.windows.size()))
        return;
    std::vector<int> first(screen.nodes.size(), -1); /* first Resolved index per node */
    std::vector<std::pair<int, int>> sel;
    for (size_t ni = 0; ni < screen.nodes.size(); ++ni) {
        const Node &n = screen.nodes[ni];
        const Bind &b = n.bind;
        switch (b.kind) {
        case BindKind::Element:
        case BindKind::ScrollControlOf:
        case BindKind::AdjustControlOf: {
            select_elements(b.element, ui, window_index, &sel);
            /* lists: one item per match; a list's +/- range: one control per row */
            bool many =
                n.is_list() || (b.kind == BindKind::AdjustControlOf && b.element.has_range());
            if (!many && sel.size() > 1)
                sel.resize(1);
            int slot = first_slot_with_range(b.element);
            int item = 0;
            for (const auto &p : sel) {
                const UiWindow &w = ui.windows[static_cast<size_t>(p.first)];
                const fgp_ui_element &e = w.elements[static_cast<size_t>(p.second)];
                Resolved r;
                r.node = static_cast<int>(ni);
                r.item = many ? item : -1;
                r.window_id = w.win.window_id;
                r.element_id = e.element_id;
                r.identity =
                    many ? (slot >= 0 ? element_code(e, static_cast<CodeSlot>(slot)) : e.element_id)
                         : -1;
                r.rect = e.rect;
                r.focus = n.focus_rect.apply(e.rect, w.win.rect);
                r.disabled = (e.flags & FGP_EL_DISABLED) != 0;
                if (first[ni] < 0)
                    first[ni] = static_cast<int>(out->size());
                out->push_back(r);
                ++item;
            }
            break;
        }
        case BindKind::Region:
        case BindKind::RegionList: {
            int wi = find_window(ui, b.window, window_index);
            if (wi < 0)
                break;
            const UiWindow &w = ui.windows[static_cast<size_t>(wi)];
            if (b.kind == BindKind::Region && b.require_element) {
                bool any = false;
                for (const fgp_ui_element &e : w.elements)
                    any = any || (e.rect.x + e.rect.w / 2 >= b.rect.x + w.win.rect.x &&
                                  e.rect.x + e.rect.w / 2 < b.rect.x + w.win.rect.x + b.rect.w &&
                                  e.rect.y + e.rect.h / 2 >= b.rect.y + w.win.rect.y &&
                                  e.rect.y + e.rect.h / 2 < b.rect.y + w.win.rect.y + b.rect.h);
                if (!any)
                    break;
            }
            int32_t count = 1;
            if (b.kind == BindKind::RegionList) {
                count = b.count;
                if (count < 0) {
                    int32_t v = 0;
                    count = (query && query(query_user, b.count_query.c_str(), 0, &v) == 1) ? v : 0;
                }
            }
            for (int32_t i = 0; i < count; ++i) {
                Resolved r;
                r.node = static_cast<int>(ni);
                r.item = b.kind == BindKind::RegionList ? i : -1;
                r.identity = b.kind == BindKind::RegionList ? i : -1;
                r.window_id = w.win.window_id;
                r.rect = fgp_rect{w.win.rect.x + b.rect.x + i * b.step_x,
                                  w.win.rect.y + b.rect.y + i * b.step_y, b.rect.w, b.rect.h};
                r.focus = n.focus_rect.apply(r.rect, w.win.rect);
                if (first[ni] < 0)
                    first[ni] = static_cast<int>(out->size());
                out->push_back(r);
            }
            break;
        }
        case BindKind::Virtual:
            break; /* second pass: anchors may come later in node order */
        }
    }
    for (size_t ni = 0; ni < screen.nodes.size(); ++ni) {
        const Node &n = screen.nodes[ni];
        if (n.bind.kind != BindKind::Virtual || n.bind.anchor_node < 0)
            continue;
        int ai = first[static_cast<size_t>(n.bind.anchor_node)];
        if (ai < 0)
            continue;
        Resolved r = (*out)[static_cast<size_t>(ai)];
        r.node = static_cast<int>(ni);
        r.item = -1;
        r.identity = -1;
        r.element_id = -1;
        r.rect.x += n.bind.offset_x;
        r.rect.y += n.bind.offset_y;
        if (n.bind.size_w > 0)
            r.rect.w = n.bind.size_w;
        if (n.bind.size_h > 0)
            r.rect.h = n.bind.size_h;
        r.focus = r.rect;
        out->push_back(r);
    }
}

/* ---- snapshot JSON -------------------------------------------------------------------------- */

namespace {

cJSON *rect_json(const fgp_rect &r) {
    cJSON *o = cJSON_CreateObject();
    cJSON_AddNumberToObject(o, "x", r.x);
    cJSON_AddNumberToObject(o, "y", r.y);
    cJSON_AddNumberToObject(o, "w", r.w < 0 ? 0 : r.w);
    cJSON_AddNumberToObject(o, "h", r.h < 0 ? 0 : r.h);
    return o;
}

cJSON *flags_json(uint32_t flags, const char *const *names, int count) {
    cJSON *a = cJSON_CreateArray();
    for (int i = 0; i < count; ++i)
        if (flags & (1u << i))
            cJSON_AddItemToArray(a, cJSON_CreateString(names[i]));
    return a;
}

int bit_index(uint64_t bit) {
    for (int i = 0; i < 64; ++i)
        if (bit == (uint64_t(1) << i))
            return i;
    return -1;
}

} // namespace

std::string snapshot_json(const UiState &ui, const char *profile, const Ctx *ctx,
                          const Screen *screen, int window_index,
                          const std::vector<Resolved> &resolved) {
    static const char *const kWinFlags[] = {"modal", "hidden", "transparent"};
    static const char *const kElFlags[] = {"disabled",    "checkable",   "checked", "radio",
                                           "transparent", "right_click", "hovered"};
    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "format", "fgp-snapshot");
    cJSON_AddNumberToObject(root, "version", 1);
    if (screen)
        cJSON_AddStringToObject(root, "name", screen->id.c_str());
    if (profile && *profile)
        cJSON_AddStringToObject(root, "profile", profile);
    else
        cJSON_AddNullToObject(root, "profile");

    /* Screen size; when the host does not report it, the windows' extent stands in. */
    int32_t sw = ui.screen_w, sh = ui.screen_h;
    if (sw <= 0 || sh <= 0) {
        for (const UiWindow &w : ui.windows) {
            sw = std::max(sw, w.win.rect.x + w.win.rect.w);
            sh = std::max(sh, w.win.rect.y + w.win.rect.h);
        }
    }
    cJSON *scr = cJSON_AddObjectToObject(root, "screen");
    cJSON_AddNumberToObject(scr, "w", sw > 0 ? sw : 1);
    cJSON_AddNumberToObject(scr, "h", sh > 0 ? sh : 1);
    if (!ui.screen_tag.empty())
        cJSON_AddStringToObject(root, "screen_tag", ui.screen_tag.c_str());
    else
        cJSON_AddNullToObject(root, "screen_tag");

    cJSON *conds = cJSON_AddArrayToObject(root, "conditions");
    for (int i = 0; ctx && i < ctx->condition_count; ++i) {
        const Condition &c = ctx->conditions[i];
        if (!(ui.conditions & c.bit))
            continue;
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "name", c.name);
        cJSON_AddNumberToObject(o, "bit", bit_index(c.bit));
        cJSON_AddItemToArray(conds, o);
    }

    cJSON *wins = cJSON_AddArrayToObject(root, "windows");
    for (size_t wi = 0; wi < ui.windows.size(); ++wi) {
        const UiWindow &w = ui.windows[wi];
        cJSON *o = cJSON_CreateObject();
        cJSON_AddNumberToObject(o, "id", w.win.window_id);
        cJSON_AddNumberToObject(o, "z", w.win.z < 0 ? 0 : w.win.z);
        cJSON_AddItemToObject(o, "rect", rect_json(w.win.rect));
        if (!w.tag.empty())
            cJSON_AddStringToObject(o, "tag", w.tag.c_str());
        else
            cJSON_AddNullToObject(o, "tag");
        cJSON_AddItemToObject(o, "flags", flags_json(w.win.flags, kWinFlags, 3));
        cJSON *els = cJSON_AddArrayToObject(o, "elements");
        for (const fgp_ui_element &e : w.elements) {
            cJSON *eo = cJSON_CreateObject();
            cJSON_AddNumberToObject(eo, "id", e.element_id);
            cJSON_AddItemToObject(eo, "rect", rect_json(e.rect));
            cJSON *codes = cJSON_AddObjectToObject(eo, "codes");
            cJSON_AddNumberToObject(codes, "enter", e.code_enter);
            cJSON_AddNumberToObject(codes, "exit", e.code_exit);
            cJSON_AddNumberToObject(codes, "down", e.code_down);
            cJSON_AddNumberToObject(codes, "up", e.code_up);
            cJSON_AddNumberToObject(codes, "rdown", e.code_rdown);
            cJSON_AddNumberToObject(codes, "rup", e.code_rup);
            cJSON_AddItemToObject(eo, "flags", flags_json(e.flags, kElFlags, 7));
            cJSON_AddItemToArray(els, eo);
        }
        cJSON_AddItemToArray(wins, o);
    }

    if (screen) {
        cJSON *f = cJSON_AddObjectToObject(root, "focus");
        cJSON_AddStringToObject(f, "screen", screen->id.c_str());
        cJSON_AddStringToObject(f, "origin", screen->origin.c_str());
        if (window_index >= 0 && window_index < static_cast<int>(ui.windows.size()))
            cJSON_AddNumberToObject(f, "window",
                                    ui.windows[static_cast<size_t>(window_index)].win.window_id);
        else
            cJSON_AddNullToObject(f, "window");
        cJSON *nodes = cJSON_AddArrayToObject(f, "nodes");
        for (const Resolved &r : resolved) {
            const Node &n = screen->nodes[static_cast<size_t>(r.node)];
            cJSON *o = cJSON_CreateObject();
            cJSON_AddStringToObject(o, "node", n.id.c_str());
            cJSON_AddStringToObject(o, "bind", bind_kind_name(n.bind.kind));
            cJSON_AddNumberToObject(o, "item", r.item);
            cJSON_AddNumberToObject(o, "window", r.window_id);
            cJSON_AddNumberToObject(o, "element", r.element_id);
            cJSON_AddItemToObject(o, "rect", rect_json(r.rect));
            cJSON_AddItemToObject(o, "focus_rect", rect_json(r.focus));
            cJSON_AddBoolToObject(o, "disabled", r.disabled);
            cJSON_AddItemToArray(nodes, o);
        }
    }

    char *printed = cJSON_Print(root);
    cJSON_Delete(root);
    std::string s = printed ? printed : "";
    cJSON_free(printed);
    return s;
}

} // namespace focus
} // namespace fgp
