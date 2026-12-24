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

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include <unistd.h>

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

    explicit Rig(const char *user_dir = nullptr, uint32_t flags = 0) {
        setenv("SDL_VIDEODRIVER", "dummy", 1);
        /* Hide real controllers plugged into the dev machine: only the virtual pads below exist.
           0x1209/0xF001..F00D are pid.codes test IDs for the gamecontrollerdb.txt cases. */
        SDL_SetHint(SDL_HINT_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT,
                    "0x045E/0x028E,0x054C/0x09CC,0x1209/0xF001,0x1209/0xF002,0x1209/0xF003,"
                    "0x1209/0xF004,0x1209/0xF005,0x1209/0xF006,0x1209/0xF007,0x1209/0xF008,"
                    "0x1209/0xF009,0x1209/0xF00A,0x1209/0xF00B,0x1209/0xF00C,0x1209/0xF00D");
        SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI, "0");
        fgp_host h = fh.host();
        fgp_init init;
        fgp_init_defaults(&init);
        init.profile = "fo2";
        init.user_dir = user_dir;
        init.flags = flags;
        ctx = fgp_create(&h, &init);
        REQUIRE(ctx);
        fgp_set_event_sink(ctx, collect, &events);
        /* no executable dir unless a case sets one: the test binary's own dir stays out */
        sb::set_exe_dir_override("");
    }
    ~Rig() {
        sb::set_exe_dir_override(nullptr);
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
    /* device.unmapped events for this GUID (a real unmapped device can't interfere) */
    int unmapped_events(const std::string &guid) const {
        int n = 0;
        for (const std::string &e : events)
            if (e.find("\"device.unmapped\"") != std::string::npos &&
                e.find("\"" + guid + "\"") != std::string::npos)
                ++n;
        return n;
    }
    /* log lines at `level` containing `needle` */
    int logs_with(int level, const std::string &needle) const {
        int n = 0;
        for (const std::string &l : fh.logs_at(level))
            n += l.find(needle) != std::string::npos;
        return n;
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
    /* An SDL_JOYSTICK_TYPE_UNKNOWN joystick with no mapping: SDL can't make it a controller. */
    bool attach_raw(uint16_t vid, uint16_t pid, const char *name) {
        SDL_VirtualJoystickDesc d;
        SDL_zero(d);
        d.version = SDL_VIRTUAL_JOYSTICK_DESC_VERSION;
        d.type = SDL_JOYSTICK_TYPE_UNKNOWN;
        d.naxes = SDL_CONTROLLER_AXIS_MAX;
        d.nbuttons = SDL_CONTROLLER_BUTTON_MAX;
        d.vendor_id = vid;
        d.product_id = pid;
        d.name = name;
        index = SDL_JoystickAttachVirtualEx(&d);
        if (index < 0)
            return false;
        js = SDL_JoystickOpen(index);
        return js != nullptr;
    }
    std::string guid() const {
        char g[64];
        SDL_JoystickGetGUIDString(SDL_JoystickGetGUID(js), g, sizeof g);
        return g;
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

/* A fresh temporary directory; every file written through it is removed with it. */
struct TempDir {
    std::string dir;
    std::vector<std::string> files;
    TempDir() {
        char tmpl[] = "/tmp/fgp-t13-XXXXXX";
        if (mkdtemp(tmpl))
            dir = tmpl;
    }
    TempDir(const TempDir &) = delete;
    TempDir &operator=(const TempDir &) = delete;
    /* the directory with a trailing slash, as SDL_GetBasePath returns it */
    std::string slash() const { return dir + "/"; }
    void write(const std::string &name, const std::string &text) {
        FILE *f = std::fopen((dir + "/" + name).c_str(), "wb");
        REQUIRE(f);
        std::fwrite(text.data(), 1, text.size(), f);
        std::fclose(f);
        files.push_back(name);
    }
    ~TempDir() {
        for (const std::string &f : files)
            std::remove((dir + "/" + f).c_str());
        if (!dir.empty())
            rmdir(dir.c_str());
    }
};

/* A fresh temporary directory as the working directory (the game dir) for one scope. */
struct TempCwd : TempDir {
    std::string old;
    TempCwd() {
        char buf[4096];
        if (getcwd(buf, sizeof buf))
            old = buf;
        ok = !old.empty() && !dir.empty() && chdir(dir.c_str()) == 0;
    }
    ~TempCwd() {
        if (!old.empty())
            (void)!chdir(old.c_str());
    }
    bool ok = false;
};

std::string db_line(const std::string &guid, const char *name, const char *buttons) {
    return guid + "," + name + "," + buttons + ",leftx:a0,lefty:a1,platform:" + SDL_GetPlatform() +
           ",\n";
}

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

/* ---- gamecontrollerdb.txt and unmapped pads ---------------------------------------------- */

TEST_CASE("sdl2 backend: an unmapped joystick is not opened and is reported once") {
    Rig rig;
    REQUIRE(init_sdl());
    Virtual raw;
    REQUIRE(raw.attach_raw(0x1209, 0xF001, "fgp raw 1"));
    const std::string guid = raw.guid();
    REQUIRE(fgp_sdl2_init(rig.ctx) == FGP_OK);
    for (int i = 0; i < 3; ++i)
        rig.step();
    CHECK_FALSE(dev::input(*rig.ctx).connected);
    CHECK(rig.unmapped_events(guid) == 1);
    CHECK(rig.logs_with(FGP_LOG_WARN, "GUID " + guid) >= 1);
    for (const std::string &e : rig.events)
        if (e.find(guid) != std::string::npos) {
            CHECK(e.find("\"name\":\"fgp raw 1\"") != std::string::npos);
            CHECK(e.find("\"vendor_id\":4617") != std::string::npos);   /* 0x1209 */
            CHECK(e.find("\"product_id\":61441") != std::string::npos); /* 0xF001 */
        }

    raw.detach();
    rig.step();
    Virtual again;
    REQUIRE(again.attach_raw(0x1209, 0xF001, "fgp raw 1"));
    CHECK(again.guid() == guid);
    rig.step();
    rig.step();
    CHECK(rig.unmapped_events(guid) == 1);
    CHECK_FALSE(dev::input(*rig.ctx).connected);
    fgp_sdl2_shutdown(rig.ctx);
}

TEST_CASE("sdl2 backend: a user gamecontrollerdb.txt maps an unknown pad") {
    Rig rig("/user");
    REQUIRE(init_sdl());
    Virtual raw;
    REQUIRE(raw.attach_raw(0x1209, 0xF002, "fgp raw 2"));
    const std::string guid = raw.guid();
    rig.fh.set_file(sb::kMappingFile, db_line(guid, "fgp raw", "a:b0,b:b1"), 1);
    REQUIRE(fgp_sdl2_init(rig.ctx) == FGP_OK);
    CHECK(rig.logs_with(FGP_LOG_INFO, "gamecontrollerdb.txt (user dir): 1 added") == 1);
    CHECK(rig.step().connected);
    raw.button(static_cast<SDL_GameControllerButton>(0), true);
    CHECK((rig.step().buttons & bit(FGP_BTN_SOUTH)) != 0);
    CHECK(rig.unmapped_events(guid) == 0);
    fgp_sdl2_shutdown(rig.ctx);
}

TEST_CASE("sdl2 backend: the game-dir file is read from the working directory; the user file "
          "wins") {
    SUBCASE("both files") {
        TempCwd cwd;
        REQUIRE(cwd.ok);
        Rig rig("/user");
        REQUIRE(init_sdl());
        Virtual raw;
        REQUIRE(raw.attach_raw(0x1209, 0xF003, "fgp raw 3"));
        const std::string guid = raw.guid();
        cwd.write(sb::kMappingFile, "# game dir\n" + db_line(guid, "fgp game", "a:b1"));
        rig.fh.set_file(sb::kMappingFile, db_line(guid, "fgp user", "a:b0"), 1);
        REQUIRE(fgp_sdl2_init(rig.ctx) == FGP_OK);
        CHECK(rig.logs_with(FGP_LOG_INFO, "gamecontrollerdb.txt (game dir): 1 added") == 1);
        CHECK(rig.logs_with(FGP_LOG_INFO, "gamecontrollerdb.txt (user dir): 0 added, 1 updated") ==
              1);
        raw.button(static_cast<SDL_GameControllerButton>(0), true);
        const dev::Input &in = rig.step();
        CHECK(in.connected);
        CHECK((in.buttons & bit(FGP_BTN_SOUTH)) != 0);
        CHECK(rig.unmapped_events(guid) == 0);
        fgp_sdl2_shutdown(rig.ctx);
    }
    SUBCASE("game-dir file only") {
        TempCwd cwd;
        REQUIRE(cwd.ok);
        Rig rig("/user");
        REQUIRE(init_sdl());
        Virtual raw;
        REQUIRE(raw.attach_raw(0x1209, 0xF004, "fgp raw 4"));
        const std::string guid = raw.guid();
        cwd.write(sb::kMappingFile, db_line(guid, "fgp game", "a:b0"));
        REQUIRE(fgp_sdl2_init(rig.ctx) == FGP_OK);
        CHECK(rig.step().connected);
        CHECK(rig.logs_with(FGP_LOG_INFO, "(user dir)") == 0);
        CHECK(rig.unmapped_events(guid) == 0);
        fgp_sdl2_shutdown(rig.ctx);
    }
}

TEST_CASE("sdl2 backend: user_dir \".\" reads the file once") {
    TempCwd cwd;
    REQUIRE(cwd.ok);
    Rig rig(".");
    REQUIRE(init_sdl());
    const std::string text = "# one file\n";
    cwd.write(sb::kMappingFile, text);
    rig.fh.set_file(sb::kMappingFile, text, 1); /* the fake host reads "." for the user dir */
    REQUIRE(fgp_sdl2_init(rig.ctx) == FGP_OK);
    int n = 0;
    for (const std::string &l : rig.fh.logs_at(FGP_LOG_INFO))
        n += l.find("gamecontrollerdb.txt (") != std::string::npos;
    CHECK(n == 1);
    CHECK(rig.logs_with(FGP_LOG_INFO, "(user dir): 0 added, 0 updated, 0 rejected") == 1);
    fgp_sdl2_shutdown(rig.ctx);
}

TEST_CASE("sdl2 add_mapping_text: comments, CRLF, other platforms, lines without a platform, bad "
          "lines") {
    REQUIRE(init_sdl());
    std::string lower = SDL_GetPlatform();
    for (char &c : lower)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    const std::string a = "03000000091200a0f000000000000000",
                      b = "03000000091200a1f000000000000000",
                      c = "03000000091200a2f000000000000000",
                      d = "03000000091200a3f000000000000000";
    const std::string text = "# comment\r\n"
                             "\r\n"
                             "   # indented comment\n" +
                             a + ",t5 a,a:b0,platform:" + SDL_GetPlatform() + ",\r\n" + a +
                             ",t5 a,a:b0,platform:" + SDL_GetPlatform() + ",\r\n" + b +
                             ",t5 b,a:b0,platform:NoSuchOS,\n" + c + ",t5 c,a:b0,\n" + d +
                             ",t5 d,a:b0,platform:" + lower + ",\n" + "not a mapping\n" +
                             "\n"; /* no trailing newline issue: ends cleanly */
    const sb::DbCounts n = sb::add_mapping_text(text.data(), text.size());
    CHECK(n.added == 3);
    CHECK(n.updated == 1);
    CHECK(n.other_platform == 1);
    CHECK(n.rejected == 1);
    /* the CR was stripped before SDL saw the line */
    char *m = SDL_GameControllerMappingForGUID(SDL_JoystickGetGUIDFromString(a.c_str()));
    REQUIRE(m);
    CHECK(std::string(m).find('\r') == std::string::npos);
    SDL_free(m);
    const sb::DbCounts none = sb::add_mapping_text(nullptr, 0);
    CHECK(none.added + none.updated + none.other_platform + none.rejected == 0);
    SDL_QuitSubSystem(SDL_INIT_JOYSTICK | SDL_INIT_GAMECONTROLLER);
}

TEST_CASE("sdl2 backend: harness runs log an unmapped pad but report nothing") {
    Rig rig(nullptr, FGP_IF_DISABLE_REAL_DEVICES);
    REQUIRE(init_sdl());
    Virtual raw;
    REQUIRE(raw.attach_raw(0x1209, 0xF005, "fgp raw 5"));
    const std::string guid = raw.guid();
    REQUIRE(fgp_sdl2_init(rig.ctx) == FGP_OK);
    rig.step();
    rig.step();
    CHECK(rig.unmapped_events(guid) == 0);
    CHECK(dev::unmapped_count(*rig.ctx) == 0u);
    CHECK(rig.logs_with(FGP_LOG_WARN, "GUID " + guid) >= 1);
    fgp_sdl2_shutdown(rig.ctx);
}

/* ---- F6: the executable's dir, the bundled SDL_GameControllerDB, SDL's own variables ---- */

namespace {
/* Virtual button 0 reads as SOUTH: the line mapping a:b0 is the one in effect. */
bool b0_is_south(Rig &rig, Virtual &v) {
    v.button(static_cast<SDL_GameControllerButton>(0), true);
    const bool r = (rig.step().buttons & bit(FGP_BTN_SOUTH)) != 0;
    v.button(static_cast<SDL_GameControllerButton>(0), false);
    rig.step();
    return r;
}
} // namespace

TEST_CASE("sdl2 bundled_candidates: CRC ignored, same version first, case-insensitive") {
    const std::string dev = "03001234091200000cf0000001000000"; /* CRC 1234, version 0001 */
    const std::vector<std::string> lines = {
        "03000000091200000cf0000002000000,other version,a:b0,", /* 0: any version */
        "03000000091200000cf0000001000000,exact,a:b0,",         /* 1: same version */
        "not a guid,x,a:b0,",                                   /* 2 */
        "03000000091200000df0000001000000,other product,a:b0,", /* 3 */
        "03000000091200000CF0000001000000,upper,a:b0,",         /* 4: same version */
        "03000000091200000cf0000001000000",                     /* 5: no comma */
        "0300abcd091200000cf0000001000000,crc in line,a:b0,",   /* 6: same version */
    };
    const std::vector<size_t> c = sb::bundled_candidates(lines, dev.c_str());
    REQUIRE(c.size() == 4);
    CHECK(c[0] == 1);
    CHECK(c[1] == 4);
    CHECK(c[2] == 6);
    CHECK(c[3] == 0);
    CHECK(sb::bundled_candidates(lines, "zz").empty());
    CHECK(sb::bundled_candidates(lines, nullptr).empty());
    CHECK(sb::bundled_candidates({}, dev.c_str()).empty());
}

TEST_CASE("sdl2 platform_lines: the add_mapping_text filter") {
    const std::string text = std::string("# c\r\n\r\n x1,a,platform:") + SDL_GetPlatform() +
                             ",\r\nx2,b,platform:NoSuchOS,\nx3,c,\n";
    const std::vector<std::string> l = sb::platform_lines(text.data(), text.size());
    REQUIRE(l.size() == 2);
    CHECK(l[0] == std::string("x1,a,platform:") + SDL_GetPlatform() + ",");
    CHECK(l[1] == "x3,c,");
}

TEST_CASE("sdl2 backend: the bundled DB maps a pad nothing else maps, at init and on hot-plug") {
    TempDir exe;
    Rig rig("/user");
    REQUIRE(init_sdl());
    Virtual raw;
    REQUIRE(raw.attach_raw(0x1209, 0xF006, "fgp raw 6"));
    const std::string guid = raw.guid();
    exe.write(sb::kBundledFile, "# bundled\n" + db_line(guid, "fgp bundled", "a:b0"));
    sb::set_exe_dir_override(exe.slash().c_str());
    REQUIRE(fgp_sdl2_init(rig.ctx) == FGP_OK);
    CHECK(rig.logs_with(FGP_LOG_INFO, "gamecontrollerdb.bundled.txt (exe dir): 1 lines") == 1);
    CHECK(rig.logs_with(FGP_LOG_INFO, "mapped from gamecontrollerdb.bundled.txt as \"fgp "
                                      "bundled\"") == 1);
    CHECK(rig.step().connected);
    CHECK(b0_is_south(rig, raw));
    CHECK(rig.unmapped_events(guid) == 0);

    SUBCASE("hot-plug after init") {
        raw.detach();
        rig.step();
        CHECK_FALSE(dev::input(*rig.ctx).connected);
        Virtual later;
        REQUIRE(later.attach_raw(0x1209, 0xF007, "fgp raw 7"));
        const std::string g7 = later.guid();
        /* not in the file: reported as before */
        rig.step();
        CHECK(rig.unmapped_events(g7) == 1);
        CHECK_FALSE(dev::input(*rig.ctx).connected);
    }
    SUBCASE("the same pad again: its line is in SDL now") {
        raw.detach();
        rig.step();
        Virtual again;
        REQUIRE(again.attach_raw(0x1209, 0xF006, "fgp raw 6"));
        rig.step();
        CHECK(rig.step().connected);
        CHECK(rig.unmapped_events(guid) == 0);
    }
    fgp_sdl2_shutdown(rig.ctx);
}

TEST_CASE("sdl2 backend: a pad hot-plugged after init is mapped from the bundled DB") {
    TempDir exe;
    Rig rig("/user");
    REQUIRE(init_sdl());
    /* learn the GUID SDL gives this pad, without leaving it attached */
    std::string guid;
    {
        Virtual probe;
        REQUIRE(probe.attach_raw(0x1209, 0xF008, "fgp raw 8"));
        guid = probe.guid();
    }
    exe.write(sb::kBundledFile, db_line(guid, "fgp bundled 8", "a:b0"));
    sb::set_exe_dir_override(exe.slash().c_str());
    REQUIRE(fgp_sdl2_init(rig.ctx) == FGP_OK);
    rig.step();
    Virtual raw;
    REQUIRE(raw.attach_raw(0x1209, 0xF008, "fgp raw 8"));
    REQUIRE(raw.guid() == guid);
    rig.step();
    CHECK(rig.step().connected);
    CHECK(b0_is_south(rig, raw));
    CHECK(rig.unmapped_events(guid) == 0);
    fgp_sdl2_shutdown(rig.ctx);
}

TEST_CASE("sdl2 backend: the bundled DB never replaces a mapping the pad already has") {
    TempDir exe;
    Rig rig("/user");
    REQUIRE(init_sdl());
    Virtual raw;
    REQUIRE(raw.attach_raw(0x1209, 0xF009, "fgp raw 9"));
    const std::string guid = raw.guid();
    exe.write(sb::kBundledFile, db_line(guid, "fgp bundled", "a:b1"));
    rig.fh.set_file(sb::kMappingFile, db_line(guid, "fgp user", "a:b0"), 1);
    sb::set_exe_dir_override(exe.slash().c_str());
    REQUIRE(fgp_sdl2_init(rig.ctx) == FGP_OK);
    CHECK(rig.logs_with(FGP_LOG_INFO, "mapped from gamecontrollerdb.bundled.txt") == 0);
    CHECK(rig.step().connected);
    CHECK(b0_is_south(rig, raw));
    fgp_sdl2_shutdown(rig.ctx);
}

TEST_CASE("sdl2 backend: a bundled candidate whose GUID is already mapped is left alone") {
    TempDir exe;
    Rig rig("/user");
    REQUIRE(init_sdl());
    Virtual raw;
    REQUIRE(raw.attach_raw(0x1209, 0xF00D, "fgp raw 13"));
    const std::string guid = raw.guid();
    /* same model, another name CRC (hex digits 4..7): SDL keeps the CRC as a crc: field and
       does not apply the mapping to this pad, but the bundled lookup ignores CRCs */
    std::string other = guid;
    other.replace(4, 4, guid.compare(4, 4, "abcd") == 0 ? "dcba" : "abcd");
    rig.fh.set_file(sb::kMappingFile, db_line(other, "fgp user crc", "a:b0"), 1);
    exe.write(sb::kBundledFile, db_line(other, "fgp bundled crc", "a:b1"));
    sb::set_exe_dir_override(exe.slash().c_str());
    REQUIRE(fgp_sdl2_init(rig.ctx) == FGP_OK);
    rig.step();
    char *m = SDL_GameControllerMappingForGUID(SDL_JoystickGetGUIDFromString(other.c_str()));
    REQUIRE(m);
    CHECK(std::string(m).find("fgp user crc") != std::string::npos);
    SDL_free(m);
    CHECK(rig.logs_with(FGP_LOG_INFO, "mapped from gamecontrollerdb.bundled.txt") == 0);
    CHECK_FALSE(dev::input(*rig.ctx).connected);
    CHECK(rig.unmapped_events(guid) == 1);
    fgp_sdl2_shutdown(rig.ctx);
}

TEST_CASE("sdl2 backend: search order exe dir < game dir < user dir") {
    TempCwd game;
    REQUIRE(game.ok);
    TempDir exe;
    Rig rig("/user");
    REQUIRE(init_sdl());
    Virtual raw;
    REQUIRE(raw.attach_raw(0x1209, 0xF00A, "fgp raw 10"));
    const std::string guid = raw.guid();
    sb::set_exe_dir_override(exe.slash().c_str());

    SUBCASE("exe dir only") {
        exe.write(sb::kMappingFile, db_line(guid, "fgp exe", "a:b0"));
        REQUIRE(fgp_sdl2_init(rig.ctx) == FGP_OK);
        CHECK(rig.logs_with(FGP_LOG_INFO, "gamecontrollerdb.txt (exe dir): 1 added") == 1);
        CHECK(b0_is_south(rig, raw));
    }
    SUBCASE("game dir beats exe dir") {
        exe.write(sb::kMappingFile, db_line(guid, "fgp exe", "a:b1"));
        game.write(sb::kMappingFile, db_line(guid, "fgp game", "a:b0"));
        REQUIRE(fgp_sdl2_init(rig.ctx) == FGP_OK);
        CHECK(rig.logs_with(FGP_LOG_INFO, "gamecontrollerdb.txt (exe dir): 1 added") == 1);
        CHECK(rig.logs_with(FGP_LOG_INFO, "gamecontrollerdb.txt (game dir): 0 added, 1 updated") ==
              1);
        CHECK(b0_is_south(rig, raw));
    }
    SUBCASE("user dir beats both") {
        exe.write(sb::kMappingFile, db_line(guid, "fgp exe", "a:b1"));
        game.write(sb::kMappingFile, db_line(guid, "fgp game", "a:b1"));
        rig.fh.set_file(sb::kMappingFile, db_line(guid, "fgp user", "a:b0"), 1);
        REQUIRE(fgp_sdl2_init(rig.ctx) == FGP_OK);
        CHECK(rig.logs_with(FGP_LOG_INFO, "(user dir): 0 added, 1 updated") == 1);
        CHECK(b0_is_south(rig, raw));
    }
    CHECK(rig.unmapped_events(guid) == 0);
    fgp_sdl2_shutdown(rig.ctx);
}

TEST_CASE("sdl2 backend: an exe dir that is the game dir is read once, as the game dir") {
    TempCwd game;
    REQUIRE(game.ok);
    Rig rig("/user");
    REQUIRE(init_sdl());
    game.write(sb::kMappingFile, "# one file\n");
    sb::set_exe_dir_override(game.slash().c_str());
    REQUIRE(fgp_sdl2_init(rig.ctx) == FGP_OK);
    CHECK(rig.logs_with(FGP_LOG_INFO, "gamecontrollerdb.txt (exe dir)") == 0);
    CHECK(rig.logs_with(FGP_LOG_INFO, "gamecontrollerdb.txt (game dir)") == 1);
    fgp_sdl2_shutdown(rig.ctx);
}

TEST_CASE("sdl2 backend: SDL_GAMECONTROLLERCONFIG still beats every file") {
    TempCwd game;
    REQUIRE(game.ok);
    TempDir exe;
    std::string guid;
    {
        /* the GUID first, so the variable can name it before SDL starts */
        REQUIRE(init_sdl());
        Virtual probe;
        REQUIRE(probe.attach_raw(0x1209, 0xF00B, "fgp raw 11"));
        guid = probe.guid();
        probe.detach();
        SDL_QuitSubSystem(SDL_INIT_JOYSTICK | SDL_INIT_GAMECONTROLLER);
    }
    const std::string env = db_line(guid, "fgp env", "a:b0");
    setenv("SDL_GAMECONTROLLERCONFIG", env.c_str(), 1);
    {
        Rig rig("/user");
        REQUIRE(init_sdl());
        Virtual v;
        REQUIRE(v.attach_raw(0x1209, 0xF00B, "fgp raw 11"));
        exe.write(sb::kMappingFile, db_line(guid, "fgp exe", "a:b1"));
        exe.write(sb::kBundledFile, db_line(guid, "fgp bundled", "a:b1"));
        game.write(sb::kMappingFile, db_line(guid, "fgp game", "a:b1"));
        rig.fh.set_file(sb::kMappingFile, db_line(guid, "fgp user", "a:b1"), 1);
        sb::set_exe_dir_override(exe.slash().c_str());
        REQUIRE(fgp_sdl2_init(rig.ctx) == FGP_OK);
        CHECK(rig.step().connected);
        CHECK(b0_is_south(rig, v));
        CHECK(rig.logs_with(FGP_LOG_INFO, "mapped from gamecontrollerdb.bundled.txt") == 0);
        fgp_sdl2_shutdown(rig.ctx);
    }
    unsetenv("SDL_GAMECONTROLLERCONFIG");
}

TEST_CASE("sdl2 backend: SDL_GAMECONTROLLERCONFIG_FILE maps a pad; the bundled DB leaves it") {
    TempDir exe, envdir;
    std::string guid;
    {
        REQUIRE(init_sdl());
        Virtual probe;
        REQUIRE(probe.attach_raw(0x1209, 0xF00C, "fgp raw 12"));
        guid = probe.guid();
        probe.detach();
        SDL_QuitSubSystem(SDL_INIT_JOYSTICK | SDL_INIT_GAMECONTROLLER);
    }
    envdir.write("env-db.txt", db_line(guid, "fgp env file", "a:b0"));
    setenv("SDL_GAMECONTROLLERCONFIG_FILE", (envdir.dir + "/env-db.txt").c_str(), 1);
    {
        Rig rig("/user");
        REQUIRE(init_sdl());
        Virtual v;
        REQUIRE(v.attach_raw(0x1209, 0xF00C, "fgp raw 12"));
        exe.write(sb::kBundledFile, db_line(guid, "fgp bundled", "a:b1"));
        sb::set_exe_dir_override(exe.slash().c_str());
        REQUIRE(fgp_sdl2_init(rig.ctx) == FGP_OK);
        CHECK(rig.step().connected);
        CHECK(b0_is_south(rig, v));
        CHECK(rig.logs_with(FGP_LOG_INFO, "mapped from gamecontrollerdb.bundled.txt") == 0);
        CHECK(rig.unmapped_events(guid) == 0);
        fgp_sdl2_shutdown(rig.ctx);
    }
    unsetenv("SDL_GAMECONTROLLERCONFIG_FILE");
}

TEST_CASE("sdl2 backend: without an override the exe dir is SDL_GetBasePath") {
    Rig rig("/user");
    REQUIRE(init_sdl());
    sb::set_exe_dir_override(nullptr);
    char *base = SDL_GetBasePath();
    REQUIRE(base);
    const std::string b = base;
    SDL_free(base);
    REQUIRE(fgp_sdl2_init(rig.ctx) == FGP_OK);
    /* the test binary's dir holds neither file */
    CHECK(rig.logs_with(FGP_LOG_DEBUG, std::string("no gamecontrollerdb.bundled.txt in the exe "
                                                   "dir (") +
                                           b + ")") == 1);
    fgp_sdl2_shutdown(rig.ctx);
}

#ifdef FGP_BUNDLED_GAMECONTROLLERDB
TEST_CASE("sdl2 bundled gamecontrollerdb.txt: SDL accepts every line for this platform") {
    REQUIRE(init_sdl());
    SDL_RWops *rw = SDL_RWFromFile(FGP_BUNDLED_GAMECONTROLLERDB, "rb");
    REQUIRE(rw);
    std::string text;
    char buf[4096];
    size_t n;
    while ((n = SDL_RWread(rw, buf, 1, sizeof buf)) > 0)
        text.append(buf, n);
    SDL_RWclose(rw);
    const std::vector<std::string> lines = sb::platform_lines(text.data(), text.size());
    CHECK(lines.size() > 100);
    const sb::DbCounts c = sb::add_mapping_text(text.data(), text.size());
    MESSAGE("bundled DB on " << std::string(SDL_GetPlatform()) << ": " << lines.size() << " lines, "
                             << c.added << " added, " << c.updated << " updated, " << c.rejected
                             << " rejected, " << c.other_platform << " other platforms");
    CHECK(c.rejected == 0);
    CHECK(c.added + c.updated == static_cast<int>(lines.size()));
    SDL_QuitSubSystem(SDL_INIT_JOYSTICK | SDL_INIT_GAMECONTROLLER);
}
#endif

#endif
