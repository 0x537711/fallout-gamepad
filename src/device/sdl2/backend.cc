/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * SDL2 device backend (architecture 3.1): SDL_GameController pads in, fgp_device_state out.
 * Thin on purpose, so an SDL3 backend can replace it. Never sets
 * SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS: pads are ignored while the window is unfocused.
 */

#include "device/sdl2/backend.h"

#include "core/ctx_internal.h"
#include "device/sdl2/render_state.h"

#include <SDL.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <new>

namespace fgp {
namespace sdl2 {

Class classify(uint16_t vid, uint16_t pid, int sdl_type, bool steamdeck_env) {
    if (vid == kValveVid) {
        if (pid == 0x1205) /* the physical Deck */
            return {FGP_FAMILY_STEAMDECK, 100};
        if (pid == 0x1102 || pid == 0x1142 || pid == 0x1106) /* Steam Controller (wired, dongle) */
            return {FGP_FAMILY_STEAM_CONTROLLER, 90};
        /* Steam's virtual pad (0x11FF) and anything else behind Steam Input */
        return {steamdeck_env ? FGP_FAMILY_STEAMDECK : FGP_FAMILY_XBOX, 10};
    }
    switch (sdl_type) {
    case kTypeXbox360:
    case kTypeXboxOne:
        return {FGP_FAMILY_XBOX, 50};
    case kTypePS3:
    case kTypePS4:
    case kTypePS5:
        return {FGP_FAMILY_PLAYSTATION, 50};
    case kTypeSwitchPro:
    case kTypeJoyconLeft:
    case kTypeJoyconRight:
    case kTypeJoyconPair:
        return {FGP_FAMILY_NINTENDO, 50};
    default:
        return {FGP_FAMILY_GENERIC, 20};
    }
}

PaddleMap paddle_map(uint16_t vid, uint16_t pid) {
    /* SDL numbers paddles: 1 upper right, 2 upper left, 3 lower right, 4 lower left. That is
       the layout of the Deck's back grips (R4, L4, R5, L5) and of the Xbox Elite pads, which
       are the only pads in the table; others use the same default. */
    struct Entry {
        uint16_t vid, pid;
        PaddleMap m;
    };
    static const PaddleMap kDefault = {
        {FGP_BTN_PADDLE_R4, FGP_BTN_PADDLE_L4, FGP_BTN_PADDLE_R5, FGP_BTN_PADDLE_L5}};
    static const Entry kTable[] = {
        {kValveVid, 0x1205, kDefault}, /* Steam Deck */
        {0x045E, 0x02E3, kDefault},    /* Xbox Elite */
        {0x045E, 0x0B00, kDefault},    /* Xbox Elite 2 */
    };
    for (const Entry &e : kTable)
        if (e.vid == vid && e.pid == pid)
            return e.m;
    return kDefault;
}

} // namespace sdl2
} // namespace fgp

namespace {

using namespace fgp::sdl2;

struct Pad {
    SDL_GameController *gc = nullptr;
    SDL_JoystickID id = -1;
    uint16_t vid = 0, pid = 0;
    Class cls = {FGP_FAMILY_GENERIC, 0};
    PaddleMap paddles;
    bool paddles_present = false;
    bool rumble = false;
    bool fed = false; /* last fed as connected */
};

struct Backend {
    Pad pads[FGP_MAX_DEVICE_SLOTS];
    bool inited_subsystem = false;
    bool steamdeck_env = false;
};

void free_backend(void *p);

Backend *backend(fgp_ctx *ctx) {
    return ctx ? static_cast<Backend *>(ctx->sdl2_pads) : nullptr;
}

bool is_open(const Backend &b, SDL_JoystickID id) {
    for (const Pad &p : b.pads)
        if (p.gc && p.id == id)
            return true;
    return false;
}

void open_index(Backend &b, int index) {
    if (!SDL_IsGameController(index))
        return;
    SDL_JoystickID id = SDL_JoystickGetDeviceInstanceID(index);
    if (is_open(b, id))
        return; /* init-time scan and the queued ADDED event both arrive */
    for (Pad &p : b.pads) {
        if (p.gc)
            continue;
        SDL_GameController *gc = SDL_GameControllerOpen(index);
        if (!gc)
            return;
        p = Pad();
        p.gc = gc;
        p.id = id;
        p.vid = SDL_GameControllerGetVendor(gc);
        p.pid = SDL_GameControllerGetProduct(gc);
        p.cls = classify(p.vid, p.pid, static_cast<int>(SDL_GameControllerGetType(gc)),
                         b.steamdeck_env);
        p.paddles = paddle_map(p.vid, p.pid);
        p.paddles_present = SDL_GameControllerHasButton(gc, SDL_CONTROLLER_BUTTON_PADDLE1) ||
                            SDL_GameControllerHasButton(gc, SDL_CONTROLLER_BUTTON_PADDLE2) ||
                            SDL_GameControllerHasButton(gc, SDL_CONTROLLER_BUTTON_PADDLE3) ||
                            SDL_GameControllerHasButton(gc, SDL_CONTROLLER_BUTTON_PADDLE4);
        p.rumble = SDL_GameControllerHasRumble(gc) == SDL_TRUE;
        return;
    }
}

void close_pad(fgp_ctx *ctx, int slot) {
    Backend *b = backend(ctx);
    Pad &p = b->pads[slot];
    if (!p.gc)
        return;
    SDL_GameControllerClose(p.gc);
    p = Pad();
    fgp_feed_device(ctx, slot, nullptr); /* the device model releases everything */
}

float axis01(Sint16 v) {
    return std::max(0.0f, std::min(1.0f, static_cast<float>(v) / 32767.0f));
}
float axis11(Sint16 v) {
    return std::max(-1.0f, std::min(1.0f, static_cast<float>(v) / 32767.0f));
}

void build_state(const Pad &p, fgp_device_state *st) {
    std::memset(st, 0, sizeof *st);
    st->struct_size = sizeof *st;
    st->connected = 1;
    st->family = p.cls.family;
    st->vendor_id = p.vid;
    st->product_id = p.pid;
    if (p.paddles_present)
        st->caps |= FGP_CAP_PADDLES;
    if (SDL_GameControllerHasButton(p.gc, SDL_CONTROLLER_BUTTON_TOUCHPAD))
        st->caps |= FGP_CAP_TOUCHPAD;
    if (p.rumble)
        st->caps |= FGP_CAP_RUMBLE;

    static const struct {
        SDL_GameControllerButton sdl;
        fgp_button fgp;
    } kMap[] = {
        {SDL_CONTROLLER_BUTTON_A, FGP_BTN_SOUTH},
        {SDL_CONTROLLER_BUTTON_B, FGP_BTN_EAST},
        {SDL_CONTROLLER_BUTTON_X, FGP_BTN_WEST},
        {SDL_CONTROLLER_BUTTON_Y, FGP_BTN_NORTH},
        {SDL_CONTROLLER_BUTTON_BACK, FGP_BTN_BACK},
        {SDL_CONTROLLER_BUTTON_GUIDE, FGP_BTN_GUIDE},
        {SDL_CONTROLLER_BUTTON_START, FGP_BTN_START},
        {SDL_CONTROLLER_BUTTON_LEFTSTICK, FGP_BTN_LSTICK},
        {SDL_CONTROLLER_BUTTON_RIGHTSTICK, FGP_BTN_RSTICK},
        {SDL_CONTROLLER_BUTTON_LEFTSHOULDER, FGP_BTN_LSHOULDER},
        {SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, FGP_BTN_RSHOULDER},
        {SDL_CONTROLLER_BUTTON_DPAD_UP, FGP_BTN_DPAD_UP},
        {SDL_CONTROLLER_BUTTON_DPAD_DOWN, FGP_BTN_DPAD_DOWN},
        {SDL_CONTROLLER_BUTTON_DPAD_LEFT, FGP_BTN_DPAD_LEFT},
        {SDL_CONTROLLER_BUTTON_DPAD_RIGHT, FGP_BTN_DPAD_RIGHT},
        {SDL_CONTROLLER_BUTTON_MISC1, FGP_BTN_MISC1},
        {SDL_CONTROLLER_BUTTON_TOUCHPAD, FGP_BTN_TOUCHPAD},
    };
    for (const auto &m : kMap)
        if (SDL_GameControllerGetButton(p.gc, m.sdl))
            st->buttons |= 1u << m.fgp;
    static const SDL_GameControllerButton kPaddle[4] = {
        SDL_CONTROLLER_BUTTON_PADDLE1, SDL_CONTROLLER_BUTTON_PADDLE2, SDL_CONTROLLER_BUTTON_PADDLE3,
        SDL_CONTROLLER_BUTTON_PADDLE4};
    for (int i = 0; i < 4; ++i)
        if (SDL_GameControllerGetButton(p.gc, kPaddle[i]))
            st->buttons |= 1u << p.paddles.b[i];

    st->axes[FGP_AXIS_LX] = axis11(SDL_GameControllerGetAxis(p.gc, SDL_CONTROLLER_AXIS_LEFTX));
    st->axes[FGP_AXIS_LY] = axis11(SDL_GameControllerGetAxis(p.gc, SDL_CONTROLLER_AXIS_LEFTY));
    st->axes[FGP_AXIS_RX] = axis11(SDL_GameControllerGetAxis(p.gc, SDL_CONTROLLER_AXIS_RIGHTX));
    st->axes[FGP_AXIS_RY] = axis11(SDL_GameControllerGetAxis(p.gc, SDL_CONTROLLER_AXIS_RIGHTY));
    st->axes[FGP_AXIS_LT] =
        axis01(SDL_GameControllerGetAxis(p.gc, SDL_CONTROLLER_AXIS_TRIGGERLEFT));
    st->axes[FGP_AXIS_RT] =
        axis01(SDL_GameControllerGetAxis(p.gc, SDL_CONTROLLER_AXIS_TRIGGERRIGHT));
}

/* The highest score among Valve-vendor pads. Lower-scoring Valve pads (Steam's virtual pad
   next to the physical Deck) are not fed, so one device is not counted twice. */
int best_valve_score(const Backend &b) {
    int best = -1;
    for (const Pad &p : b.pads)
        if (p.gc && p.vid == kValveVid)
            best = std::max(best, p.cls.score);
    return best;
}

void free_backend(void *p) {
    Backend *b = static_cast<Backend *>(p);
    for (Pad &pad : b->pads)
        if (pad.gc)
            SDL_GameControllerClose(pad.gc);
    if (b->inited_subsystem)
        SDL_QuitSubSystem(SDL_INIT_GAMECONTROLLER);
    delete b;
}

void notify_mouse_button(fgp_ctx *ctx, Uint8 sdl_button) {
    int a = 0;
    if (sdl_button == SDL_BUTTON_LEFT)
        a = 1;
    else if (sdl_button == SDL_BUTTON_RIGHT)
        a = 2;
    else if (sdl_button == SDL_BUTTON_MIDDLE)
        a = 3;
    if (a)
        fgp_notify(ctx, FGP_N_MOUSE_BUTTON, a, nullptr);
}

} // namespace

extern "C" {

int fgp_sdl2_init(fgp_ctx *ctx) {
    if (!ctx)
        return FGP_E_INVALID_ARG;
    if (ctx->sdl2_pads)
        return FGP_OK;
    /* positional A/B/X/Y on every family; the glyph layer maps position to printed label */
    SDL_SetHint(SDL_HINT_GAMECONTROLLER_USE_BUTTON_LABELS, "0");
    bool we_init = false;
    if (!SDL_WasInit(SDL_INIT_GAMECONTROLLER)) {
        if (SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER) != 0)
            return FGP_E_IO;
        we_init = true;
    }
    Backend *b = new (std::nothrow) Backend();
    if (!b) {
        if (we_init)
            SDL_QuitSubSystem(SDL_INIT_GAMECONTROLLER);
        return FGP_E_NO_MEMORY;
    }
    b->inited_subsystem = we_init;
    const char *deck = std::getenv("SteamDeck");
    b->steamdeck_env = deck && std::strcmp(deck, "1") == 0;
    ctx->sdl2_pads = b;
    ctx->sdl2_pads_free = free_backend;
    const int n = SDL_NumJoysticks();
    for (int i = 0; i < n; ++i)
        open_index(*b, i);
    return FGP_OK;
}

void fgp_sdl2_shutdown(fgp_ctx *ctx) {
    if (!ctx)
        return;
    Backend *b = backend(ctx);
    if (b) {
        for (int i = 0; i < FGP_MAX_DEVICE_SLOTS; ++i)
            close_pad(ctx, i);
        free_backend(b);
        ctx->sdl2_pads = nullptr;
        ctx->sdl2_pads_free = nullptr;
    }
    fgp_sdl2_render_release(ctx);
}

int fgp_sdl2_handle_event(fgp_ctx *ctx, const union SDL_Event *event) {
    if (!ctx || !event)
        return 0;
    Backend *b = backend(ctx);
    switch (event->type) {
    case SDL_CONTROLLERDEVICEADDED:
        if (b)
            open_index(*b, event->cdevice.which);
        return 1;
    case SDL_CONTROLLERDEVICEREMOVED:
        if (b)
            for (int i = 0; i < FGP_MAX_DEVICE_SLOTS; ++i)
                if (b->pads[i].gc && b->pads[i].id == event->cdevice.which)
                    close_pad(ctx, i);
        return 1;
    case SDL_CONTROLLERDEVICEREMAPPED:
    case SDL_CONTROLLERBUTTONDOWN:
    case SDL_CONTROLLERBUTTONUP:
    case SDL_CONTROLLERAXISMOTION:
    case SDL_CONTROLLERTOUCHPADDOWN:
    case SDL_CONTROLLERTOUCHPADMOTION:
    case SDL_CONTROLLERTOUCHPADUP:
    case SDL_CONTROLLERSENSORUPDATE:
        return 1; /* state is polled in fgp_sdl2_update */

    case SDL_MOUSEMOTION: {
        if (event->motion.which == SDL_TOUCH_MOUSEID) {
            fgp_notify(ctx, FGP_N_TOUCH, 0, nullptr);
            break;
        }
        const float dx = static_cast<float>(event->motion.xrel);
        const float dy = static_cast<float>(event->motion.yrel);
        fgp_notify(ctx, FGP_N_MOUSE_MOTION,
                   static_cast<int32_t>(std::lround(std::sqrt(dx * dx + dy * dy))), nullptr);
        break;
    }
    case SDL_MOUSEBUTTONDOWN:
        if (event->button.which == SDL_TOUCH_MOUSEID)
            fgp_notify(ctx, FGP_N_TOUCH, 0, nullptr);
        else
            notify_mouse_button(ctx, event->button.button);
        break;
    case SDL_KEYDOWN:
        if (!event->key.repeat) /* only "a key was pressed" matters; a stays 0 */
            fgp_notify(ctx, FGP_N_KEYBOARD, 0, nullptr);
        break;
    case SDL_FINGERDOWN:
    case SDL_FINGERMOTION:
        fgp_notify(ctx, FGP_N_TOUCH, 0, nullptr);
        break;
    case SDL_WINDOWEVENT:
        if (event->window.event == SDL_WINDOWEVENT_FOCUS_LOST)
            fgp_notify(ctx, FGP_N_FOCUS_LOST, 0, nullptr);
        else if (event->window.event == SDL_WINDOWEVENT_FOCUS_GAINED)
            fgp_notify(ctx, FGP_N_FOCUS_GAINED, 0, nullptr);
        break;
    default:
        break;
    }
    return 0;
}

void fgp_sdl2_update(fgp_ctx *ctx) {
    Backend *b = backend(ctx);
    if (!b)
        return;
    const int valve_best = best_valve_score(*b);
    for (int i = 0; i < FGP_MAX_DEVICE_SLOTS; ++i) {
        Pad &p = b->pads[i];
        if (!p.gc)
            continue;
        if (!SDL_GameControllerGetAttached(p.gc)) { /* gone before its REMOVED event arrived */
            close_pad(ctx, i);
            continue;
        }
        if (p.vid == kValveVid && p.cls.score < valve_best) {
            if (p.fed) {
                fgp_feed_device(ctx, i, nullptr);
                p.fed = false;
            }
            continue;
        }
        fgp_device_state st;
        build_state(p, &st);
        fgp_feed_device(ctx, i, &st);
        p.fed = true;
    }
}

void fgp_sdl2_rumble(fgp_ctx *ctx, float lo, float hi, uint32_t ms) {
    Backend *b = backend(ctx);
    if (!b)
        return;
    const auto to16 = [](float v) {
        return static_cast<Uint16>(std::max(0.0f, std::min(1.0f, v)) * 65535.0f);
    };
    for (Pad &p : b->pads)
        if (p.gc && p.rumble)
            SDL_GameControllerRumble(p.gc, to16(lo), to16(hi), ms);
}

} // extern "C"
