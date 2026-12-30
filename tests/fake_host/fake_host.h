/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#pragma once

/* FakeHost: a scriptable test double for the fgp_host callback table.
 *
 * Tests set state through the public members, call host() to get the vtable, and read the
 * recorded calls afterwards. Every callback of fgp_host is implemented. */

#include "fallout_gamepad/fallout_gamepad.h"

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace fgp_test {

struct FakeElement {
    int32_t id = 0;
    fgp_rect rect{0, 0, 0, 0};
    int32_t code_enter = -1, code_exit = -1, code_down = -1, code_up = -1, code_rdown = -1,
            code_rup = -1;
    uint32_t flags = 0;
};

struct FakeWindow {
    int32_t id = 0;
    uint32_t flags = 0;
    fgp_rect rect{0, 0, 0, 0};
    int32_t z = 0;
    std::string tag; /* empty = NULL */
    std::vector<FakeElement> elements;
};

struct FakeObject {
    fgp_object obj{};
    fgp_target_info target{};
    std::vector<fgp_radial_item> actions;
};

struct FakeTile {
    int32_t x = 0, y = 0;
    bool walkable = true;
    bool in_scroll_bounds = true;
    fgp_handle occupant = FGP_HANDLE_NONE;
};

struct FakeFile {
    std::string data;
    int64_t mtime = 0;
};

/* ---- recorded calls ---- */
struct KeyEvent {
    int32_t key;
    bool down;
};
struct PerformRecord {
    fgp_command cmd;
    int result; /* what perform() returned */
};
struct HighlightRecord {
    fgp_handle handle;
    int32_t style;
};
struct CursorRecord {
    bool visible;
    int32_t mode;
};
struct RumbleRecord {
    float lo, hi;
    uint32_t ms;
};
struct WarpRecord {
    int32_t x, y;
};

class FakeHost {
public:
    FakeHost();
    FakeHost(const FakeHost &) = delete;
    FakeHost &operator=(const FakeHost &) = delete;

    /** The vtable; `user` points at this object. Optional callbacks can be nulled afterwards. */
    fgp_host host();

    /* ---- scripted state ---- */
    fgp_host_state state{}; /* returned by get_state (struct_size and -1 defaults preset) */
    std::string screen_tag; /* empty = NULL; copied into state.screen_tag on every get_state */
    std::string profile;    /* informational (snapshot loader) */
    std::vector<FakeWindow> windows;
    std::map<std::string, int32_t> keys;    /* resolve_key */
    std::map<std::string, int32_t> actions; /* resolve_action */
    std::map<std::string, int32_t> int_queries;
    bool scroll_px = false; /* query_int "camera.scroll_px" answers 1 (API 6) */
    /* query_int by (name, arg); consulted before int_queries (per-item queries) */
    std::map<std::pair<std::string, int32_t>, int32_t> int_queries_arg;
    std::map<std::string, std::string> text_queries;
    /* query_text by (name, arg); consulted before text_queries */
    std::map<std::pair<std::string, int32_t>, std::string> text_queries_arg;
    std::map<std::string, fgp_handle> handle_queries;
    std::map<std::string, uint32_t> condition_bits; /* name -> bit index (informational) */
    std::vector<FakeObject> objects;
    std::map<int32_t, FakeTile> tiles;
    std::map<int32_t, fgp_path> paths; /* query_path by destination tile */
    int32_t hex_cols = 0;              /* >0: screen_to_tile uses a rectangular fake grid */
    int32_t hex_w = 32, hex_h = 24;    /* grid cell size in logical px */
    fgp_worldmap_info worldmap{};
    bool has_worldmap = false;
    std::vector<fgp_map_point> map_points;
    std::map<int32_t, std::string> icons; /* fetch_icon: raw RGBA bytes, w*h*4 */
    std::map<int32_t, std::pair<int32_t, int32_t>> icon_size;
    int32_t text_glyph_w = 6, text_glyph_h = 10; /* rasterize_text: cell size per byte */
    std::map<std::string, FakeFile> files;
    int perform_result = 1; /* returned by perform() */
    /* when set, perform() calls it and returns its result instead (an engine model that applies
       the command at once and decides its result, e.g. CamRig's SCROLL_PX limits) */
    std::function<int(const fgp_command &)> perform_hook;
    bool capture_ok = true;
    /* false: write_file records the path, stores nothing and returns 0; write_fail_path does
       the same for that one path only */
    bool write_ok = true;
    std::string write_fail_path;
    std::string host_json = "{}";

    /* ---- recordings ---- */
    std::vector<KeyEvent> key_events;
    std::vector<PerformRecord> performs;
    std::vector<HighlightRecord> highlights;
    std::vector<CursorRecord> cursor_calls;
    std::vector<WarpRecord> warps;
    std::vector<RumbleRecord> rumbles;
    std::vector<std::string> captures; /* png paths (composited flag in capture_composited) */
    std::vector<int32_t> capture_composited;
    std::vector<std::pair<int, std::string>> logs;
    std::vector<std::string> writes; /* paths passed to write_file */
    std::vector<int32_t> exit_codes;
    std::vector<int32_t> intercept_calls;
    int get_state_calls = 0;
    std::map<std::string, int> int_query_calls; /* query_int calls by name (answered or not) */
    int live_buffers = 0; /* buffers handed out and not yet returned to free_buffer */

    /* ---- derived pointer state, updated by set_engine_cursor / warp_os_cursor ---- */
    bool cursor_visible = true;
    int32_t cursor_mode = FGP_CURSOR_ARROW;
    bool has_os_warp = false;
    WarpRecord last_warp{0, 0};

    /* ---- helpers ---- */
    FakeWindow &add_window(int32_t id, fgp_rect rect, const std::string &tag = std::string());
    FakeElement &add_element(int32_t window_id, int32_t element_id, fgp_rect rect, int32_t code_up);
    FakeWindow *find_window(int32_t id);
    void set_file(const std::string &path, const std::string &data, int64_t mtime);
    void touch_file(const std::string &path, const std::string &data); /* bumps mtime */
    std::vector<std::string> logs_at(int level) const;
    void clear_recordings();

private:
    static FakeHost *self(void *u) { return static_cast<FakeHost *>(u); }
    int64_t mtime_clock_ = 0;
};

} // namespace fgp_test
