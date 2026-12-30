/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#include "fake_host/fake_host.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace fgp_test {

namespace {

void copy_cstr(char *dst, size_t cap, const std::string &s) {
    if (cap == 0)
        return;
    size_t n = std::min(s.size(), cap - 1);
    std::memcpy(dst, s.data(), n);
    dst[n] = '\0';
}

} // namespace

FakeHost::FakeHost() {
    state.struct_size = (uint32_t)sizeof(state);
    state.screen_w = 640;
    state.screen_h = 480;
    state.output_viewport = {0, 0, 640, 480};
    state.output_w = 640;
    state.output_h = 480;
    state.output_scale = 1.0f;
    state.player_tile = -1;
    state.ap = -1;
    state.ap_max = -1;
    state.camera_center_tile = -1;
}

fgp_host FakeHost::host() {
    fgp_host h;
    fgp_host_defaults(&h);
    h.user = this;

    h.get_state = [](void *u, fgp_host_state *out) {
        FakeHost *f = self(u);
        f->get_state_calls++;
        uint32_t sz = out->struct_size;
        *out = f->state;
        out->struct_size = sz;
        out->screen_tag = f->screen_tag.empty() ? nullptr : f->screen_tag.c_str();
    };
    h.resolve_key = [](void *u, const char *name) -> int32_t {
        FakeHost *f = self(u);
        auto it = f->keys.find(name ? name : "");
        return it == f->keys.end() ? -1 : it->second;
    };
    h.resolve_action = [](void *u, const char *name) -> int32_t {
        FakeHost *f = self(u);
        auto it = f->actions.find(name ? name : "");
        return it == f->actions.end() ? -1 : it->second;
    };
    h.inject_key = [](void *u, int32_t key, int32_t down) {
        self(u)->key_events.push_back({key, down != 0});
    };
    h.perform = [](void *u, const fgp_command *cmd) -> int {
        FakeHost *f = self(u);
        const int result = f->perform_hook ? f->perform_hook(*cmd) : f->perform_result;
        f->performs.push_back({*cmd, result});
        return result;
    };
    h.log = [](void *u, int level, const char *msg) {
        self(u)->logs.emplace_back(level, msg ? msg : "");
    };

    h.query_int = [](void *u, const char *name, int32_t arg, int32_t *out) -> int {
        FakeHost *f = self(u);
        ++f->int_query_calls[name ? name : ""];
        auto ia = f->int_queries_arg.find(std::make_pair(std::string(name ? name : ""), arg));
        if (ia != f->int_queries_arg.end()) {
            *out = ia->second;
            return 1;
        }
        auto it = f->int_queries.find(name ? name : "");
        if (it == f->int_queries.end()) {
            if (f->scroll_px && name && std::strcmp(name, "camera.scroll_px") == 0) {
                *out = 1;
                return 1;
            }
            return 0;
        }
        *out = it->second;
        return 1;
    };
    h.query_text = [](void *u, const char *name, int32_t arg, char *out, int32_t cap) -> int {
        FakeHost *f = self(u);
        auto ia = f->text_queries_arg.find(std::make_pair(std::string(name ? name : ""), arg));
        if (ia != f->text_queries_arg.end() && cap > 0) {
            copy_cstr(out, (size_t)cap, ia->second);
            return 1;
        }
        auto it = f->text_queries.find(name ? name : "");
        if (it == f->text_queries.end() || cap <= 0)
            return 0;
        copy_cstr(out, (size_t)cap, it->second);
        return 1;
    };
    h.query_handle = [](void *u, const char *name, fgp_handle *out) -> int {
        FakeHost *f = self(u);
        auto it = f->handle_queries.find(name ? name : "");
        if (it == f->handle_queries.end())
            return 0;
        *out = it->second;
        return 1;
    };

    h.enum_windows = [](void *u, fgp_ui_window *out, int cap) -> int {
        FakeHost *f = self(u);
        std::vector<const FakeWindow *> order;
        for (const FakeWindow &w : f->windows)
            order.push_back(&w);
        std::stable_sort(order.begin(), order.end(),
                         [](const FakeWindow *a, const FakeWindow *b) { return a->z < b->z; });
        for (int i = 0; i < cap && i < (int)order.size(); i++) {
            const FakeWindow &w = *order[(size_t)i];
            out[i].window_id = w.id;
            out[i].flags = w.flags;
            out[i].rect = w.rect;
            out[i].z = w.z;
            out[i].tag = w.tag.empty() ? nullptr : w.tag.c_str();
        }
        return (int)order.size();
    };
    h.enum_elements = [](void *u, int32_t window_id, fgp_ui_element *out, int cap) -> int {
        FakeHost *f = self(u);
        const FakeWindow *w = f->find_window(window_id);
        if (!w)
            return 0;
        for (int i = 0; i < cap && i < (int)w->elements.size(); i++) {
            const FakeElement &e = w->elements[(size_t)i];
            fgp_ui_element &o = out[i];
            o.window_id = window_id;
            o.element_id = e.id;
            o.rect = e.rect;
            o.code_enter = e.code_enter;
            o.code_exit = e.code_exit;
            o.code_down = e.code_down;
            o.code_up = e.code_up;
            o.code_rdown = e.code_rdown;
            o.code_rup = e.code_rup;
            o.flags = e.flags;
        }
        return (int)w->elements.size();
    };

    h.enum_objects = [](void *u, uint32_t filter, fgp_object *out, int cap) -> int {
        FakeHost *f = self(u);
        /* Filter by kind/flags the way the real query is documented. */
        int total = 0;
        for (const FakeObject &o : f->objects) {
            bool match = false;
            const fgp_object &x = o.obj;
            if ((filter & FGP_Q_CRITTERS) && x.kind == FGP_OBJ_CRITTER)
                match = true;
            if ((filter & FGP_Q_HOSTILES) && x.kind == FGP_OBJ_CRITTER &&
                (x.flags & FGP_OF_HOSTILE))
                match = true;
            if ((filter & FGP_Q_LOOT) && (x.flags & FGP_OF_HAS_LOOT))
                match = true;
            /* as the fallout2-ce adapter: a container, empty or not, is also usable */
            if ((filter & (FGP_Q_LOOT | FGP_Q_USABLE)) && x.kind == FGP_OBJ_CONTAINER)
                match = true;
            if ((filter & FGP_Q_DOORS) && x.kind == FGP_OBJ_DOOR)
                match = true;
            const bool scripted_only =
                x.kind == FGP_OBJ_SCENERY_USABLE && (x.flags & FGP_OF_SCRIPTED);
            if ((filter & FGP_Q_USABLE) && x.kind == FGP_OBJ_SCENERY_USABLE && !scripted_only)
                match = true;
            if ((filter & FGP_Q_SCRIPTED) && scripted_only)
                match = true;
            if ((filter & FGP_Q_GROUND_ITEMS) && x.kind == FGP_OBJ_ITEM)
                match = true;
            if ((filter & FGP_Q_EXITS) && x.kind == FGP_OBJ_EXIT_GRID)
                match = true;
            if ((filter & FGP_Q_SELF) && x.kind == FGP_OBJ_PLAYER)
                match = true;
            if (match && (filter & FGP_Q_ONSCREEN_ONLY) && !(x.flags & FGP_OF_ON_SCREEN))
                match = false;
            if (!match)
                continue;
            if (total < cap)
                out[total] = x;
            total++;
        }
        return total;
    };
    h.query_object = [](void *u, fgp_handle hd, fgp_object *out) -> int {
        for (const FakeObject &o : self(u)->objects)
            if (o.obj.handle == hd) {
                *out = o.obj;
                return 1;
            }
        return 0;
    };
    h.query_target = [](void *u, fgp_handle hd, fgp_target_info *out) -> int {
        for (const FakeObject &o : self(u)->objects)
            if (o.obj.handle == hd) {
                *out = o.target;
                return 1;
            }
        return 0;
    };
    h.query_object_actions = [](void *u, fgp_handle hd, fgp_radial_item *out, int cap) -> int {
        for (const FakeObject &o : self(u)->objects)
            if (o.obj.handle == hd) {
                for (int i = 0; i < cap && i < (int)o.actions.size(); i++)
                    out[i] = o.actions[(size_t)i];
                return (int)o.actions.size();
            }
        return 0;
    };
    h.query_tile = [](void *u, int32_t tile, fgp_tile_info *out) -> int {
        FakeHost *f = self(u);
        std::memset(out, 0, sizeof(*out));
        auto it = f->tiles.find(tile);
        if (it == f->tiles.end())
            return 0;
        out->valid = 1;
        out->x = it->second.x;
        out->y = it->second.y;
        out->walkable = it->second.walkable ? 1 : 0;
        out->in_scroll_bounds = it->second.in_scroll_bounds ? 1 : 0;
        out->occupant = it->second.occupant;
        return 1;
    };
    h.screen_to_tile = [](void *u, int32_t x, int32_t y) -> int32_t {
        FakeHost *f = self(u);
        if (f->hex_cols <= 0 || x < 0 || y < 0 || f->hex_w <= 0 || f->hex_h <= 0)
            return -1;
        return (y / f->hex_h) * f->hex_cols + (x / f->hex_w);
    };
    h.query_path = [](void *u, int32_t to_tile, fgp_path *out) -> int {
        FakeHost *f = self(u);
        auto it = f->paths.find(to_tile);
        if (it == f->paths.end()) {
            std::memset(out, 0, sizeof(*out));
            out->ap_cost = -1;
            return 1; /* filled: unreachable */
        }
        *out = it->second;
        return 1;
    };
    h.set_object_highlight = [](void *u, fgp_handle hd, int32_t style) {
        self(u)->highlights.push_back({hd, style});
    };
    h.set_engine_cursor = [](void *u, int32_t visible, int32_t mode) {
        FakeHost *f = self(u);
        f->cursor_calls.push_back({visible != 0, mode});
        f->cursor_visible = visible != 0;
        f->cursor_mode = mode;
    };
    h.query_worldmap = [](void *u, fgp_worldmap_info *out) -> int {
        FakeHost *f = self(u);
        if (!f->has_worldmap)
            return 0;
        *out = f->worldmap;
        return 1;
    };
    h.enum_map_points = [](void *u, fgp_map_point *out, int cap) -> int {
        FakeHost *f = self(u);
        for (int i = 0; i < cap && i < (int)f->map_points.size(); i++)
            out[i] = f->map_points[(size_t)i];
        return (int)f->map_points.size();
    };

    h.rasterize_text = [](void *u, const char *utf8, int32_t, uint32_t rgba, void **px, int32_t *w,
                          int32_t *h2) -> int {
        FakeHost *f = self(u);
        size_t n = utf8 ? std::strlen(utf8) : 0;
        int32_t tw = (int32_t)n * f->text_glyph_w, th = f->text_glyph_h;
        if (tw <= 0 || th <= 0)
            return 0;
        size_t bytes = (size_t)tw * (size_t)th * 4;
        unsigned char *buf = static_cast<unsigned char *>(std::malloc(bytes));
        if (!buf)
            return 0;
        for (size_t i = 0; i < bytes; i += 4) { /* solid fill in the requested colour */
            buf[i] = (unsigned char)(rgba >> 24);
            buf[i + 1] = (unsigned char)(rgba >> 16);
            buf[i + 2] = (unsigned char)(rgba >> 8);
            buf[i + 3] = (unsigned char)rgba;
        }
        f->live_buffers++;
        *px = buf;
        *w = tw;
        *h2 = th;
        return 1;
    };
    h.fetch_icon = [](void *u, int32_t icon, void **px, int32_t *w, int32_t *h2) -> int {
        FakeHost *f = self(u);
        auto it = f->icons.find(icon);
        auto sz = f->icon_size.find(icon);
        if (it == f->icons.end() || sz == f->icon_size.end())
            return 0;
        void *buf = std::malloc(it->second.size() ? it->second.size() : 1);
        if (!buf)
            return 0;
        std::memcpy(buf, it->second.data(), it->second.size());
        f->live_buffers++;
        *px = buf;
        *w = sz->second.first;
        *h2 = sz->second.second;
        return 1;
    };
    h.free_buffer = [](void *u, void *p) {
        if (!p)
            return;
        self(u)->live_buffers--;
        std::free(p);
    };
    h.warp_os_cursor = [](void *u, int32_t x, int32_t y) {
        FakeHost *f = self(u);
        f->warps.push_back({x, y});
        f->has_os_warp = true;
        f->last_warp = {x, y};
    };
    h.rumble = [](void *u, float lo, float hi, uint32_t ms) {
        self(u)->rumbles.push_back({lo, hi, ms});
    };

    h.read_file = [](void *u, const char *path, char **data, size_t *len) -> int {
        FakeHost *f = self(u);
        auto it = f->files.find(path ? path : "");
        if (it == f->files.end())
            return 0;
        char *buf = static_cast<char *>(std::malloc(it->second.data.size() + 1));
        if (!buf)
            return 0;
        std::memcpy(buf, it->second.data.data(), it->second.data.size());
        buf[it->second.data.size()] = '\0';
        f->live_buffers++;
        *data = buf;
        *len = it->second.data.size();
        return 1;
    };
    h.write_file = [](void *u, const char *path, const char *data, size_t len) -> int {
        FakeHost *f = self(u);
        f->writes.push_back(path ? path : "");
        if (!f->write_ok ||
            (!f->write_fail_path.empty() && f->write_fail_path == (path ? path : "")))
            return 0;
        FakeFile &ff = f->files[path ? path : ""];
        ff.data.assign(data, len);
        ff.mtime = ++f->mtime_clock_;
        return 1;
    };
    h.file_mtime = [](void *u, const char *path) -> int64_t {
        FakeHost *f = self(u);
        auto it = f->files.find(path ? path : "");
        return it == f->files.end() ? -1 : it->second.mtime;
    };

    h.capture_frame = [](void *u, const char *png, int32_t composited) -> int {
        FakeHost *f = self(u);
        f->captures.push_back(png ? png : "");
        f->capture_composited.push_back(composited);
        return f->capture_ok ? 1 : 0;
    };
    h.dump_host_json = [](void *u, char **json) -> int {
        FakeHost *f = self(u);
        char *buf = static_cast<char *>(std::malloc(f->host_json.size() + 1));
        if (!buf)
            return 0;
        std::memcpy(buf, f->host_json.c_str(), f->host_json.size() + 1);
        f->live_buffers++;
        *json = buf;
        return 1;
    };
    h.request_exit = [](void *u, int32_t code) { self(u)->exit_codes.push_back(code); };
    h.intercept_actions = [](void *u, int32_t on) { self(u)->intercept_calls.push_back(on); };
    return h;
}

FakeWindow &FakeHost::add_window(int32_t id, fgp_rect rect, const std::string &tag) {
    FakeWindow w;
    w.id = id;
    w.rect = rect;
    w.tag = tag;
    w.z = (int32_t)windows.size();
    windows.push_back(std::move(w));
    return windows.back();
}

FakeElement &FakeHost::add_element(int32_t window_id, int32_t element_id, fgp_rect rect,
                                   int32_t code_up) {
    FakeWindow *w = find_window(window_id);
    if (!w) {
        w = &add_window(window_id, {0, 0, state.screen_w, state.screen_h});
    }
    FakeElement e;
    e.id = element_id;
    e.rect = rect;
    e.code_up = code_up;
    w->elements.push_back(e);
    return w->elements.back();
}

FakeWindow *FakeHost::find_window(int32_t id) {
    for (FakeWindow &w : windows)
        if (w.id == id)
            return &w;
    return nullptr;
}

void FakeHost::set_file(const std::string &path, const std::string &data, int64_t mtime) {
    FakeFile &f = files[path];
    f.data = data;
    f.mtime = mtime;
    if (mtime > mtime_clock_)
        mtime_clock_ = mtime;
}

void FakeHost::touch_file(const std::string &path, const std::string &data) {
    FakeFile &f = files[path];
    f.data = data;
    f.mtime = ++mtime_clock_;
}

std::vector<std::string> FakeHost::logs_at(int level) const {
    std::vector<std::string> r;
    for (const auto &l : logs)
        if (l.first == level)
            r.push_back(l.second);
    return r;
}

void FakeHost::clear_recordings() {
    key_events.clear();
    performs.clear();
    highlights.clear();
    cursor_calls.clear();
    warps.clear();
    rumbles.clear();
    captures.clear();
    capture_composited.clear();
    logs.clear();
    writes.clear();
    exit_codes.clear();
    intercept_calls.clear();
    get_state_calls = 0;
    int_query_calls.clear();
}

} // namespace fgp_test
