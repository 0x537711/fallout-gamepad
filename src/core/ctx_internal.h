/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * Internal context and module registry. Not part of the public API.
 *
 * Adding a module (later tasks):
 *   1. In your module's .cc, define `extern const fgp::Module fgp_module_<name> = {...};`
 *      Every hook except `name` may be nullptr.
 *   2. Add one line `X(<name>)` to FGP_MODULE_LIST in src/core/ctx.cc, at its pipeline position.
 *   3. Reach your per-context state with fgp::module_state<T>(ctx, fgp_module_<name>), or give
 *      your module a typed accessor in its own header.
 *
 * Hook order: init and start run in list order; tick, notify, safe_point and reset run in list
 * order; shutdown runs in reverse list order. A module may rely on every module before it in
 * the list being initialised.
 */
#ifndef FGP_CORE_CTX_INTERNAL_H
#define FGP_CORE_CTX_INTERNAL_H

#include "fallout_gamepad/fallout_gamepad.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

struct cJSON;

namespace fgp {

using Ctx = ::fgp_ctx;

/** Why everything synthetic is being released (UX "Interrupts", architecture §3.2). */
enum class ResetReason {
    Explicit,       /* library-internal request */
    ContextChange,  /* context, screen-stack or modal change */
    FocusLost,      /* FGP_N_FOCUS_LOST */
    Disconnect,     /* a pad slot disconnected */
    TextInput,      /* FGP_N_TEXT_INPUT_BEGIN */
    MapChange,      /* FGP_N_MAP_CHANGED or a new map_generation */
    ScriptBoundary, /* harness script start or end */
    RecoveryChord,  /* View + Menu held */
    TurnBoundary    /* combat.turn <-> combat.wait with combat.release_on_turn_change on (F1) */
};

const char *reset_reason_name(ResetReason r);

struct Module {
    const char *name;
    /** Create per-context state in *state. Return false (after fgp::fail) to abort fgp_create;
     *  modules initialised before it are then shut down in reverse order. */
    bool (*init)(Ctx &ctx, void **state);
    /** Once, at the first fgp_tick, after the configuration phase (conditions registered). */
    void (*start)(Ctx &ctx, void *state);
    void (*tick)(Ctx &ctx, void *state, uint64_t now_us);
    void (*notify)(Ctx &ctx, void *state, fgp_notify_kind kind, int32_t a, const fgp_rect *rect);
    void (*safe_point)(Ctx &ctx, void *state, fgp_phase phase);
    /** Release-all: drop held synthetic input, cancel timers, suppress held buttons. */
    void (*reset)(Ctx &ctx, void *state, ResetReason why);
    /** Add this module's section to the state JSON (an object named after the module). */
    void (*dump_state)(Ctx &ctx, void *state, cJSON *obj);
    /** Free state. */
    void (*shutdown)(Ctx &ctx, void *state);
};

constexpr int kMaxModules = 64;
constexpr int kMaxConditions = 64;
constexpr int kConditionNameMax = 63;
constexpr int kLogTail = 32; /* log lines kept for the state JSON */

struct Condition {
    char name[kConditionNameMax + 1];
    uint64_t bit;
};

} // namespace fgp

struct fgp_ctx {
    /* host, copied; callbacks beyond the adopter's struct_size are NULL, so a plain NULL check
       tells whether the host provides one */
    fgp_host host;
    uint32_t host_struct_size;
    uint32_t api_version;

    /* init, copied */
    std::string profile, user_dir, script_path, dump_dir;
    uint32_t init_flags;

    /* modules */
    const fgp::Module *const *modules;
    void *module_states[fgp::kMaxModules];
    int module_count;

    /* conditions */
    fgp::Condition conditions[fgp::kMaxConditions];
    int condition_count;

    /* per tick */
    bool started;
    uint64_t tick_count;
    uint64_t now_us;
    fgp_host_state host_state; /* screen_tag points into screen_tag_storage */
    std::string screen_tag_storage;

    /* raw pad input, per slot (the device module merges it) */
    fgp_device_state devices[FGP_MAX_DEVICE_SLOTS];

    /* events, debug */
    fgp_event_sink event_sink;
    void *event_user;
    uint32_t debug_overlay;

    /* outputs: the pointer driver and the overlay fill these during tick; fgp_get_pointer and
       fgp_get_draw_list hand them out */
    fgp_pointer pointer;
    fgp_draw_list draw_list;

    /* SDL2 backend / renderer state (opaque to core; freed by fgp_sdl2_shutdown or fgp_destroy) */
    void *sdl2_state = nullptr;
    void (*sdl2_state_free)(void *) = nullptr;
    /* SDL2 overlay renderer counters for the state JSON ("render"; harness checks) */
    struct {
        uint32_t frames = 0;         /* fgp_sdl2_render_overlay calls */
        uint32_t resets = 0;         /* fgp_sdl2_render_reset calls */
        uint32_t uploads = 0;        /* textures created or re-uploaded */
        uint32_t images_drawn = 0;   /* image and glyph commands drawn by the last call */
        uint32_t image_failures = 0; /* image and glyph commands that drew nothing, in total */
        /* frame_check (T1.6): the runner sets `mark`; the next fgp_sdl2_render_overlay call
           records that frame's geometry in `marked` and clears it. Harness-only, draws nothing. */
        bool mark = false;
        struct FrameGeom {
            uint32_t frame = 0;             /* the `frames` value of the recorded frame */
            int32_t out_w = 0, out_h = 0;   /* renderer output size */
            int32_t log_w = 0, log_h = 0;   /* logical size (0 = none) */
            fgp_rect vp_out = {0, 0, 0, 0}; /* the logical viewport in output px */
            std::vector<fgp_rect> bounds;   /* output-px bounds of every overlay command drawn */
            bool valid = false;
        } marked;
    } sdl2_render;
    /* SDL2 backend (pads), same lifetime rule */
    void *sdl2_pads = nullptr;
    void (*sdl2_pads_free)(void *) = nullptr;

    /* errors */
    std::string last_error;

    /* the last fgp::kLogTail lines sent through fgp::logf / fgp::fail (state JSON "log_tail") */
    std::string log_tail[fgp::kLogTail];
    int log_tail_next = 0, log_tail_count = 0;
};

namespace fgp {

/** Create a context running exactly `modules` (nullptr-terminated). fgp_create uses the
 *  built-in list; tests pass their own. */
Ctx *create_with_modules(const fgp_host *host, const fgp_init *init, const Module *const *modules);

/** Per-context state of a module, or nullptr when the module is not in this context. */
void *module_state(Ctx &ctx, const Module &m);
template <class T> T *module_state(Ctx &ctx, const Module &m) {
    return static_cast<T *>(module_state(ctx, m));
}

/** Run every module's reset hook. */
void reset_all(Ctx &ctx, ResetReason why);

/** Log through host->log (printf-style). */
void logf(Ctx &ctx, fgp_log_level level, const char *fmt, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 3, 4)))
#endif
    ;

/** Record an error for fgp_last_error, log it as a warning, and return `code`. */
int fail(Ctx &ctx, int code, const char *fmt, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 3, 4)))
#endif
    ;

/** Look up a registered condition. false when unknown. */
bool condition_bit(const Ctx &ctx, const char *name, uint64_t *bit);

/** Send one event JSON to the sink, if any. */
void emit_event(Ctx &ctx, const char *event_json);

} // namespace fgp

#endif
