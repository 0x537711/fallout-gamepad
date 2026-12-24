/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * SDL2 device backend (architecture 3.1): SDL_GameController pads in, fgp_device_state out.
 * Thin on purpose, so an SDL3 backend can replace it. Never sets
 * SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS: pads are ignored while the window is unfocused.
 */

#include "device/sdl2/backend.h"

#include "config/config.h"
#include "core/ctx_internal.h"
#include "device/device.h"
#include "device/sdl2/render_state.h"

#include <SDL.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <new>
#include <string>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <stdlib.h> /* _fullpath */
#else
#include <climits>
#include <stdlib.h> /* realpath */
#endif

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

namespace {

bool is_space(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

bool iequal(const std::string &a, const char *b) {
    const size_t n = std::strlen(b);
    if (a.size() != n)
        return false;
    for (size_t i = 0; i < n; ++i) {
        const auto ca = static_cast<unsigned char>(a[i]);
        const auto cb = static_cast<unsigned char>(b[i]);
        if (std::tolower(ca) != std::tolower(cb))
            return false;
    }
    return true;
}

/* The value of the line's "platform:" field; false when it has none. Field 0 is the GUID and
   field 1 the name, so the search starts at field 2. */
bool platform_field(const std::string &line, std::string *out) {
    static const char kKey[] = "platform:";
    const size_t key_len = sizeof kKey - 1;
    int field = 0;
    size_t start = 0;
    while (start <= line.size()) {
        size_t end = line.find(',', start);
        if (end == std::string::npos)
            end = line.size();
        if (field >= 2 && line.compare(start, key_len, kKey) == 0) {
            *out = line.substr(start + key_len, end - start - key_len);
            return true;
        }
        ++field;
        start = end + 1;
    }
    return false;
}

} // namespace

namespace {

/* Calls fn(line) for every mapping line of this platform; returns the other-platform count. */
template <typename Fn> int for_platform_lines(const char *text, size_t len, Fn fn) {
    int other = 0;
    if (!text)
        return other;
    const char *platform = SDL_GetPlatform();
    size_t pos = 0;
    while (pos < len) {
        size_t eol = pos;
        while (eol < len && text[eol] != '\n')
            ++eol;
        size_t b = pos, e = eol;
        pos = eol + 1;
        while (b < e && is_space(text[b]))
            ++b;
        while (e > b && is_space(text[e - 1]))
            --e;
        if (b == e || text[b] == '#')
            continue;
        std::string line(text + b, e - b);
        std::string plat;
        if (platform_field(line, &plat) && !iequal(plat, platform)) {
            ++other;
            continue;
        }
        fn(std::move(line));
    }
    return other;
}

int hex_digit(char c) {
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

/* GUID hex string (32 digits) to 16 bytes; false when it is not one. */
bool parse_guid(const char *s, size_t n, uint8_t out[16]) {
    if (n < 32)
        return false;
    for (int i = 0; i < 16; ++i) {
        const int hi = hex_digit(s[2 * i]), lo = hex_digit(s[2 * i + 1]);
        if (hi < 0 || lo < 0)
            return false;
        out[i] = static_cast<uint8_t>(hi << 4 | lo);
    }
    return true;
}

} // namespace

namespace {
bool g_exe_dir_overridden = false;
std::string g_exe_dir_override;
} // namespace

void set_exe_dir_override(const char *dir) {
    g_exe_dir_overridden = dir != nullptr;
    g_exe_dir_override = dir ? dir : "";
}

namespace {
/* The executable's directory with a trailing separator, or "" when SDL can't tell. */
std::string exe_dir() {
    if (g_exe_dir_overridden)
        return g_exe_dir_override;
    std::string r;
    if (char *p = SDL_GetBasePath()) {
        r = p;
        SDL_free(p);
    }
    return r;
}
} // namespace

DbCounts add_mapping_text(const char *text, size_t len) {
    DbCounts c;
    c.other_platform = for_platform_lines(text, len, [&c](std::string line) {
        switch (SDL_GameControllerAddMapping(line.c_str())) {
        case 1:
            ++c.added;
            break;
        case 0:
            ++c.updated;
            break;
        default:
            ++c.rejected;
            break;
        }
    });
    return c;
}

std::vector<std::string> platform_lines(const char *text, size_t len) {
    std::vector<std::string> out;
    for_platform_lines(text, len, [&out](std::string line) { out.push_back(std::move(line)); });
    return out;
}

std::vector<size_t> bundled_candidates(const std::vector<std::string> &lines,
                                       const char *device_guid) {
    std::vector<size_t> same_version, any_version;
    uint8_t dev[16];
    if (!device_guid || !parse_guid(device_guid, std::strlen(device_guid), dev))
        return same_version;
    dev[2] = dev[3] = 0; /* the name CRC */
    for (size_t i = 0; i < lines.size(); ++i) {
        const std::string &l = lines[i];
        uint8_t g[16];
        if (l.size() < 33 || l[32] != ',' || !parse_guid(l.data(), 32, g))
            continue;
        g[2] = g[3] = 0;
        if (std::memcmp(g, dev, 16) == 0) {
            same_version.push_back(i);
            continue;
        }
        g[12] = g[13] = 0;
        uint8_t d[16];
        std::memcpy(d, dev, 16);
        d[12] = d[13] = 0;
        if (std::memcmp(g, d, 16) == 0)
            any_version.push_back(i);
    }
    same_version.insert(same_version.end(), any_version.begin(), any_version.end());
    return same_version;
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
    std::vector<std::string> bundled; /* kBundledFile lines for this platform */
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

void log_counts(fgp_ctx *ctx, const char *where, const DbCounts &c) {
    fgp::logf(*ctx, c.rejected > 0 ? FGP_LOG_WARN : FGP_LOG_INFO,
              "sdl2: %s (%s): %d added, %d updated, %d rejected", kMappingFile, where, c.added,
              c.updated, c.rejected);
}

/* Reads a whole file by path (relative paths resolve against the working directory). */
bool read_path(const std::string &path, std::string *out) {
    SDL_RWops *rw = SDL_RWFromFile(path.c_str(), "rb");
    if (!rw)
        return false;
    out->clear();
    char buf[4096];
    size_t n;
    while ((n = SDL_RWread(rw, buf, 1, sizeof buf)) > 0)
        out->append(buf, n);
    SDL_RWclose(rw);
    return true;
}

/* True when both name the same existing directory. Best effort: on a failed lookup the dirs
   count as different, and the worst case is one file read twice (its lines then "update"). */
bool same_dir(const std::string &a, const std::string &b) {
#ifdef _WIN32
    char ra[_MAX_PATH], rb[_MAX_PATH];
    if (!_fullpath(ra, a.c_str(), sizeof ra) || !_fullpath(rb, b.c_str(), sizeof rb))
        return false;
    std::string x = ra, y = rb;
    while (!x.empty() && (x.back() == '\\' || x.back() == '/'))
        x.pop_back();
    while (!y.empty() && (y.back() == '\\' || y.back() == '/'))
        y.pop_back();
    return _stricmp(x.c_str(), y.c_str()) == 0;
#else
    char ra[PATH_MAX], rb[PATH_MAX];
    if (!realpath(a.c_str(), ra) || !realpath(b.c_str(), rb))
        return false;
    return std::strcmp(ra, rb) == 0;
#endif
}

/* Mapping files, lowest priority first. SDL itself has already loaded its built-in mappings and
   SDL_GAMECONTROLLERCONFIG_FILE (both lose to the files below) and SDL_GAMECONTROLLERCONFIG
   (USER priority: SDL keeps it over any SDL_GameControllerAddMapping line). Each later file
   replaces the GUIDs it lists, so the user dir wins. A directory that is also a later one is
   read once, in its later role. Read once, at init; edits need a restart. */
void load_mapping_files(fgp_ctx *ctx, Backend &b) {
    const std::string exe = exe_dir();
    const std::string user = ctx->user_dir.empty() ? std::string(".") : ctx->user_dir;
    const bool exe_is_game = !exe.empty() && same_dir(exe, ".");
    const bool exe_is_user = !exe.empty() && same_dir(exe, user);
    const bool game_is_user = ctx->user_dir == "." || same_dir(".", user);
    std::string text;

    if (exe.empty()) {
        fgp::logf(*ctx, FGP_LOG_DEBUG, "sdl2: no executable dir (SDL_GetBasePath: %s)",
                  SDL_GetError());
    } else {
        if (!exe_is_game && !exe_is_user) {
            if (read_path(exe + kMappingFile, &text))
                log_counts(ctx, "exe dir", add_mapping_text(text.data(), text.size()));
            else
                fgp::logf(*ctx, FGP_LOG_DEBUG, "sdl2: no %s in the exe dir (%s)", kMappingFile,
                          exe.c_str());
        }
        if (read_path(exe + kBundledFile, &text)) {
            b.bundled = platform_lines(text.data(), text.size());
            fgp::logf(*ctx, FGP_LOG_INFO,
                      "sdl2: %s (exe dir): %d lines for %s, used only for joysticks nothing else "
                      "maps",
                      kBundledFile, static_cast<int>(b.bundled.size()), SDL_GetPlatform());
        } else {
            fgp::logf(*ctx, FGP_LOG_DEBUG, "sdl2: no %s in the exe dir (%s)", kBundledFile,
                      exe.c_str());
        }
    }

    if (!game_is_user) {
        if (read_path(kMappingFile, &text))
            log_counts(ctx, "game dir", add_mapping_text(text.data(), text.size()));
        else
            fgp::logf(*ctx, FGP_LOG_DEBUG, "sdl2: no %s in the game dir", kMappingFile);
    }
    if (fgp::config::read_user_file(*ctx, kMappingFile, &text))
        log_counts(ctx, "user dir", add_mapping_text(text.data(), text.size()));
    else
        fgp::logf(*ctx, FGP_LOG_DEBUG, "sdl2: no %s in the user dir", kMappingFile);
}

/* Tries the bundled lines for an unmapped joystick. A line is added only while its own GUID has
   no mapping at all, so nothing SDL or the user already maps is replaced. */
bool map_from_bundled(fgp_ctx *ctx, const Backend &b, int index, const char *guid,
                      const char *name) {
    for (size_t i : bundled_candidates(b.bundled, guid)) {
        const std::string &line = b.bundled[i];
        const SDL_JoystickGUID g = SDL_JoystickGetGUIDFromString(line.substr(0, 32).c_str());
        if (char *m = SDL_GameControllerMappingForGUID(g)) {
            SDL_free(m);
            continue;
        }
        if (SDL_GameControllerAddMapping(line.c_str()) < 0)
            continue;
        if (SDL_IsGameController(index)) {
            const size_t comma = line.find(',', 33);
            const std::string line_name =
                line.substr(33, comma == std::string::npos ? std::string::npos : comma - 33);
            fgp::logf(*ctx, FGP_LOG_INFO,
                      "sdl2: joystick \"%s\" (GUID %s) mapped from %s as \"%s\"", name, guid,
                      kBundledFile, line_name.c_str());
            return true;
        }
    }
    return false;
}

/* Not pads anyone plays this game with: logged, never toasted. */
bool is_non_pad_type(SDL_JoystickType t) {
    switch (t) {
    case SDL_JOYSTICK_TYPE_WHEEL:
    case SDL_JOYSTICK_TYPE_FLIGHT_STICK:
    case SDL_JOYSTICK_TYPE_THROTTLE:
    case SDL_JOYSTICK_TYPE_GUITAR:
    case SDL_JOYSTICK_TYPE_DRUM_KIT:
    case SDL_JOYSTICK_TYPE_DANCE_PAD:
        return true;
    default:
        return false;
    }
}

/* A joystick SDL cannot map as a game controller: try the bundled DB (true: it is mapped now and
   can be opened); failing that, log it and report it to the device module (once per GUID, which
   also absorbs the init scan plus the queued JOYDEVICEADDED). */
bool check_unmapped(fgp_ctx *ctx, const Backend &b, int index) {
    if (SDL_IsGameController(index))
        return false;
    if (char *m = SDL_GameControllerMappingForDeviceIndex(index)) {
        SDL_free(m);
        return false;
    }
    char guid[64];
    SDL_JoystickGetGUIDString(SDL_JoystickGetDeviceGUID(index), guid, sizeof guid);
    const char *name = SDL_JoystickNameForIndex(index);
    if (!name)
        name = "";
    if (map_from_bundled(ctx, b, index, guid, name))
        return true;
    const uint16_t vid = SDL_JoystickGetDeviceVendor(index);
    const uint16_t pid = SDL_JoystickGetDeviceProduct(index);
    const bool user_is_game = ctx->user_dir.empty() || ctx->user_dir == ".";
    fgp::logf(*ctx, FGP_LOG_WARN,
              "sdl2: joystick \"%s\" (%04x:%04x, GUID %s) has no game-controller mapping; add a "
              "line for it to %s in %s and restart",
              name, vid, pid, guid, kMappingFile,
              user_is_game ? "the game folder" : ctx->user_dir.c_str());
    if (is_non_pad_type(SDL_JoystickGetDeviceType(index)))
        return false;
    if (ctx->init_flags & FGP_IF_DISABLE_REAL_DEVICES)
        return false; /* harness runs: a real device on the dev machine must not change the HUD */
    fgp::device::note_unmapped(*ctx, guid, name, vid, pid);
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
    load_mapping_files(ctx, *b); /* before the scan, so pads present now get the new mappings */
    const int n = SDL_NumJoysticks();
    for (int i = 0; i < n; ++i) {
        check_unmapped(ctx, *b, i);
        open_index(*b, i);
    }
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
    case SDL_JOYDEVICEADDED: /* every joystick, mapped or not; not consumed */
        if (b) {
            if (check_unmapped(ctx, *b, event->jdevice.which))
                open_index(*b, event->jdevice.which); /* mapped from the bundled DB just now */
        }
        break;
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
