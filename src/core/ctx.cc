/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Context lifecycle, module registry and the C API entry points that belong to the core. */

#include "core/ctx_internal.h"
#include "tuning/report.h"

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>

/* The harness runner observes the fully processed tick, so it runs last. */
#if defined(FGP_HARNESS)
#define FGP_HARNESS_MODULE(X) X(harness)
#define FGP_DRILL_MODULE(X) X(drill) /* draws, so it runs before the overlay publishes */
#else
#define FGP_HARNESS_MODULE(X)
#define FGP_DRILL_MODULE(X)
#endif

/* ---- module registry ------------------------------------------------------------------------
 * One line per module, in pipeline order (device -> gestures -> contexts -> ... -> overlay).
 * See ctx_internal.h for the module contract. */
#define FGP_MODULE_LIST(X)                                                                         \
    X(config)                                                                                      \
    X(tunables)                                                                                    \
    X(device)                                                                                      \
    X(gestures)                                                                                    \
    X(context)                                                                                     \
    X(bindings)                                                                                    \
    X(focus_graph)                                                                                 \
    X(pointer_arbiter)                                                                             \
    X(focus)                                                                                       \
    X(candidates)                                                                                  \
    X(dest)                                                                                        \
    X(world_use)                                                                                   \
    X(world_focus)                                                                                 \
    X(walk)                                                                                        \
    X(world_act)                                                                                   \
    X(worldmap)                                                                                    \
    X(combat)                                                                                      \
    X(wheel)                                                                                       \
    X(libscreens)                                                                                  \
    X(camera)                                                                                      \
    X(pointer_driver)                                                                              \
    FGP_DRILL_MODULE(X)                                                                            \
    X(describe)                                                                                    \
    X(hud)                                                                                         \
    X(overlay)                                                                                     \
    X(report)                                                                                      \
    FGP_HARNESS_MODULE(X)

#define FGP_DECLARE_MODULE(n) extern const fgp::Module fgp_module_##n;
#define FGP_REF_MODULE(n) &fgp_module_##n,
FGP_MODULE_LIST(FGP_DECLARE_MODULE)
static const fgp::Module *const kBuiltinModules[] = {FGP_MODULE_LIST(FGP_REF_MODULE) nullptr};
#undef FGP_DECLARE_MODULE
#undef FGP_REF_MODULE

namespace {

/* Error of the last failed fgp_create on this thread (no context exists to hold it). */
thread_local char g_create_error[512];

constexpr size_t kHostMinSize = offsetof(fgp_host, log) + sizeof(void (*)());
constexpr size_t kInitMinSize = offsetof(fgp_init, api_version) + sizeof(uint32_t);
constexpr size_t kDeviceMinSize = offsetof(fgp_device_state, connected) + sizeof(uint32_t);
constexpr size_t kPointerMinSize = offsetof(fgp_pointer, owned);

void remember_log(fgp::Ctx &ctx, fgp_log_level level, const char *msg) {
    static const char *const kLevel[] = {"debug", "info", "warn", "error"};
    std::string &slot = ctx.log_tail[ctx.log_tail_next];
    slot = kLevel[level >= FGP_LOG_DEBUG && level <= FGP_LOG_ERROR ? level : FGP_LOG_ERROR];
    slot += ": ";
    slot += msg;
    ctx.log_tail_next = (ctx.log_tail_next + 1) % fgp::kLogTail;
    if (ctx.log_tail_count < fgp::kLogTail)
        ++ctx.log_tail_count;
}

void vformat(std::string &out, const char *fmt, va_list ap) {
    char buf[1024];
    std::vsnprintf(buf, sizeof buf, fmt, ap);
    out = buf;
}

void create_fail(const fgp_host *host, const char *fmt, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 2, 3)))
#endif
    ;

void create_fail(const fgp_host *host, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(g_create_error, sizeof g_create_error, fmt, ap);
    va_end(ap);
    if (host && host->struct_size >= kHostMinSize && host->log)
        host->log(host->user, FGP_LOG_ERROR, g_create_error);
}

bool valid_condition_name(const char *name) {
    size_t n = 0;
    for (const char *p = name; *p; ++p, ++n) {
        char c = *p;
        bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '.';
        if (!ok || n >= static_cast<size_t>(fgp::kConditionNameMax))
            return false;
    }
    return n > 0;
}

bool single_bit(uint64_t v) {
    return v != 0 && (v & (v - 1)) == 0;
}

void shutdown_modules(fgp::Ctx &ctx, int count) {
    for (int i = count - 1; i >= 0; --i) {
        const fgp::Module *m = ctx.modules[i];
        if (m->shutdown)
            m->shutdown(ctx, ctx.module_states[i]);
        ctx.module_states[i] = nullptr;
    }
}

} // namespace

namespace fgp {

const char *reset_reason_name(ResetReason r) {
    switch (r) {
    case ResetReason::Explicit:
        return "explicit";
    case ResetReason::ContextChange:
        return "context_change";
    case ResetReason::FocusLost:
        return "focus_lost";
    case ResetReason::Disconnect:
        return "disconnect";
    case ResetReason::TextInput:
        return "text_input";
    case ResetReason::MapChange:
        return "map_change";
    case ResetReason::ScriptBoundary:
        return "script_boundary";
    case ResetReason::RecoveryChord:
        return "recovery_chord";
    case ResetReason::TurnBoundary:
        return "turn_boundary";
    }
    return "?";
}

void logf(Ctx &ctx, fgp_log_level level, const char *fmt, ...) {
    if (!ctx.host.log)
        return;
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    remember_log(ctx, level, buf);
    ctx.host.log(ctx.host.user, level, buf);
}

int fail(Ctx &ctx, int code, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vformat(ctx.last_error, fmt, ap);
    va_end(ap);
    remember_log(ctx, FGP_LOG_WARN, ctx.last_error.c_str());
    if (ctx.host.log)
        ctx.host.log(ctx.host.user, FGP_LOG_WARN, ctx.last_error.c_str());
    return code;
}

void *module_state(Ctx &ctx, const Module &m) {
    for (int i = 0; i < ctx.module_count; ++i)
        if (ctx.modules[i] == &m)
            return ctx.module_states[i];
    return nullptr;
}

void reset_all(Ctx &ctx, ResetReason why) {
    logf(ctx, FGP_LOG_DEBUG, "release-all: %s", reset_reason_name(why));
    for (int i = 0; i < ctx.module_count; ++i)
        if (ctx.modules[i]->reset)
            ctx.modules[i]->reset(ctx, ctx.module_states[i], why);
}

bool condition_bit(const Ctx &ctx, const char *name, uint64_t *bit) {
    for (int i = 0; i < ctx.condition_count; ++i) {
        if (std::strcmp(ctx.conditions[i].name, name) == 0) {
            if (bit)
                *bit = ctx.conditions[i].bit;
            return true;
        }
    }
    return false;
}

void emit_event(Ctx &ctx, const char *event_json) {
    report::on_event(ctx, event_json); /* the session report measures from the events */
    if (ctx.event_sink)
        ctx.event_sink(ctx.event_user, event_json);
}

Ctx *create_with_modules(const fgp_host *host, const fgp_init *init, const Module *const *modules) {
    g_create_error[0] = '\0';
    if (!host) {
        create_fail(nullptr, "fgp_create: host is NULL");
        return nullptr;
    }
    if (host->struct_size < kHostMinSize) {
        create_fail(nullptr,
                    "fgp_create: host->struct_size is %u, need at least %u (use "
                    "fgp_host_defaults)",
                    host->struct_size, static_cast<unsigned>(kHostMinSize));
        return nullptr;
    }
    if (!init) {
        create_fail(host, "fgp_create: init is NULL (use fgp_init_defaults)");
        return nullptr;
    }
    if (init->struct_size < kInitMinSize) {
        create_fail(host, "fgp_create: init->struct_size is %u, need at least %u",
                    init->struct_size, static_cast<unsigned>(kInitMinSize));
        return nullptr;
    }
    if (init->api_version == 0 || init->api_version > FGP_API_VERSION) {
        create_fail(host, "fgp_create: init->api_version is %u, this library supports 1..%u",
                    init->api_version, static_cast<unsigned>(FGP_API_VERSION));
        return nullptr;
    }

    struct Required {
        const char *name;
        bool present;
    };
    const Required required[] = {
        {"get_state", host->get_state != nullptr},
        {"resolve_key", host->resolve_key != nullptr},
        {"resolve_action", host->resolve_action != nullptr},
        {"inject_key", host->inject_key != nullptr},
        {"perform", host->perform != nullptr},
        {"log", host->log != nullptr},
    };
    for (const Required &r : required) {
        if (!r.present) {
            create_fail(host, "fgp_create: required host callback '%s' is NULL", r.name);
            return nullptr;
        }
    }

    int count = 0;
    while (modules[count])
        ++count;
    if (count > kMaxModules) {
        create_fail(host, "fgp_create: %d modules, at most %d supported", count, kMaxModules);
        return nullptr;
    }

    Ctx *ctx = new (std::nothrow) fgp_ctx();
    if (!ctx) {
        create_fail(host, "fgp_create: out of memory");
        return nullptr;
    }

    /* Copy the host up to the adopter's size, rounded down to whole pointers, so no callback
       is ever half-copied. Everything past it stays NULL. */
    size_t copy = host->struct_size < sizeof(fgp_host) ? host->struct_size : sizeof(fgp_host);
    copy -= copy % sizeof(void *);
    std::memcpy(&ctx->host, host, copy);
    ctx->host.struct_size = sizeof(fgp_host);
    ctx->host_struct_size = host->struct_size;

    fgp_init in;
    std::memset(&in, 0, sizeof in);
    std::memcpy(&in, init, init->struct_size < sizeof in ? init->struct_size : sizeof in);
    ctx->api_version = in.api_version;
    ctx->profile = in.profile ? in.profile : "";
    ctx->user_dir = in.user_dir ? in.user_dir : "";
    ctx->script_path = in.script_path ? in.script_path : "";
    ctx->dump_dir = in.dump_dir ? in.dump_dir : "";
    ctx->init_flags = in.flags;

    ctx->draw_list.struct_size = sizeof(fgp_draw_list);
    ctx->draw_list.cmd_stride = sizeof(fgp_draw_cmd);
    ctx->draw_list.image_stride = sizeof(fgp_image_info);
    ctx->pointer.struct_size = sizeof(fgp_pointer);

    ctx->modules = modules;
    ctx->module_count = count;
    for (int i = 0; i < count; ++i) {
        const Module *m = modules[i];
        if (m->init && !m->init(*ctx, &ctx->module_states[i])) {
            if (ctx->last_error.empty())
                ctx->last_error = std::string("module '") + m->name + "' failed to initialise";
            std::snprintf(g_create_error, sizeof g_create_error, "fgp_create: %s",
                          ctx->last_error.c_str());
            ctx->host.log(ctx->host.user, FGP_LOG_ERROR, g_create_error);
            shutdown_modules(*ctx, i);
            delete ctx;
            return nullptr;
        }
    }

    logf(*ctx, FGP_LOG_INFO, "fallout-gamepad %d.%d.%d (API %d), profile '%s', %d modules",
         FGP_VERSION_MAJOR, FGP_VERSION_MINOR, FGP_VERSION_PATCH, FGP_API_VERSION,
         ctx->profile.c_str(), count);
    return ctx;
}

} // namespace fgp

/* ---- C API ---------------------------------------------------------------------------------- */

extern "C" {

uint32_t fgp_api_version(void) {
    return FGP_API_VERSION;
}

fgp_ctx *fgp_create(const fgp_host *host, const fgp_init *init) {
    return fgp::create_with_modules(host, init, kBuiltinModules);
}

void fgp_destroy(fgp_ctx *ctx) {
    if (!ctx)
        return;
    if (ctx->sdl2_state_free && ctx->sdl2_state)
        ctx->sdl2_state_free(ctx->sdl2_state); /* backend state, before the modules go */
    ctx->sdl2_state = nullptr;
    if (ctx->sdl2_pads_free && ctx->sdl2_pads)
        ctx->sdl2_pads_free(ctx->sdl2_pads);
    ctx->sdl2_pads = nullptr;
    shutdown_modules(*ctx, ctx->module_count);
    delete ctx;
}

int fgp_register_condition(fgp_ctx *ctx, const char *name, uint64_t bit) {
    if (!ctx)
        return FGP_E_INVALID_ARG;
    if (!name || !valid_condition_name(name))
        return fgp::fail(*ctx, FGP_E_INVALID_ARG,
                         "fgp_register_condition: invalid name '%s' (1-63 chars of [a-z0-9_.])",
                         name ? name : "(null)");
    if (!single_bit(bit))
        return fgp::fail(*ctx, FGP_E_INVALID_ARG,
                         "fgp_register_condition: '%s': bit 0x%llx must have exactly one bit set",
                         name, static_cast<unsigned long long>(bit));
    if (ctx->started)
        return fgp::fail(*ctx, FGP_E_STATE,
                         "fgp_register_condition: '%s': conditions must be registered before the "
                         "first fgp_tick",
                         name);
    for (int i = 0; i < ctx->condition_count; ++i) {
        const fgp::Condition &c = ctx->conditions[i];
        bool same_name = std::strcmp(c.name, name) == 0;
        if (same_name && c.bit == bit)
            return FGP_OK;
        if (same_name)
            return fgp::fail(*ctx, FGP_E_INVALID_ARG,
                             "fgp_register_condition: '%s' is already bit 0x%llx", name,
                             static_cast<unsigned long long>(c.bit));
        if (c.bit == bit)
            return fgp::fail(*ctx, FGP_E_INVALID_ARG,
                             "fgp_register_condition: bit 0x%llx is already '%s'",
                             static_cast<unsigned long long>(bit), c.name);
    }
    fgp::Condition &c = ctx->conditions[ctx->condition_count++];
    std::snprintf(c.name, sizeof c.name, "%s", name);
    c.bit = bit;
    return FGP_OK;
}

const char *fgp_last_error(fgp_ctx *ctx) {
    return ctx ? ctx->last_error.c_str() : g_create_error;
}

void fgp_feed_device(fgp_ctx *ctx, int slot, const fgp_device_state *st) {
    if (!ctx || (ctx->init_flags & FGP_IF_DISABLE_REAL_DEVICES))
        return;
    if (slot < 0 || slot >= FGP_MAX_DEVICE_SLOTS) {
        fgp::logf(*ctx, FGP_LOG_WARN, "fgp_feed_device: slot %d out of range", slot);
        return;
    }
    fgp_device_state &dst = ctx->devices[slot];
    std::memset(&dst, 0, sizeof dst);
    dst.struct_size = sizeof dst;
    if (!st)
        return;
    if (st->struct_size < kDeviceMinSize) {
        fgp::logf(*ctx, FGP_LOG_WARN, "fgp_feed_device: slot %d: struct_size %u too small", slot,
                  st->struct_size);
        return;
    }
    std::memcpy(&dst, st, st->struct_size < sizeof dst ? st->struct_size : sizeof dst);
    dst.struct_size = sizeof dst;
}

void fgp_notify(fgp_ctx *ctx, int32_t kind_value, int32_t a, const fgp_rect *rect) {
    if (!ctx)
        return;
    if (kind_value < FGP_N_MOUSE_MOTION || kind_value > FGP_N_PLAYER_TURN_END) {
        fgp::logf(*ctx, FGP_LOG_WARN, "fgp_notify: unknown kind %d", static_cast<int>(kind_value));
        return;
    }
    const fgp_notify_kind kind = static_cast<fgp_notify_kind>(kind_value);
    for (int i = 0; i < ctx->module_count; ++i)
        if (ctx->modules[i]->notify)
            ctx->modules[i]->notify(*ctx, ctx->module_states[i], kind, a, rect);
    switch (kind) {
    case FGP_N_FOCUS_LOST:
        fgp::reset_all(*ctx, fgp::ResetReason::FocusLost);
        break;
    case FGP_N_TEXT_INPUT_BEGIN:
        fgp::reset_all(*ctx, fgp::ResetReason::TextInput);
        break;
    case FGP_N_MAP_CHANGED:
        fgp::reset_all(*ctx, fgp::ResetReason::MapChange);
        break;
    default:
        break;
    }
}

void fgp_tick(fgp_ctx *ctx, uint64_t now_us) {
    if (!ctx)
        return;
    if (now_us < ctx->now_us) {
        fgp::logf(*ctx, FGP_LOG_WARN, "fgp_tick: time went backwards (%llu < %llu)",
                  static_cast<unsigned long long>(now_us),
                  static_cast<unsigned long long>(ctx->now_us));
        now_us = ctx->now_us;
    }
    ctx->now_us = now_us;

    /* Pull host state. */
    uint32_t prev_generation = ctx->host_state.map_generation;
    fgp_host_state &hs = ctx->host_state;
    std::memset(&hs, 0, sizeof hs);
    hs.struct_size = sizeof hs;
    hs.player_tile = -1;
    hs.ap = -1;
    hs.ap_max = -1;
    hs.camera_center_tile = -1;
    ctx->host.get_state(ctx->host.user, &hs);
    hs.struct_size = sizeof hs;
    if (hs.screen_tag) {
        ctx->screen_tag_storage = hs.screen_tag;
        hs.screen_tag = ctx->screen_tag_storage.c_str();
    } else {
        ctx->screen_tag_storage.clear();
    }

    if (!ctx->started) {
        ctx->started = true;
        for (int i = 0; i < ctx->module_count; ++i)
            if (ctx->modules[i]->start)
                ctx->modules[i]->start(*ctx, ctx->module_states[i]);
    } else if (hs.map_generation != prev_generation) {
        fgp::reset_all(*ctx, fgp::ResetReason::MapChange);
    }

    for (int i = 0; i < ctx->module_count; ++i)
        if (ctx->modules[i]->tick)
            ctx->modules[i]->tick(*ctx, ctx->module_states[i], now_us);
    ++ctx->tick_count;
}

void fgp_get_pointer(fgp_ctx *ctx, fgp_pointer *out) {
    if (!out || out->struct_size < kPointerMinSize)
        return;
    fgp_pointer p;
    std::memset(&p, 0, sizeof p);
    if (ctx)
        p = ctx->pointer;
    /* Write only what fits in the caller's struct, after its struct_size field. */
    size_t n = out->struct_size < sizeof p ? out->struct_size : sizeof p;
    std::memcpy(reinterpret_cast<char *>(out) + sizeof(uint32_t),
                reinterpret_cast<const char *>(&p) + sizeof(uint32_t), n - sizeof(uint32_t));
}

void fgp_safe_point(fgp_ctx *ctx, int32_t phase_value) {
    if (!ctx)
        return;
    if (phase_value != FGP_PHASE_WORLD && phase_value != FGP_PHASE_COMBAT_TURN &&
        phase_value != FGP_PHASE_WORLDMAP && phase_value != FGP_PHASE_COMBAT_WAIT) {
        fgp::logf(*ctx, FGP_LOG_WARN, "fgp_safe_point: invalid phase %d",
                  static_cast<int>(phase_value));
        return;
    }
    const fgp_phase phase = static_cast<fgp_phase>(phase_value);
    for (int i = 0; i < ctx->module_count; ++i)
        if (ctx->modules[i]->safe_point)
            ctx->modules[i]->safe_point(*ctx, ctx->module_states[i], phase);
}

const fgp_draw_list *fgp_get_draw_list(fgp_ctx *ctx) {
    return ctx ? &ctx->draw_list : nullptr;
}

void fgp_set_event_sink(fgp_ctx *ctx, fgp_event_sink sink, void *user) {
    if (!ctx)
        return;
    ctx->event_sink = sink;
    ctx->event_user = sink ? user : nullptr;
}

void fgp_debug_set_overlay(fgp_ctx *ctx, uint32_t flags) {
    if (ctx)
        ctx->debug_overlay = flags;
}

void fgp_free(void *p) {
    std::free(p);
}

} // extern "C"
