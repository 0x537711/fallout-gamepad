/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * fallout_gamepad.h: public C API of the fallout-gamepad library (API version 4).
 *
 * C99-compatible; usable from C++. The library is written in C++17 and built without exceptions
 * or RTTI; nothing but plain C types crosses this boundary. Design: docs/design/architecture.md §2.
 *
 * ---------------------------------------------------------------------------------------------
 * CONVENTIONS
 * ---------------------------------------------------------------------------------------------
 * Coordinates   Engine logical screen pixels (the 640x480-style game image), top-left origin,
 *               unless a field says "output px" (the window/renderer output, letterbox included).
 * Time          fgp_tick() takes a monotonic timestamp in microseconds. The library never reads a
 *               clock itself, so tests and the harness are deterministic.
 * Strings       UTF-8, NUL-terminated. Fixed-size char arrays are always NUL-terminated
 *               (truncate if needed).
 * Results       Library functions returning int return FGP_OK (0) or a negative fgp_result.
 *               On failure, fgp_last_error() describes the problem. Host callbacks have their own
 *               documented return values (see fgp_host).
 *
 * ---------------------------------------------------------------------------------------------
 * CALL ORDER
 * ---------------------------------------------------------------------------------------------
 *   ctx = fgp_create(&host, &init);           configuration phase begins
 *   fgp_register_condition(ctx, ...)*         configuration phase only
 *   fgp_load_data(ctx, ...)*                  any time (mod data layer)
 *   per frame / input poll:
 *     fgp_feed_device(), fgp_notify()         as input arrives (fgp_sdl2_* does this for SDL2)
 *     fgp_tick(ctx, now_us)                   once per frame; the first call ends configuration:
 *                                             data is layered, names resolved, modules started
 *     fgp_get_pointer()                       from the engine's mouse poll
 *     fgp_safe_point(ctx, phase)              where the engine may safely run actions
 *     fgp_get_draw_list()                     from the renderer, before present
 *   fgp_destroy(ctx);
 *
 * ---------------------------------------------------------------------------------------------
 * OWNERSHIP AND LIFETIME
 * ---------------------------------------------------------------------------------------------
 * - fgp_create() copies *host and *init (including the strings fgp_init points to). Neither
 *   struct need outlive the call. host->user is passed back verbatim to every callback and must
 *   stay valid until fgp_destroy() returns.
 * - Memory the library returns through a char** (fgp_debug_*_json, fgp_debug_dump_*) is owned by
 *   the caller and must be released with fgp_free(). Memory the host returns through a callback
 *   out-pointer (rasterize_text, fetch_icon, read_file, dump_host_json) is released by the
 *   library with host->free_buffer().
 * - Pointers the host stores in out-structs (fgp_host_state.screen_tag, fgp_ui_window.tag) must
 *   stay valid until the library API call that triggered the callback returns. The library
 *   copies anything it keeps. String literals are the simplest choice.
 * - fgp_get_draw_list() returns memory owned by the context. It stays valid and unchanged until
 *   the next fgp_tick() or fgp_destroy() on that context; no other call modifies it.
 * - The string from fgp_last_error() stays valid until the next failing call on the same context
 *   (or, for fgp_last_error(NULL), the next fgp_create() on the same thread).
 *
 * ---------------------------------------------------------------------------------------------
 * THREADING AND RE-ENTRANCY
 * ---------------------------------------------------------------------------------------------
 * - The library has no internal threads and no locks. A context must be used from one thread
 *   at a time (normally the game's main thread). Separate contexts are independent and may live
 *   on different threads; the library has no mutable global state except the per-thread error
 *   string of a failed fgp_create().
 * - Every host callback is invoked synchronously, on the calling thread, from inside a library
 *   API call. Callbacks must not call any fgp_* function on the same context, except
 *   fgp_last_error() and fgp_harness_running().
 * - host->perform() is called only from inside fgp_safe_point(). Queries, enumeration and
 *   inject_key() may be called during fgp_tick(). capture_frame() only records a request; the
 *   adapter fulfils it later in its overlay hook.
 *
 * ---------------------------------------------------------------------------------------------
 * VERSIONING AND ABI
 * ---------------------------------------------------------------------------------------------
 * - The supported model is static linking against a pinned library version. These rules keep
 *   adopters source-compatible across upgrades and leave room for a future shared build:
 * - Fields are only ever APPENDED to public structs, and enum values only appended. Nothing is
 *   reordered, resized or removed within an API major version.
 * - Structs that cross the boundary as a single instance carry `struct_size` as their first
 *   field: fgp_host, fgp_init, fgp_host_state, fgp_device_state, fgp_command, fgp_pointer,
 *   fgp_draw_list. The writer of the struct sets it to sizeof() as it was compiled; the reader
 *   only uses fields that lie inside it, and treats missing fields as zero / NULL / "absent".
 *   * Adopter-filled inputs (fgp_host, fgp_init, fgp_device_state): set struct_size = sizeof(T)
 *     and zero the struct first (fgp_host_defaults() / fgp_init_defaults() do both), so a
 *     rebuild against a newer header leaves new fields zero.
 *   * Host-filled outputs (fgp_host_state): the library zeroes the struct, pre-fills the
 *     documented "unknown" values (-1) and sets struct_size before calling get_state(). The host
 *     writes only fields that fit in out->struct_size.
 *   * Library-filled outputs (fgp_pointer): the caller sets struct_size; the library writes only
 *     fields that fit.
 * - Element structs passed in arrays or small callback out-structs (fgp_ui_window,
 *   fgp_ui_element, fgp_object, fgp_target_info, fgp_tile_info, fgp_path, fgp_worldmap_info,
 *   fgp_map_point, fgp_radial_item, fgp_draw_cmd, fgp_image_info) carry no size field; their
 *   layout is versioned by fgp_init.api_version (the FGP_API_VERSION the adopter compiled
 *   against) and fgp_draw_list carries its element strides. The library zeroes every buffer
 *   before handing it to a callback.
 * - FGP_API_VERSION increases whenever anything is appended to this header. fgp_create() rejects
 *   an init.api_version newer than the library's.
 */
#ifndef FALLOUT_GAMEPAD_H
#define FALLOUT_GAMEPAD_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================================================ */
/* Versions, results, basic types                                                               */
/* ============================================================================================ */

/** API (header) version. Bumped on every append to this header. */
#define FGP_API_VERSION 6

/** Library release version. */
#define FGP_VERSION_MAJOR 0
#define FGP_VERSION_MINOR 1
#define FGP_VERSION_PATCH 0

/** Result codes of library functions. Callers should test `< 0`, not specific values only. */
typedef enum fgp_result {
    FGP_OK = 0,
    FGP_E_INVALID_ARG = -1, /* NULL or malformed argument */
    FGP_E_STATE = -2,       /* not allowed in the current phase (e.g. after the first tick) */
    FGP_E_NOT_FOUND = -3,   /* unknown key, name or preset */
    FGP_E_PARSE = -4,       /* malformed data (message names origin and JSON path) */
    FGP_E_UNSUPPORTED = -5, /* not available in this build or not implemented yet */
    FGP_E_NO_MEMORY = -6,
    FGP_E_IO = -7,     /* a host file callback failed or is missing */
    FGP_E_VERSION = -8 /* struct_size / api_version mismatch */
} fgp_result;

/** Log levels passed to fgp_host.log. */
typedef enum fgp_log_level {
    FGP_LOG_DEBUG = 0,
    FGP_LOG_INFO = 1,
    FGP_LOG_WARN = 2,
    FGP_LOG_ERROR = 3
} fgp_log_level;

/** Opaque library context. One per game session. */
typedef struct fgp_ctx fgp_ctx;

/** Opaque world-object handle, encoded by the adapter (e.g. id + pid + elevation + map
 *  generation). The library only compares and passes it back. 0 means "none". */
typedef uint64_t fgp_handle;
#define FGP_HANDLE_NONE ((fgp_handle)0)

/** Axis-aligned rectangle. w and h may be 0 (empty). */
typedef struct fgp_rect {
    int32_t x, y, w, h;
} fgp_rect;

/** A point; used by FGP_DRAW_POLYLINE. */
typedef struct fgp_point {
    int32_t x, y;
} fgp_point;

/* ============================================================================================ */
/* Device state (SDL2/SDL3/native backends, or the harness script device)                       */
/* ============================================================================================ */

/** Buttons are named by POSITION: SOUTH is the bottom face button ("A" on Xbox, Cross on
 *  PlayStation, "B" on Nintendo). Glyph sets map position to the printed label. */
typedef enum fgp_button {
    FGP_BTN_SOUTH,
    FGP_BTN_EAST,
    FGP_BTN_WEST,
    FGP_BTN_NORTH,
    FGP_BTN_BACK, /* View / Select / Share / Minus */
    FGP_BTN_GUIDE,
    FGP_BTN_START, /* Menu / Options / Plus */
    FGP_BTN_LSTICK,
    FGP_BTN_RSTICK,
    FGP_BTN_LSHOULDER,
    FGP_BTN_RSHOULDER,
    FGP_BTN_DPAD_UP,
    FGP_BTN_DPAD_DOWN,
    FGP_BTN_DPAD_LEFT,
    FGP_BTN_DPAD_RIGHT,
    FGP_BTN_MISC1, /* Share / capture / mute */
    FGP_BTN_PADDLE_L4,
    FGP_BTN_PADDLE_R4,
    FGP_BTN_PADDLE_L5,
    FGP_BTN_PADDLE_R5,
    FGP_BTN_TOUCHPAD,
    FGP_BTN_COUNT /* <= 32: fgp_device_state.buttons is a bit set */
} fgp_button;

/** Axes. Sticks are -1..1 with +x right and +y DOWN; triggers are 0..1. Raw values: deadzones
 *  and curves are applied by the library (tunables), not by backends. */
typedef enum fgp_axis {
    FGP_AXIS_LX,
    FGP_AXIS_LY,
    FGP_AXIS_RX,
    FGP_AXIS_RY,
    FGP_AXIS_LT,
    FGP_AXIS_RT,
    FGP_AXIS_COUNT
} fgp_axis;

/** Controller family; selects the glyph set. */
typedef enum fgp_family {
    FGP_FAMILY_GENERIC,
    FGP_FAMILY_XBOX,
    FGP_FAMILY_PLAYSTATION,
    FGP_FAMILY_NINTENDO,
    FGP_FAMILY_STEAMDECK,
    FGP_FAMILY_STEAM_CONTROLLER,
    FGP_FAMILY_COUNT
} fgp_family;

/** fgp_device_state.caps bits. */
enum { FGP_CAP_PADDLES = 1u << 0, FGP_CAP_TOUCHPAD = 1u << 1, FGP_CAP_RUMBLE = 1u << 2 };

/** Number of device slots accepted by fgp_feed_device (0 .. FGP_MAX_DEVICE_SLOTS-1). All slots
 *  are merged into one input state (single player). */
#define FGP_MAX_DEVICE_SLOTS 8

/** One pad's raw state, fed once per poll. Set struct_size = sizeof(fgp_device_state). */
typedef struct fgp_device_state {
    uint32_t struct_size;
    uint32_t connected;             /* 0 = slot empty / unplugged (releases everything it held) */
    uint32_t buttons;               /* bit i set = fgp_button i down */
    float axes[FGP_AXIS_COUNT];     /* see fgp_axis */
    int32_t family;                 /* fgp_family */
    uint16_t vendor_id, product_id; /* USB ids, 0 if unknown */
    uint32_t caps;                  /* FGP_CAP_* */
} fgp_device_state;

/* ============================================================================================ */
/* Host state, pulled once per fgp_tick via host->get_state                                     */
/* ============================================================================================ */

/** Engine cursor modes (fgp_host_state.cursor_mode, set_engine_cursor). */
typedef enum fgp_cursor_mode {
    FGP_CURSOR_ARROW = 0,     /* UI arrow */
    FGP_CURSOR_MOVE = 1,      /* hex cursor (shows AP in combat) */
    FGP_CURSOR_CROSSHAIR = 2, /* attack */
    FGP_CURSOR_USE = 3,       /* use item / skill on */
    FGP_CURSOR_OTHER = 4      /* any other engine mode (reported only) */
} fgp_cursor_mode;

/** fgp_host_state.player_flags bits. */
enum {
    /* the player is walking or running: set for the whole move, including between the steps of
     * its path. The pixel camera (camera.scroll_px) takes "at rest" from this, the player tile
     * and the combat destination tile; without it a walk within one tile looks like rest. */
    FGP_PF_MOVING = 1u << 0,
    FGP_PF_RUNNING = 1u << 1,
    FGP_PF_SNEAKING = 1u << 2,
    /* the pad may ask for a run. Clear while a run request would end sneaking (Fallout:
     * sneaking without Silent Running). Rules the host applies to the run request itself
     * (overloaded, crippled leg: it walks) need not clear it. */
    FGP_PF_CAN_RUN = 1u << 3,
    FGP_PF_KNOCKED_DOWN = 1u << 4
};

/** Snapshot of the engine, filled by host->get_state. Before the call the library zeroes it,
 *  sets struct_size and pre-fills every field documented "-1 = unknown" with -1, so a host that
 *  does not know a value can leave it untouched. */
typedef struct fgp_host_state {
    uint32_t struct_size;
    int32_t screen_w, screen_h;  /* logical size */
    fgp_rect output_viewport;    /* where the logical image sits in the output, output px */
    int32_t output_w, output_h;  /* output px; margins = output minus viewport */
    float output_scale;          /* output px per logical px (0 = unknown, treated as 1) */
    uint64_t conditions;         /* adapter bits, named via fgp_register_condition */
    const char *screen_tag;      /* innermost GamepadScreenScope tag, or NULL */
    int32_t cursor_x, cursor_y;  /* engine cursor hotspot, logical */
    uint32_t cursor_hidden;      /* engine cursor not drawn */
    int32_t cursor_mode;         /* fgp_cursor_mode */
    uint32_t map_generation;     /* bump on map load, elevation change, game load */
    uint32_t overlay_suppressed; /* movies, fades, slides: draw nothing */
    /* world; valid while the hex map is active */
    int32_t player_tile;         /* -1 = outside the hex map */
    int32_t player_x, player_y;  /* player hot point on screen, logical */
    uint32_t player_flags;       /* FGP_PF_* */
    int32_t ap, ap_max;          /* -1 = outside combat */
    int32_t camera_center_tile;  /* -1 = unknown */
    uint32_t palette_generation; /* bump when the game palette changes (text raster cache key) */
    /* API 6 */
    int32_t map_offset_x, map_offset_y; /* view's offset from the host grid position for
                                           camera_center_tile, px; every world point is drawn at
                                           grid + offset; 0 = none. A view that sits on a grid
                                           position must report 0 (the centre tile is that
                                           position's), see FGP_CMD_SCROLL_PX */
} fgp_host_state;

/* ============================================================================================ */
/* UI enumeration (host->enum_windows / enum_elements)                                          */
/* ============================================================================================ */

/** fgp_ui_window.flags bits. */
enum { FGP_WIN_MODAL = 1u << 0, FGP_WIN_HIDDEN = 1u << 1, FGP_WIN_TRANSPARENT = 1u << 2 };

/** fgp_ui_element.flags bits. */
enum {
    FGP_EL_DISABLED = 1u << 0,
    FGP_EL_CHECKABLE = 1u << 1,
    FGP_EL_CHECKED = 1u << 2,
    FGP_EL_RADIO = 1u << 3,
    FGP_EL_TRANSPARENT = 1u << 4,
    FGP_EL_RIGHT_CLICK = 1u << 5,
    FGP_EL_HOVERED = 1u << 6 /* the engine currently treats the pointer as over it */
};

/** A top-level engine window. Enumerated top-most first. */
typedef struct fgp_ui_window {
    int32_t window_id;
    uint32_t flags;  /* FGP_WIN_* */
    fgp_rect rect;   /* logical */
    int32_t z;       /* 0 = top-most */
    const char *tag; /* adapter tag for known windows ("ifacebar", ...), else NULL */
} fgp_ui_window;

/** A button (GNW button) inside a window. Event codes are -1 when absent. */
typedef struct fgp_ui_element {
    int32_t window_id, element_id;
    fgp_rect rect; /* absolute logical */
    int32_t code_enter, code_exit, code_down, code_up, code_rdown, code_rup;
    uint32_t flags; /* FGP_EL_* */
} fgp_ui_element;

/* ============================================================================================ */
/* World objects, targets, tiles, paths                                                         */
/* ============================================================================================ */

/** fgp_object.kind values. */
enum {
    FGP_OBJ_CRITTER = 1,
    FGP_OBJ_ITEM,
    FGP_OBJ_CONTAINER,
    FGP_OBJ_DOOR,
    FGP_OBJ_SCENERY_USABLE,
    FGP_OBJ_EXIT_GRID,
    FGP_OBJ_PLAYER
};

/** fgp_object.flags bits. */
enum {
    FGP_OF_HOSTILE = 1u << 0,
    FGP_OF_DEAD = 1u << 1,
    FGP_OF_KNOCKED_OUT = 1u << 2,
    FGP_OF_PARTY = 1u << 3,
    FGP_OF_HAS_LOOT = 1u << 4,
    FGP_OF_LOCKED = 1u << 5,
    FGP_OF_IN_LOS = 1u << 6,
    FGP_OF_ON_SCREEN = 1u << 7,
    FGP_OF_CAN_TALK = 1u << 8,
    FGP_OF_IN_RANGE = 1u << 9,
    FGP_OF_NEUTRAL = 1u << 10,
    FGP_OF_HAS_DEFAULT_ACTION = 1u << 11,
    FGP_OF_SCRIPTED = 1u << 12 /* scenery reported only for FGP_Q_SCRIPTED (use-on targets) */
};

/** enum_objects filter bits. */
enum {
    FGP_Q_CRITTERS = 1u << 0,
    FGP_Q_HOSTILES = 1u << 1,
    FGP_Q_LOOT = 1u << 2,
    FGP_Q_DOORS = 1u << 3,
    FGP_Q_USABLE = 1u << 4,
    FGP_Q_GROUND_ITEMS = 1u << 5,
    FGP_Q_EXITS = 1u << 6,
    FGP_Q_SELF = 1u << 7,
    /* scenery with a script but no use of its own (kind FGP_OBJ_SCENERY_USABLE, flag
       FGP_OF_SCRIPTED, no default action): an item may still be used on it (UX §4.5) */
    FGP_Q_SCRIPTED = 1u << 8,
    FGP_Q_INTERACTABLE = 0x7F,
    FGP_Q_ONSCREEN_ONLY = 1u << 16
};

/** set_object_highlight styles. The adapter picks colours (hostile / neutral / party) from the
 *  object itself; the library only says how prominent the outline is. */
enum {
    FGP_HL_NONE = 0,  /* clear */
    FGP_HL_FOCUS = 1, /* the one focused object: full outline */
    FGP_HL_FAINT = 2  /* Survey, candidates in play while stepping or cycling */
};

typedef struct fgp_object {
    fgp_handle handle;
    uint32_t kind;        /* FGP_OBJ_* */
    uint32_t flags;       /* FGP_OF_* */
    fgp_rect sprite_rect; /* absolute logical */
    int32_t hot_x, hot_y; /* a visible pixel the engine's hit test accepts (focus angle) */
    int32_t tile;         /* -1 = not on the hex map */
    int32_t hex_distance; /* from the player */
    char name[48];        /* game-localised display name */
} fgp_object;

typedef struct fgp_target_info {
    char name[64];
    int32_t hit_chance; /* percent; -1 = unknown */
    int32_t ap_cost, ap_have, in_range, blocked;
    char verb[24]; /* default action verb for the "A <verb>" hint */
} fgp_target_info;

typedef struct fgp_tile_info {
    int32_t valid;
    int32_t x, y;             /* tile centre on screen, logical */
    int32_t walkable;         /* not blocked for the player */
    int32_t in_scroll_bounds; /* inside the area the camera can scroll to (walk clamp) */
    fgp_handle occupant;      /* top interactable on the tile, or FGP_HANDLE_NONE */
} fgp_tile_info;

#define FGP_PATH_MAX_TILES 64

typedef struct fgp_path {
    int32_t reachable;
    int32_t length;                    /* hexes, full length even when tiles[] is truncated */
    int32_t ap_cost;                   /* -1 outside combat */
    int32_t tiles[FGP_PATH_MAX_TILES]; /* the engine pathfinder's own path, from the player;
                                          tiles[0] = first hex stepped onto (not the start) */
    int32_t tile_count;                /* <= FGP_PATH_MAX_TILES */
} fgp_path;

/* ============================================================================================ */
/* World map, radial items                                                                      */
/* ============================================================================================ */

typedef struct fgp_worldmap_info {
    int32_t active, traveling;
    fgp_rect view_screen;                 /* on-screen viewport, logical */
    int32_t view_origin_x, view_origin_y; /* world coords at the view's top-left */
    int32_t world_w, world_h;
    int32_t party_x, party_y; /* world coords */
} fgp_worldmap_info;

/** fgp_map_point.flags bits. */
enum {
    FGP_MP_VISITED = 1u << 0,
    FGP_MP_CURRENT = 1u << 1 /* the party is here */
};

/** A known world-map location. x, y in world coords. */
typedef struct fgp_map_point {
    int32_t id, x, y;
    char name[48];
    uint32_t flags; /* FGP_MP_* */
} fgp_map_point;

/** fgp_radial_item.slot: which verb the entry is. The library places each verb into a wheel
 *  direction by data (data/wheels/object.json), so the same verb is always in the same place.
 *  At most one entry per verb; a verb the object does not offer is simply not reported (the
 *  library shows its direction dimmed). */
enum {
    FGP_RADIAL_DEFAULT = 0, /* the default action (Use / Talk / Pick up / Open); label names it */
    FGP_RADIAL_USE_ITEM_ON = 1,  /* the host opens its item picker for this target */
    FGP_RADIAL_USE_SKILL_ON = 2, /* the host opens its skill list for this target */
    FGP_RADIAL_LOOK = 3,
    FGP_RADIAL_PUSH = 4,
    FGP_RADIAL_ROTATE = 5,
    FGP_RADIAL_APPROACH = 6, /* walk next to it (combat) */
    FGP_RADIAL_EXTRA = 7     /* any other engine or mod verb (e.g. a second "Use" on a talker) */
};

/** One entry of an object's action radial (query_object_actions). */
typedef struct fgp_radial_item {
    int32_t slot; /* FGP_RADIAL_* verb */
    char label[48];
    int32_t icon;         /* for fetch_icon; -1 = none */
    int32_t command, arg; /* passed back in FGP_CMD_RADIAL_PICK */
    uint32_t enabled;     /* 0 = shown dimmed */
} fgp_radial_item;

/* ============================================================================================ */
/* Commands: queued by the library, run by the host only inside fgp_safe_point                  */
/* ============================================================================================ */

typedef enum fgp_command_type {
    FGP_CMD_HOST_ACTION = 1, /* arg = id from resolve_action */
    FGP_CMD_INTERACT,        /* target: its default action */
    FGP_CMD_LOOK,            /* target */
    FGP_CMD_ATTACK,          /* target; arg 1 = aimed (host opens the native body-part screen);
                                arg2 1 = the target is not hostile: ask "Attack <name>?" first */
    FGP_CMD_ATTACK_TILE,     /* arg = tile (only if the host reports tile attacks legal) */
    FGP_CMD_USE_SKILL_ON,    /* target, arg = skill; arg -1 = the skill the engine's use cursor
                                waits with (targeting.use), applied as its own click would */
    FGP_CMD_USE_ITEM_ON,     /* target, arg = item ref; arg -1 = the active item the engine's
                                use cursor waits with (targeting.use) */
    FGP_CMD_MOVE_TO_TILE,    /* arg = tile, arg2 = FGP_MOVE_* bits; same native path as a move
                                click */
    FGP_CMD_STOP_MOVE,       /* stop at the next hex; performed at the FGP_PHASE_WORLDMAP safe
                                point it means "stop travelling" (the party stays where it is) */
    FGP_CMD_SCROLL_MAP,      /* arg = dx, arg2 = dy tile steps (respects scroll limits) */
    FGP_CMD_CENTER_ON,       /* arg = tile (-1 = player) */
    FGP_CMD_WORLDMAP_TRAVEL, /* arg, arg2 = world coords; the same as a map click there: travel,
                                or, within the map's click radius of the party, enter the
                                location the party is on */
    FGP_CMD_WORLDMAP_SCROLL, /* arg, arg2 = px */
    FGP_CMD_RADIAL_PICK,     /* target; arg = item command, arg2 = item arg (as reported by
                                query_object_actions for that target) */
    FGP_CMD_SCROLL_PX        /* arg = dx, arg2 = dy screen px; the host may take less at scroll
                                limits; 0 = nothing moved (API 6). Host contract below */
} fgp_command_type;

/* FGP_CMD_SCROLL_PX host contract (API version 6; offered with query_int "camera.scroll_px" = 1).
 * The library's px camera assumes:
 * - The grid is the camera's whole-step geometry: one FGP_CMD_SCROLL_MAP step is 32 px in x and
 *   24 px in y, and grid positions (the views a whole-step scroll can produce) lie that far
 *   apart. At rest the camera settles the view onto one by moving it by map_offset plus whole
 *   steps.
 * - The move is applied synchronously inside perform(): when perform returns, the view has moved
 *   by what the host took, and the next fgp_host_state (camera_center_tile, map_offset_x/y,
 *   player_x/y) shows it.
 * - A view resting exactly on a grid position reports map_offset 0 on both axes, with
 *   camera_center_tile that position's tile. Otherwise a later native whole-step scroll (mouse,
 *   keyboard) starts from the wrong centre and the view jumps by a step.
 * - Positive x moves the view right, positive y down (as FGP_CMD_SCROLL_MAP); a move clamped on
 *   one axis that moved the other is not a refusal (returns 1).
 * - FGP_PF_MOVING is set for the whole walk (see query_int "camera.scroll_px"). */

/* FGP_CMD_MOVE_TO_TILE arg2 bits (API version 3; before that arg2 was 1 = run, which is
 * FGP_MOVE_RUN). FGP_MOVE_SEAMLESS: the move replaces a running move of the pad's own, and the
 * host may continue the running walk cycle into it (no standing frame, no restart at frame 0)
 * instead of the native stop-then-start. Walk or run, AP and the path stay the host's own. Sent
 * only when the host answers query_int "move.seamless" with 1 (walk.seamless); a host that does
 * not answer never sees the bit.
 * FGP_MOVE_RUN_REPEAT (API version 5): set only with FGP_MOVE_RUN, on a run request that repeats
 * the previous run request of the same stick engagement (a re-issue while the stick still asks
 * for a run). It is not a new run click: the host may skip the notices a run click gives once per
 * click (Fallout's "You are overloaded."). Walk or run is still the host's decision. Hosts that do
 * not know the bit ignore it. */
enum { FGP_MOVE_RUN = 1u << 0, FGP_MOVE_SEAMLESS = 1u << 1, FGP_MOVE_RUN_REPEAT = 1u << 2 };

/** Game phases. fgp_safe_point takes one value; fgp_command.phases is a mask of them.
 *  FGP_PHASE_COMBAT_WAIT (F1, API version 4): the other combatants' turns. A host that ticks the
 *  library while they act (fallout2-ce: its animation wait loop _combat_turn_run, never inside the
 *  player's input loop) calls fgp_safe_point with it after that tick. The engine reads no player
 *  input then, so the library gives this bit only to FGP_CMD_SCROLL_MAP (the engine's own map
 *  edge scroll still works in an enemy turn) and drops every other command queued meanwhile
 *  instead of running it on the player's next turn. A host that never ticks there never sees it. */
typedef enum fgp_phase {
    FGP_PHASE_WORLD = 1,
    FGP_PHASE_COMBAT_TURN = 2,
    FGP_PHASE_WORLDMAP = 4,
    FGP_PHASE_COMBAT_WAIT = 8
} fgp_phase;

typedef struct fgp_command {
    uint32_t struct_size;
    int32_t type; /* fgp_command_type */
    fgp_handle target;
    int32_t arg, arg2;
    uint32_t phases;         /* fgp_phase mask the command may run in */
    uint32_t map_generation; /* the generation it was issued in; the library drops stale ones */
} fgp_command;

/* ============================================================================================ */
/* Host vtable                                                                                  */
/* ============================================================================================ */

/*
 * Return conventions for callbacks:
 *   - "1/0": 1 = success / known, 0 = unavailable / unknown / invalid now. Negative = error.
 *   - enum_*: the TOTAL number of entries available (>= 0); at most `cap` are written. When the
 *     result exceeds cap, the library may call again with a larger buffer. Negative = error.
 *   - "key" / "action" ids: -1 = unknown name.
 * Optional callbacks may be NULL; the features that need them disable themselves (and the
 * library logs once which feature was disabled).
 */
typedef struct fgp_host {
    uint32_t struct_size; /* sizeof(fgp_host); see fgp_host_defaults() */
    void *user;           /* passed to every callback */

    /* ---- required (fgp_create fails if any is NULL) ---- */
    void (*get_state)(void *u, fgp_host_state *out);
    /** Name -> engine logical key ("escape", "i", "arrow_up", ...). -1 = unknown. */
    int32_t (*resolve_key)(void *u, const char *name);
    /** Name -> host action id for FGP_CMD_HOST_ACTION ("inventory", "reload", ...). -1 = unknown.
     */
    int32_t (*resolve_action)(void *u, const char *name);
    /** Logical key into the engine's input queue; must work while unfocused. */
    void (*inject_key)(void *u, int32_t key, int32_t down);
    /** Run a command. Called only from fgp_safe_point. 1 = done, 0 = refused / impossible now. */
    int (*perform)(void *u, const fgp_command *cmd);
    /** One log line, no trailing newline. level = fgp_log_level. */
    void (*log)(void *u, int level, const char *msg);

    /* ---- named queries (data files reference these names; 1/0) ---- */
    /** "saves.exist", "elevator.floor", "editor.unspent", "combat.can_end" (hold Y ends combat
     *  rather than the turn), "combat.tile_attack_legal" (the "Ground" target), "prefs.running"
     *  (the game's Preferences > Running, 1/0; walk.run_source = game_pref), ...
     *  Measurement only (harness trace, T1.1; not answered off the hex map): "player.pose" (0
     *  stand, 1 walk, 2 run, 3 other), "player.anim" (the fid's animation code), "player.frame"
     *  (the sprite's frame); "frames.presented" (presents so far, a counter of the host's).
     *  "move.seamless" (1: FGP_CMD_MOVE_TO_TILE understands FGP_MOVE_SEAMLESS, API version 3).
     *  "camera.scroll_px" (1: FGP_CMD_SCROLL_PX is supported and fgp_host_state.map_offset_x/y
     *  are reported, API version 6). Such a host should set FGP_PF_MOVING for the whole walk:
     *  the camera settles the view onto the grid at rest, and without the flag rest falls back
     *  to the player tile alone. */
    int (*query_int)(void *u, const char *name, int32_t arg, int32_t *out);
    /** "attack_mode.name", ... Writes at most cap bytes including the NUL. */
    int (*query_text)(void *u, const char *name, int32_t arg, char *out, int32_t cap);
    /** "combat.last_target" (the player's last attack target), ... */
    int (*query_handle)(void *u, const char *name, fgp_handle *out);

    /* ---- UI (enum_*) ---- */
    int (*enum_windows)(void *u, fgp_ui_window *out, int cap);
    int (*enum_elements)(void *u, int32_t window_id, fgp_ui_element *out, int cap);

    /* ---- world (features self-disable when NULL) ---- */
    int (*enum_objects)(void *u, uint32_t filter, fgp_object *out, int cap); /* FGP_Q_* */
    int (*query_object)(void *u, fgp_handle h, fgp_object *out); /* 0 = handle stale now */
    int (*query_target)(void *u, fgp_handle h, fgp_target_info *out);
    int (*query_object_actions)(void *u, fgp_handle h, fgp_radial_item *out, int cap); /* enum */
    int (*query_tile)(void *u, int32_t tile, fgp_tile_info *out);
    /** Screen -> tile, ignoring view bounds. -1 = none. */
    int32_t (*screen_to_tile)(void *u, int32_t x, int32_t y);
    /** Player -> tile with the engine pathfinder. 1 = filled (check out->reachable). */
    int (*query_path)(void *u, int32_t to_tile, fgp_path *out);
    /** Native outline; style FGP_HL_*, FGP_HL_NONE clears. */
    void (*set_object_highlight)(void *u, fgp_handle h, int32_t style);
    /** Show/hide the engine cursor and set its mode (fgp_cursor_mode). */
    void (*set_engine_cursor)(void *u, int32_t visible, int32_t mode);
    int (*query_worldmap)(void *u, fgp_worldmap_info *out);
    int (*enum_map_points)(void *u, fgp_map_point *out, int cap);

    /* ---- presentation ---- */
    /** Engine font -> RGBA8 pixels (R,G,B,A bytes, w*h*4, no padding). font 0 = the default
     *  interface font. *rgba_px is released with free_buffer. */
    int (*rasterize_text)(void *u, const char *utf8, int32_t font, uint32_t rgba, void **rgba_px,
                          int32_t *w, int32_t *h);
    /** Action-menu icon (fgp_radial_item.icon) -> RGBA8 pixels; released with free_buffer. */
    int (*fetch_icon)(void *u, int32_t icon, void **rgba_px, int32_t *w, int32_t *h);
    /** Releases any buffer the host returned: pixels, read_file data, dump_host_json text. */
    void (*free_buffer)(void *u, void *p);
    void (*warp_os_cursor)(void *u, int32_t x, int32_t y);
    /** lo/hi motor strength 0..1. */
    void (*rumble)(void *u, float lo, float hi, uint32_t ms);

    /* ---- files (paths are UTF-8; relative paths are relative to fgp_init.user_dir) ---- */
    /** 1 = read (*data released with free_buffer), 0 = missing. */
    int (*read_file)(void *u, const char *path, char **data, size_t *len);
    int (*write_file)(void *u, const char *path, const char *data, size_t len); /* 1/0 */
    /** Modification time in any monotonic unit; -1 = missing. Used for hot reload. */
    int64_t (*file_mtime)(void *u, const char *path);

    /* ---- harness (may be NULL in non-dev adapters) ---- */
    /** Request a PNG of the next presented frame; composited = after the overlay. 1 = queued. */
    int (*capture_frame)(void *u, const char *png_path, int32_t composited);
    /** Engine-side state as JSON; *json released with free_buffer. 1/0. */
    int (*dump_host_json)(void *u, char **json);
    /** Quit the game with this process exit code (0 pass, 1 fail, 2 script error, 3 timeout). */
    void (*request_exit)(void *u, int32_t code);
    /** Pick drill: while on, perform() only logs and does nothing in the game. */
    void (*intercept_actions)(void *u, int32_t on);
} fgp_host;

/* ============================================================================================ */
/* Lifecycle                                                                                    */
/* ============================================================================================ */

/** fgp_init.flags bits. */
enum {
    FGP_IF_TELEMETRY = 1u << 0,            /* write opt-in local telemetry (UX §8.1) */
    FGP_IF_HARNESS_EXIT = 1u << 1,         /* the harness calls request_exit when a script ends */
    FGP_IF_DISABLE_REAL_DEVICES = 1u << 2, /* ignore fgp_feed_device (script device only) */
    FGP_IF_NO_EMBEDDED_DATA = 1u << 3      /* skip the embedded default data layer */
};

typedef struct fgp_init {
    uint32_t struct_size; /* sizeof(fgp_init) */
    uint32_t api_version; /* FGP_API_VERSION as compiled by the adopter */
    const char *profile;  /* "fo2" | "fo1in2" | "fo1ce"; NULL = no profile layer */
    const char *user_dir; /* fallout-gamepad.json, -tuning.json, telemetry, reports; NULL = none */
    const char *script_path; /* harness script (FGP_SCRIPT); NULL = no harness */
    const char *dump_dir;    /* harness output (FGP_DUMP_DIR); NULL = none */
    uint32_t flags;          /* FGP_IF_* */
} fgp_init;

/** Zero *h and set struct_size. Fill in the callbacks afterwards. */
static inline void fgp_host_defaults(fgp_host *h) {
    memset(h, 0, sizeof(*h));
    h->struct_size = (uint32_t)sizeof(*h);
}

/** Zero *i and set struct_size and api_version. */
static inline void fgp_init_defaults(fgp_init *i) {
    memset(i, 0, sizeof(*i));
    i->struct_size = (uint32_t)sizeof(*i);
    i->api_version = FGP_API_VERSION;
}

/** The FGP_API_VERSION the library was built with. */
uint32_t fgp_api_version(void);

/**
 * Create a context. Fails (returns NULL) when host or init is NULL, a struct_size is too small,
 * init->api_version is 0 or newer than the library, a required callback is NULL, or memory runs
 * out, or a module fails to initialise. The reason is then available from fgp_last_error(NULL)
 * on the same thread and is also sent to host->log when that callback is set.
 */
fgp_ctx *fgp_create(const fgp_host *host, const fgp_init *init);

/** Destroy a context: stops modules, writes the session report, frees everything. NULL is a
 *  no-op. Must not be called from inside a callback. */
void fgp_destroy(fgp_ctx *ctx);

/**
 * Name a condition bit of fgp_host_state.conditions so data files can refer to it ("combat",
 * "dialog", ...). `bit` is a mask with exactly one bit set. Names: 1-63 chars of [a-z0-9_.].
 * Re-registering the same name with the same bit is a no-op; reusing a name or a bit otherwise
 * fails with FGP_E_INVALID_ARG. Only allowed before the first fgp_tick (FGP_E_STATE after).
 */
int fgp_register_condition(fgp_ctx *ctx, const char *name, uint64_t bit);

/**
 * Add a JSON document to the mod-data layer (between the profile and the user files). `origin`
 * names it in error messages (e.g. a file path). JSON syntax errors fail immediately with
 * FGP_E_PARSE; name resolution happens at the first fgp_tick (or immediately afterwards).
 */
int fgp_load_data(fgp_ctx *ctx, const char *json, size_t len, const char *origin);

/**
 * Last error message for ctx. Never NULL ("" when nothing failed yet). Successful calls do not
 * clear it. With ctx == NULL: why the most recent fgp_create() on the calling thread failed
 * ("" if it succeeded).
 */
const char *fgp_last_error(fgp_ctx *ctx);

/* ============================================================================================ */
/* Per poll                                                                                     */
/* ============================================================================================ */

/** Feed one pad's state. slot is 0..FGP_MAX_DEVICE_SLOTS-1; NULL st = slot disconnected.
 *  Ignored while FGP_IF_DISABLE_REAL_DEVICES is set. */
void fgp_feed_device(fgp_ctx *ctx, int slot, const fgp_device_state *st);

/** Non-pad events the library must know about (arbitration, release-all, OSK). */
typedef enum fgp_notify_kind {
    FGP_N_MOUSE_MOTION = 1, /* a = motion magnitude in output px */
    FGP_N_MOUSE_BUTTON,     /* a = button (1 left, 2 right, 3 middle) */
    FGP_N_KEYBOARD,         /* a = unused (send 0); only "a key was pressed" is used */
    FGP_N_TOUCH,
    FGP_N_FOCUS_LOST, /* window lost focus: release everything */
    FGP_N_FOCUS_GAINED,
    FGP_N_TEXT_INPUT_BEGIN, /* a = max length, rect = field (logical) */
    FGP_N_TEXT_INPUT_END,
    FGP_N_MAP_CHANGED,
    /* Combat turn boundaries (B3, API version 2). The library ticks only from the engine's input
     * poll, and in combat that poll runs only on the player's turn, so no tick ever sees the other
     * combatants' turns. Send these from the combat turn loop: BEGIN right before the player's
     * turn takes input, END right after it stops. a = unused (send 0). The library treats the
     * next combat.turn tick as a turn start (camera recentre, automatic focus re-pick) and
     * drops what ends with the turn (a destination left shown). Nothing else changes; a host
     * that sends neither keeps the old behaviour. A host that also ticks during the other turns
     * (FGP_PHASE_COMBAT_WAIT) still sends both: a turn whose combatants never animate gets no
     * tick. */
    FGP_N_PLAYER_TURN_BEGIN,
    FGP_N_PLAYER_TURN_END
} fgp_notify_kind;

/** kind is an fgp_notify_kind (passed as int32_t so out-of-range values are well-defined and
 *  can be rejected; unknown kinds are logged and ignored). rect may be NULL. */
void fgp_notify(fgp_ctx *ctx, int32_t kind, int32_t a, const fgp_rect *rect);

/** Advance the library: pull host state, run the input pipeline, build the draw list.
 *  now_us is monotonic microseconds and must not decrease. */
void fgp_tick(fgp_ctx *ctx, uint64_t now_us);

/** fgp_pointer.buttons bits. */
enum { FGP_PTR_LEFT = 1u << 0, FGP_PTR_RIGHT = 1u << 1 };

/** Where the library wants the engine pointer. owned = 0: leave the engine's own mouse alone
 *  (mouse mode, or nothing to place); the other fields are then meaningless. */
typedef struct fgp_pointer {
    uint32_t struct_size; /* set by the caller */
    uint32_t owned;
    int32_t x, y;     /* logical */
    uint32_t buttons; /* FGP_PTR_* held */
    int32_t wheel_x, wheel_y;
} fgp_pointer;

void fgp_get_pointer(fgp_ctx *ctx, fgp_pointer *out);

/** Run queued commands whose phases include `phase` (calls host->perform). phase is exactly one
 *  fgp_phase value; anything else is logged and ignored. At FGP_PHASE_COMBAT_WAIT, queued
 *  commands without that bit are dropped rather than kept. */
void fgp_safe_point(fgp_ctx *ctx, int32_t phase);

/* ============================================================================================ */
/* Overlay draw list                                                                            */
/* ============================================================================================ */

/*
 * Ops (all coordinates in the cmd's `space`):
 *   RECT_FILL, RECT_OUTLINE  rect; thickness for outlines
 *   LINE                     from (rect.x, rect.y) to (rect.x + rect.w, rect.y + rect.h)
 *   POLYLINE                 fgp_draw_list.points[a0 .. a0 + a1 - 1]
 *   HEX_OUTLINE              Fallout's pointy-top tile hexagon inscribed in rect
 *   ARC                      ring inscribed in rect; a0 = start, a1 = sweep, millidegrees,
 *                            clockwise from 12 o'clock (hold progress)
 *   GLYPH, IMAGE             image image_id, source rect src, drawn into rect; GLYPH is tinted
 *                            with rgba, IMAGE is drawn as is
 *   CLIP_PUSH, CLIP_POP      clip stack; CLIP_PUSH intersects rect with the current clip
 * rgba is 0xRRGGBBAA, straight (not premultiplied) alpha.
 */
typedef enum fgp_draw_op {
    FGP_DRAW_RECT_FILL,
    FGP_DRAW_RECT_OUTLINE,
    FGP_DRAW_LINE,
    FGP_DRAW_POLYLINE,
    FGP_DRAW_HEX_OUTLINE,
    FGP_DRAW_ARC,
    FGP_DRAW_GLYPH,
    FGP_DRAW_IMAGE,
    FGP_DRAW_CLIP_PUSH,
    FGP_DRAW_CLIP_POP
} fgp_draw_op;

/** fgp_draw_cmd.space values. */
enum {
    FGP_SPACE_LOGICAL = 0, /* engine logical px */
    FGP_SPACE_OUTPUT = 1   /* output px; may use letterbox margins (margin rail) */
};

typedef struct fgp_draw_cmd {
    int32_t op;    /* fgp_draw_op */
    int32_t space; /* FGP_SPACE_* */
    fgp_rect rect;
    uint32_t rgba;
    int32_t thickness;
    int32_t image_id;
    int32_t a0, a1;
    fgp_rect src;
} fgp_draw_cmd;

/** An RGBA8 image the draw list references. generation changes whenever the pixels change, so
 *  renderers can cache textures by (id, generation). */
typedef struct fgp_image_info {
    int32_t id, w, h;
    int32_t generation;
    const void *rgba; /* w*h*4 bytes, owned by the context */
} fgp_image_info;

/** Valid until the next fgp_tick or fgp_destroy. `generation` changes whenever the content
 *  differs from the previous list (hosts force a present on change). */
typedef struct fgp_draw_list {
    uint32_t struct_size;
    uint32_t generation;
    const fgp_draw_cmd *cmds;
    int32_t cmd_count;
    const fgp_image_info *images;
    int32_t image_count;
    const fgp_point *points;
    int32_t point_count;
    uint32_t cmd_stride;   /* sizeof(fgp_draw_cmd) as built into the library */
    uint32_t image_stride; /* sizeof(fgp_image_info) as built into the library */
} fgp_draw_list;

/** Never NULL for a valid ctx (an empty list when there is nothing to draw). */
const fgp_draw_list *fgp_get_draw_list(fgp_ctx *ctx);

/* ============================================================================================ */
/* Tuning, events, debug, harness                                                               */
/* ============================================================================================ */

/** Set a tunable (clamped to its range; clamping is logged). FGP_E_NOT_FOUND for unknown keys. */
int fgp_tunable_set(fgp_ctx *ctx, const char *key, double value);
int fgp_tunable_get(fgp_ctx *ctx, const char *key, double *value);
/** Apply a named preset (data/presets/<name>.json). */
int fgp_preset_apply(fgp_ctx *ctx, const char *name);

/** Receives one JSON object per library event (nav.bump, pick, toast, ...). event_json is only
 *  valid during the call. Called synchronously from library calls on the ctx's thread. */
typedef void (*fgp_event_sink)(void *user, const char *event_json);
/** NULL sink disables events. */
void fgp_set_event_sink(fgp_ctx *ctx, fgp_event_sink sink, void *user);

/** Full library state as JSON (context chain, focus, picker, tunables, ...); fgp_free() it. */
int fgp_debug_state_json(fgp_ctx *ctx, char **json);
/** Current screen as a snapshot fixture (data/schema/snapshot.schema.json); fgp_free() it. */
int fgp_debug_dump_screen(fgp_ctx *ctx, char **json);
/** Candidates, player and positions ("fgp-scene" v1, data/schema/scene.schema.json): the
 *  choose-audit fixture; fgp_free() it. */
int fgp_debug_dump_scene(fgp_ctx *ctx, char **json);

/** fgp_debug_set_overlay flags. */
enum {
    FGP_DBG_FOCUS_GRAPH = 1u << 0, /* nodes and edges of the active graph */
    FGP_DBG_CANDIDATES = 1u << 1,  /* world candidates and their order */
    FGP_DBG_PATH = 1u << 2,        /* path queries, walk destinations */
    FGP_DBG_STATE_TEXT = 1u << 3   /* context chain and focus as text */
};
void fgp_debug_set_overlay(fgp_ctx *ctx, uint32_t flags);

/** 1 while a harness script runs on this context, else 0. */
int fgp_harness_running(fgp_ctx *ctx);

/** Free memory returned by the library. NULL is a no-op. */
void fgp_free(void *p);

#ifdef __cplusplus
}
#endif
#endif /* FALLOUT_GAMEPAD_H */
