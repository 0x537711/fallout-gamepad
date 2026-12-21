/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* SDL2 device backend (L15) driven by SDL's virtual joysticks. No window is ever created. */

#ifdef FGP_TEST_SDL2

#include "doctest.h"

#include "device/device.h"
#include "device/sdl2/backend.h"
#include "fake_host/fake_host.h"
#include "fallout_gamepad/fallout_gamepad_sdl2.h"

#include <SDL.h>

#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace dev = fgp::device;
namespace sb = fgp::sdl2;

namespace {

void collect(void *user, const char *json) {
    static_cast<std::vector<std::string> *>(user)->push_back(json);
}

/* SDL with the dummy video driver and no windows, plus one context with the backend attached. */
struct Rig {
    fgp_test::FakeHost fh;
    fgp_ctx *ctx = nullptr;
    std::vector<std::string> events;
    uint64_t now = 0;

    Rig() {
        setenv("SDL_VIDEODRIVER", "dummy", 1);
        /* Hide real controllers plugged into the dev machine: only the virtual pads below exist. */
        SDL_SetHint(SDL_HINT_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT, "0x045E/0x028E,0x054C/0x09CC");
        SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI, "0");
        fgp_host h = fh.host();
        fgp_init init;
        fgp_init_defaults(&init);
        init.profile = "fo2";
        ctx = fgp_create(&h, &init);
        REQUIRE(ctx);
        fgp_set_event_sink(ctx, collect, &events);
    }
    ~Rig() {
        fgp_destroy(ctx);
        SDL_QuitSubSystem(SDL_INIT_JOYSTICK | SDL_INIT_GAMECONTROLLER);
    }
    void pump() {
        SDL_Event e;
        while (SDL_PollEvent(&e))
            fgp_sdl2_handle_event(ctx, &e);
    }
    const dev::Input &step() {
        SDL_JoystickUpdate();
        pump();
        fgp_sdl2_update(ctx);
        now += 16000;
        fgp_tick(ctx, now);
        return dev::input(*ctx);
    }
    int release_alls() const {
        int n = 0;
        for (const std::string &e : events)
            if (e.find("release_all") != std::string::npos)
                ++n;
        return n;
    }
};

struct Virtual {
    int index = -1;
    SDL_Joystick *js = nullptr;
    bool attach(uint16_t vid, uint16_t pid, const char *name) {
        SDL_VirtualJoystickDesc d;
        SDL_zero(d);
        d.version = SDL_VIRTUAL_JOYSTICK_DESC_VERSION;
        d.type = SDL_JOYSTICK_TYPE_GAMECONTROLLER;
        d.naxes = SDL_CONTROLLER_AXIS_MAX;
        d.nbuttons = SDL_CONTROLLER_BUTTON_MAX;
        d.vendor_id = vid;
        d.product_id = pid;
        d.name = name;
        index = SDL_JoystickAttachVirtualEx(&d);
        if (index < 0)
            return false;
        char guid[64];
        SDL_JoystickGetGUIDString(SDL_JoystickGetDeviceGUID(index), guid, sizeof guid);
        /* identity mapping: virtual button/axis i is controller button/axis i */
        std::string m = std::string(guid) + "," + name +
                        ",a:b0,b:b1,x:b2,y:b3,back:b4,guide:b5,start:b6,leftstick:b7,"
                        "rightstick:b8,leftshoulder:b9,rightshoulder:b10,dpup:b11,dpdown:b12,"
                        "dpleft:b13,dpright:b14,misc1:b15,paddle1:b16,paddle2:b17,paddle3:b18,"
                        "paddle4:b19,touchpad:b20,leftx:a0,lefty:a1,rightx:a2,righty:a3,"
                        "lefttrigger:a4,righttrigger:a5,";
        SDL_GameControllerAddMapping(m.c_str());
        js = SDL_JoystickOpen(index);
        return js != nullptr;
    }
    void button(SDL_GameControllerButton b, bool down) {
        SDL_JoystickSetVirtualButton(js, b, down ? 1 : 0);
    }
    void axis(SDL_GameControllerAxis a, int v) {
        SDL_JoystickSetVirtualAxis(js, a, static_cast<Sint16>(v));
    }
    void detach() {
        if (!js)
            return;
        SDL_JoystickID id = SDL_JoystickInstanceID(js);
        SDL_JoystickClose(js);
        js = nullptr;
        for (int i = 0; i < SDL_NumJoysticks(); ++i)
            if (SDL_JoystickGetDeviceInstanceID(i) == id)
                SDL_JoystickDetachVirtual(i);
    }
    ~Virtual() { detach(); }
};

bool init_sdl() {
    return SDL_InitSubSystem(SDL_INIT_JOYSTICK | SDL_INIT_GAMECONTROLLER) == 0;
}

uint32_t bit(fgp_button b) {
    return 1u << b;
}

} // namespace

TEST_CASE("sdl2 backend never sets the background-events hint") {
    Rig rig;
    REQUIRE(init_sdl());
    REQUIRE(fgp_sdl2_init(rig.ctx) == FGP_OK);
    const char *h = SDL_GetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS);
    CHECK((h == nullptr || std::strcmp(h, "0") == 0 || *h == '\0'));
    CHECK(std::string(SDL_GetHint(SDL_HINT_GAMECONTROLLER_USE_BUTTON_LABELS)) == "0");
    fgp_sdl2_shutdown(rig.ctx);
}

TEST_CASE("sdl2 backend: init argument checks and double calls") {
    CHECK(fgp_sdl2_init(nullptr) == FGP_E_INVALID_ARG);
    fgp_sdl2_shutdown(nullptr);
    Rig rig;
    CHECK(fgp_sdl2_init(rig.ctx) == FGP_OK);
    CHECK(fgp_sdl2_init(rig.ctx) == FGP_OK);
    fgp_sdl2_shutdown(rig.ctx);
    fgp_sdl2_shutdown(rig.ctx);
    fgp_sdl2_update(rig.ctx); /* no backend: harmless */
}

TEST_CASE("sdl2 backend: attach connects, buttons and axes map, detach releases all") {
    Rig rig;
    REQUIRE(fgp_sdl2_init(rig.ctx) == FGP_OK);
    CHECK_FALSE(rig.step().connected);

    Virtual pad;
    REQUIRE(pad.attach(0x045E, 0x028E, "Test Xbox 360 Pad"));
    CHECK(rig.step().connected);
    CHECK(rig.step().family == FGP_FAMILY_XBOX);

    pad.button(SDL_CONTROLLER_BUTTON_A, true);
    pad.button(SDL_CONTROLLER_BUTTON_Y, true);
    pad.button(SDL_CONTROLLER_BUTTON_DPAD_LEFT, true);
    pad.button(SDL_CONTROLLER_BUTTON_START, true);
    pad.button(SDL_CONTROLLER_BUTTON_RIGHTSHOULDER, true);
    const dev::Input &in = rig.step();
    CHECK(in.buttons == (bit(FGP_BTN_SOUTH) | bit(FGP_BTN_NORTH) | bit(FGP_BTN_DPAD_LEFT) |
                         bit(FGP_BTN_START) | bit(FGP_BTN_RSHOULDER)));

    pad.button(SDL_CONTROLLER_BUTTON_A, false);
    pad.button(SDL_CONTROLLER_BUTTON_B, true);
    pad.button(SDL_CONTROLLER_BUTTON_X, true);
    CHECK((rig.step().buttons & (bit(FGP_BTN_SOUTH) | bit(FGP_BTN_EAST) | bit(FGP_BTN_WEST))) ==
          (bit(FGP_BTN_EAST) | bit(FGP_BTN_WEST)));

    pad.axis(SDL_CONTROLLER_AXIS_LEFTX, 32767);
    pad.axis(SDL_CONTROLLER_AXIS_RIGHTY, -32768); /* up */
    pad.axis(SDL_CONTROLLER_AXIS_TRIGGERRIGHT, 32767);
    {
        const dev::Input &a = rig.step();
        CHECK(a.lx > 0.9f);
        CHECK(a.ry < -0.9f);
        CHECK(a.rt > 0.9f);
        CHECK(a.rt_down);
        CHECK_FALSE(a.lt_down);
        CHECK((a.menu_dirs & dev::kMenuRight) != 0);
    }

    CHECK(rig.release_alls() == 0);
    pad.detach();
    const dev::Input &gone = rig.step();
    CHECK_FALSE(gone.connected);
    CHECK(gone.buttons == 0);
    CHECK(gone.lx == 0.0f);
    CHECK(rig.release_alls() == 1);

    /* hot-plug again */
    Virtual pad2;
    REQUIRE(pad2.attach(0x045E, 0x028E, "Test Xbox 360 Pad 2"));
    CHECK(rig.step().connected);
    fgp_sdl2_shutdown(rig.ctx);
}

TEST_CASE("sdl2 backend: a pad present before init is opened") {
    Rig rig;
    REQUIRE(init_sdl());
    Virtual pad;
    REQUIRE(pad.attach(0x054C, 0x09CC, "Test PS4 Pad"));
    REQUIRE(fgp_sdl2_init(rig.ctx) == FGP_OK);
    pad.button(SDL_CONTROLLER_BUTTON_B, true);
    const dev::Input &in = rig.step();
    CHECK(in.connected);
    CHECK((in.buttons & bit(FGP_BTN_EAST)) != 0);
    fgp_sdl2_shutdown(rig.ctx);
}

TEST_CASE("sdl2 backend: paddles use the table, and Steam's virtual pad yields to the Deck") {
    Rig rig;
    REQUIRE(fgp_sdl2_init(rig.ctx) == FGP_OK);
    Virtual deck;
    REQUIRE(deck.attach(sb::kValveVid, 0x1205, "Test Steam Deck"));
    deck.button(SDL_CONTROLLER_BUTTON_PADDLE1, true);
    deck.button(SDL_CONTROLLER_BUTTON_PADDLE4, true);
    const dev::Input &in = rig.step();
    CHECK(in.family == FGP_FAMILY_STEAMDECK);
    CHECK(in.buttons == (bit(FGP_BTN_PADDLE_R4) | bit(FGP_BTN_PADDLE_L5)));

    /* the virtual pad shows the same presses, but is not fed while the Deck is present */
    Virtual steam;
    REQUIRE(steam.attach(sb::kValveVid, 0x11FF, "Test Steam Virtual Gamepad"));
    steam.button(SDL_CONTROLLER_BUTTON_X, true);
    CHECK((rig.step().buttons & bit(FGP_BTN_WEST)) == 0);
    deck.detach();
    CHECK((rig.step().buttons & bit(FGP_BTN_WEST)) != 0);
    fgp_sdl2_shutdown(rig.ctx);
}

TEST_CASE("sdl2 classify: the Deck scores above a generic pad and the Steam virtual pad") {
    const sb::Class deck = sb::classify(sb::kValveVid, 0x1205, sb::kTypeUnknown, false);
    const sb::Class generic = sb::classify(0x1234, 0x5678, sb::kTypeUnknown, false);
    const sb::Class xbox = sb::classify(0x045E, 0x028E, sb::kTypeXbox360, false);
    const sb::Class virt = sb::classify(sb::kValveVid, 0x11FF, sb::kTypeXbox360, false);
    CHECK(deck.family == FGP_FAMILY_STEAMDECK);
    CHECK(deck.score > generic.score);
    CHECK(deck.score > xbox.score);
    CHECK(deck.score > virt.score);
    CHECK(xbox.score > virt.score);
    CHECK(virt.family == FGP_FAMILY_XBOX);
    CHECK(sb::classify(sb::kValveVid, 0x11FF, sb::kTypeXbox360, true).family ==
          FGP_FAMILY_STEAMDECK);
    CHECK(sb::classify(sb::kValveVid, 0x1102, sb::kTypeUnknown, false).family ==
          FGP_FAMILY_STEAM_CONTROLLER);
    CHECK(sb::classify(0x054C, 0x0CE6, sb::kTypePS5, false).family == FGP_FAMILY_PLAYSTATION);
    CHECK(sb::classify(0x057E, 0x2009, sb::kTypeSwitchPro, false).family == FGP_FAMILY_NINTENDO);
    CHECK(generic.family == FGP_FAMILY_GENERIC);
}

TEST_CASE("sdl2 backend: mouse, keyboard, touch and focus events reach fgp_notify") {
    Rig rig;
    REQUIRE(fgp_sdl2_init(rig.ctx) == FGP_OK);
    SDL_Event e;
    SDL_zero(e);
    e.type = SDL_MOUSEMOTION;
    e.motion.xrel = 3;
    e.motion.yrel = 4;
    CHECK(fgp_sdl2_handle_event(rig.ctx, &e) == 0);
    e.type = SDL_MOUSEBUTTONDOWN;
    e.button.button = SDL_BUTTON_LEFT;
    CHECK(fgp_sdl2_handle_event(rig.ctx, &e) == 0);
    SDL_zero(e);
    e.type = SDL_KEYDOWN;
    e.key.keysym.scancode = SDL_SCANCODE_ESCAPE;
    CHECK(fgp_sdl2_handle_event(rig.ctx, &e) == 0);
    SDL_zero(e);
    e.type = SDL_FINGERDOWN;
    CHECK(fgp_sdl2_handle_event(rig.ctx, &e) == 0);
    SDL_zero(e);
    e.type = SDL_WINDOWEVENT;
    e.window.event = SDL_WINDOWEVENT_FOCUS_LOST;
    CHECK(fgp_sdl2_handle_event(rig.ctx, &e) == 0);
    SDL_zero(e);
    e.type = SDL_CONTROLLERBUTTONDOWN;
    CHECK(fgp_sdl2_handle_event(rig.ctx, &e) == 1);
    CHECK(fgp_sdl2_handle_event(rig.ctx, nullptr) == 0);
    fgp_sdl2_shutdown(rig.ctx);
}

#endif
