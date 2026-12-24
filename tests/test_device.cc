/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Device model and script device (L04). */

#include "doctest.h"

#include "core/ctx_internal.h"
#include "device/device.h"
#include "device/script.h"
#include "fake_host/fake_host.h"
#include "fallout_gamepad/fallout_gamepad.h"
#include "tuning/tunables.h"

#include <cmath>
#include <cstring>
#include <string>
#include <vector>

using namespace fgp_test;
namespace dev = fgp::device;
namespace scr = fgp::device::script;

namespace {

void collect(void *user, const char *json) {
    static_cast<std::vector<std::string> *>(user)->push_back(json);
}

constexpr uint64_t kPoll = 16000;

struct Rig {
    FakeHost fh;
    fgp_ctx *ctx = nullptr;
    uint64_t now = 0;
    std::vector<std::string> events;

    explicit Rig(uint32_t flags = 0) {
        fgp_host h = fh.host();
        fgp_init init;
        fgp_init_defaults(&init);
        init.profile = "fo2";
        init.flags = flags;
        ctx = fgp_create(&h, &init);
        REQUIRE(ctx);
        fgp_set_event_sink(ctx, collect, &events);
    }
    ~Rig() { fgp_destroy(ctx); }

    static fgp_device_state pad(int family = FGP_FAMILY_XBOX) {
        fgp_device_state d;
        std::memset(&d, 0, sizeof d);
        d.struct_size = sizeof d;
        d.connected = 1;
        d.family = family;
        return d;
    }
    void feed(int slot, const fgp_device_state &d) { fgp_feed_device(ctx, slot, &d); }
    const dev::Input &poll() {
        now += kPoll;
        fgp_tick(ctx, now);
        return dev::input(*ctx);
    }
    double tun(const char *key) { return fgp::tunables::get(*ctx, key, -1.0); }
    int release_all_events() const {
        int n = 0;
        for (const std::string &e : events)
            if (e.find("release_all") != std::string::npos)
                ++n;
        return n;
    }
};

float mag(float x, float y) {
    return std::sqrt(x * x + y * y);
}

} // namespace

TEST_CASE("radial deadzone rescales inner..outer to 0..1") {
    float x, y;
    dev::radial_deadzone(0.1f, 0.0f, 0.2f, 0.9f, &x, &y);
    CHECK(x == 0.0f);
    CHECK(y == 0.0f);
    dev::radial_deadzone(0.2f, 0.0f, 0.2f, 0.9f, &x, &y); /* exactly at inner */
    CHECK(mag(x, y) == 0.0f);
    dev::radial_deadzone(0.55f, 0.0f, 0.2f, 0.9f, &x, &y); /* halfway */
    CHECK(x == doctest::Approx(0.5f));
    dev::radial_deadzone(0.0f, -0.9f, 0.2f, 0.9f, &x, &y); /* at outer */
    CHECK(y == doctest::Approx(-1.0f));
    dev::radial_deadzone(0.8f, 0.8f, 0.2f, 0.9f, &x, &y); /* beyond outer, diagonal kept */
    CHECK(mag(x, y) == doctest::Approx(1.0f));
    CHECK(x == doctest::Approx(y));
    dev::radial_deadzone(0.5f, 0.0f, 0.4f, 0.4f, &x, &y); /* degenerate: hard threshold */
    CHECK(x == doctest::Approx(1.0f));
}

TEST_CASE("curve: 1.0 is bit-identical to the linear rescale") {
    Rig r;
    REQUIRE(r.tun("stick.curve") == 1.0);
    REQUIRE(fgp_tunable_set(r.ctx, "stick.l.deadzone", 0.15) == FGP_OK);
    REQUIRE(fgp_tunable_set(r.ctx, "stick.r.deadzone", 0.15) == FGP_OK);
    REQUIRE(fgp_tunable_set(r.ctx, "stick.l.outer_deadzone", 0.97) == FGP_OK);
    REQUIRE(fgp_tunable_set(r.ctx, "stick.r.outer_deadzone", 0.97) == FGP_OK);
    const float eng = static_cast<float>(r.tun("stick.menu_engage"));
    fgp_device_state d = Rig::pad();
    int n = 0, mismatches = 0;
    for (int iy = -100; iy <= 100; ++iy) {
        for (int ix = -100; ix <= 100; ++ix) {
            const float x = static_cast<float>(ix) * 0.01f, y = static_cast<float>(iy) * 0.01f;
            /* left gets (x, y), right gets (y, x): both sticks swept */
            d.axes[FGP_AXIS_LX] = x;
            d.axes[FGP_AXIS_LY] = y;
            d.axes[FGP_AXIS_RX] = y;
            d.axes[FGP_AXIS_RY] = x;
            /* neutral tick first so each menu-direction result starts from released */
            fgp_device_state z = Rig::pad();
            r.feed(0, z);
            r.poll();
            r.feed(0, d);
            const dev::Input &in = r.poll();
            float elx, ely, erx, ery;
            dev::radial_deadzone(x, y, 0.15f, 0.97f, &elx, &ely);
            dev::radial_deadzone(y, x, 0.15f, 0.97f, &erx, &ery);
            /* expected menu dirs from the linear value: dominant axis, engage from released */
            uint32_t emenu = 0, ers = 0;
            const float ax = std::fabs(elx), ay = std::fabs(ely);
            if (ay >= ax && -ely >= eng)
                emenu |= dev::kMenuUp;
            if (ay >= ax && ely >= eng)
                emenu |= dev::kMenuDown;
            if (ax > ay && -elx >= eng)
                emenu |= dev::kMenuLeft;
            if (ax > ay && elx >= eng)
                emenu |= dev::kMenuRight;
            const float rax = std::fabs(erx), ray = std::fabs(ery);
            if (ray >= rax && -ery >= eng)
                ers |= dev::kMenuUp;
            if (ray >= rax && ery >= eng)
                ers |= dev::kMenuDown;
            const bool same = std::memcmp(&in.lx, &elx, sizeof elx) == 0 &&
                              std::memcmp(&in.ly, &ely, sizeof ely) == 0 &&
                              std::memcmp(&in.rx, &erx, sizeof erx) == 0 &&
                              std::memcmp(&in.ry, &ery, sizeof ery) == 0 && in.menu_dirs == emenu &&
                              in.rs_menu_dirs == ers;
            if (!same) {
                ++mismatches;
                INFO("x=" << x << " y=" << y);
                CHECK(same);
            }
            ++n;
        }
    }
    CHECK(n == 201 * 201);
    CHECK(mismatches == 0);
}

TEST_CASE("curve: 2.0 at half the rescaled range gives a quarter, direction kept") {
    float x = 0.5f, y = 0.0f;
    dev::response_curve(&x, &y, 2.0f);
    CHECK(x == doctest::Approx(0.25f).epsilon(1e-6));
    CHECK(y == 0.0f);

    x = 0.3536f;
    y = 0.3536f;
    const float a0 = std::atan2(y, x);
    const float m0 = mag(x, y);
    dev::response_curve(&x, &y, 2.0f);
    CHECK(mag(x, y) == doctest::Approx(m0 * m0).epsilon(1e-6));
    CHECK(std::fabs(std::atan2(y, x) - a0) <= 1e-6f);

    x = 0.6f;
    y = -0.8f; /* magnitude 1 */
    dev::response_curve(&x, &y, 2.0f);
    CHECK(mag(x, y) == doctest::Approx(1.0f).epsilon(1e-6));
    CHECK(x == doctest::Approx(0.6f).epsilon(1e-6));

    x = 0.0f;
    y = 0.0f;
    dev::response_curve(&x, &y, 3.0f);
    CHECK(x == 0.0f);
    CHECK(y == 0.0f);

    /* exponent 1 does not touch the values */
    x = 0.123456f;
    y = -0.654321f;
    dev::response_curve(&x, &y, 1.0f);
    CHECK(x == 0.123456f);
    CHECK(y == -0.654321f);
}

TEST_CASE("curve: one shared exponent for both sticks, judged before the menu threshold") {
    Rig r;
    REQUIRE(fgp_tunable_set(r.ctx, "stick.curve", 2.0) == FGP_OK);
    REQUIRE(fgp_tunable_set(r.ctx, "stick.menu_engage", 0.5) == FGP_OK);
    const float dz = static_cast<float>(r.tun("stick.l.deadzone"));
    const float outer = static_cast<float>(r.tun("stick.l.outer_deadzone"));
    const float rdz = static_cast<float>(r.tun("stick.r.deadzone"));
    const float router = static_cast<float>(r.tun("stick.r.outer_deadzone"));
    fgp_device_state d = Rig::pad();
    d.axes[FGP_AXIS_LX] = dz + 0.6f * (outer - dz);
    d.axes[FGP_AXIS_RX] = rdz + 0.6f * (router - rdz);
    r.feed(0, d);
    const dev::Input &in = r.poll();
    CHECK(in.lx == doctest::Approx(0.36f).epsilon(1e-4));
    CHECK(in.ly == 0.0f);
    CHECK((in.menu_dirs & dev::kMenuRight) == 0);
    CHECK(in.rx == doctest::Approx(0.36f).epsilon(1e-4)); /* the same curve on the right stick */
    CHECK(in.ry == 0.0f);

    /* the old per-stick names reach the shared exponent (F3 back-compat) */
    REQUIRE(fgp_tunable_set(r.ctx, "stick.r.curve", 1.0) == FGP_OK);
    CHECK(r.tun("stick.curve") == 1.0);
    r.feed(0, d);
    const dev::Input &lin = r.poll();
    CHECK(lin.lx == doctest::Approx(0.6f).epsilon(1e-4));
    CHECK(lin.rx == doctest::Approx(0.6f).epsilon(1e-4));
}

TEST_CASE("hysteresis helper") {
    CHECK_FALSE(dev::hysteresis(false, 0.34f, 0.35f, 0.2f));
    CHECK(dev::hysteresis(false, 0.35f, 0.35f, 0.2f));
    CHECK(dev::hysteresis(true, 0.2f, 0.35f, 0.2f));
    CHECK_FALSE(dev::hysteresis(true, 0.19f, 0.35f, 0.2f));
}

TEST_CASE("trigger hysteresis engages and releases at the tunable values") {
    Rig r;
    const float eng = static_cast<float>(r.tun("trigger.engage"));
    const float rel = static_cast<float>(r.tun("trigger.release"));
    REQUIRE(eng > rel);
    fgp_device_state d = Rig::pad();
    auto at = [&](float v) {
        d.axes[FGP_AXIS_RT] = v;
        r.feed(0, d);
        return r.poll().rt_down;
    };
    CHECK_FALSE(at(0.0f));
    CHECK_FALSE(at(eng - 0.01f));
    CHECK(at(eng));
    CHECK(at(rel + 0.01f)); /* between the thresholds: stays down */
    CHECK_FALSE(at(rel - 0.01f));
    CHECK_FALSE(at(eng - 0.01f)); /* and stays up */
    CHECK_FALSE(r.poll().lt_down);
}

TEST_CASE("menu stick directions use hysteresis from the tunables") {
    Rig r;
    const float eng = static_cast<float>(r.tun("stick.menu_engage"));
    const float rel = static_cast<float>(r.tun("stick.menu_release"));
    const float dz = static_cast<float>(r.tun("stick.l.deadzone"));
    const float outer = static_cast<float>(r.tun("stick.l.outer_deadzone"));
    REQUIRE(eng > rel);
    fgp_device_state d = Rig::pad();
    /* raw deflection that rescales to a wanted logical value */
    auto raw = [&](float logical) { return dz + logical * (outer - dz); };
    auto right_at = [&](float logical) {
        d.axes[FGP_AXIS_LX] = raw(logical);
        r.feed(0, d);
        return (r.poll().menu_dirs & dev::kMenuRight) != 0;
    };
    CHECK_FALSE(right_at(eng - 0.02f));
    CHECK(right_at(eng + 0.01f));
    CHECK(right_at(rel + 0.02f));
    CHECK_FALSE(right_at(rel - 0.02f));
    CHECK_FALSE(right_at(eng - 0.02f));
    /* up is -y; a diagonal engages only its dominant axis */
    d.axes[FGP_AXIS_LX] = raw(eng + 0.3f) * 0.7f;
    d.axes[FGP_AXIS_LY] = -raw(eng + 0.3f);
    r.feed(0, d);
    const uint32_t dirs = r.poll().menu_dirs;
    CHECK((dirs & dev::kMenuUp) != 0);
    CHECK((dirs & dev::kMenuDown) == 0);
}

TEST_CASE("stick output is deadzoned and rescaled; right stick has its own zones") {
    Rig r;
    const float dz = static_cast<float>(r.tun("stick.r.deadzone"));
    const float outer = static_cast<float>(r.tun("stick.r.outer_deadzone"));
    fgp_device_state d = Rig::pad();
    d.axes[FGP_AXIS_RX] = dz * 0.9f;
    r.feed(0, d);
    CHECK(r.poll().rx == 0.0f);
    d.axes[FGP_AXIS_RX] = dz + (outer - dz) * 0.5f;
    r.feed(0, d);
    CHECK(r.poll().rx == doctest::Approx(0.5f));
    d.axes[FGP_AXIS_RX] = 1.0f; /* beyond outer */
    r.feed(0, d);
    CHECK(r.poll().rx == doctest::Approx(1.0f));
}

TEST_CASE("two pads merge into one input state") {
    Rig r;
    fgp_device_state a = Rig::pad(), b = Rig::pad(FGP_FAMILY_PLAYSTATION);
    a.buttons = 1u << FGP_BTN_SOUTH;
    b.buttons = 1u << FGP_BTN_EAST;
    a.axes[FGP_AXIS_LT] = 0.4f;
    b.axes[FGP_AXIS_LT] = 0.8f;
    a.axes[FGP_AXIS_LX] = 0.5f;
    b.axes[FGP_AXIS_LX] = -1.0f;
    r.feed(0, a);
    r.feed(3, b);
    const dev::Input &in = r.poll();
    CHECK(in.connected);
    CHECK(in.buttons == ((1u << FGP_BTN_SOUTH) | (1u << FGP_BTN_EAST)));
    CHECK(in.lt == doctest::Approx(0.8f));
    CHECK(in.lx < -0.9f); /* the larger deflection wins */
    CHECK(dev::buttons_pressed(*r.ctx) == in.buttons);
    r.poll();
    CHECK(dev::buttons_pressed(*r.ctx) == 0u);
}

TEST_CASE("glyph family follows the last pad used") {
    Rig r;
    fgp_device_state xb = Rig::pad(FGP_FAMILY_XBOX), ps = Rig::pad(FGP_FAMILY_PLAYSTATION);
    r.feed(0, xb);
    r.feed(1, ps);
    CHECK(r.poll().family == FGP_FAMILY_XBOX); /* first connected, nothing pressed */
    ps.buttons = 1u << FGP_BTN_SOUTH;
    r.feed(1, ps);
    CHECK(r.poll().family == FGP_FAMILY_PLAYSTATION);
    xb.buttons = 1u << FGP_BTN_NORTH;
    r.feed(0, xb);
    CHECK(r.poll().family == FGP_FAMILY_XBOX);
    /* holding a button on the other pad is not new activity */
    r.feed(1, ps);
    CHECK(r.poll().family == FGP_FAMILY_XBOX);
}

TEST_CASE("drift inside the deadzone never counts as activity") {
    Rig r;
    fgp_device_state xb = Rig::pad(FGP_FAMILY_XBOX), ps = Rig::pad(FGP_FAMILY_PLAYSTATION);
    const float dz = static_cast<float>(r.tun("stick.l.deadzone"));
    r.feed(0, xb);
    r.feed(1, ps);
    xb.buttons = 1u << FGP_BTN_SOUTH;
    r.feed(0, xb);
    r.poll();
    xb.buttons = 0;
    r.feed(0, xb);
    r.poll();
    ps.axes[FGP_AXIS_LX] = dz * 0.9f;
    ps.axes[FGP_AXIS_RY] = -dz * 0.9f;
    ps.axes[FGP_AXIS_RT] = 0.01f;
    r.feed(1, ps);
    const dev::Input &in = r.poll();
    CHECK_FALSE(in.activity);
    CHECK(in.family == FGP_FAMILY_XBOX);
    CHECK(in.lx == 0.0f);
    CHECK(in.menu_dirs == 0u);
    ps.axes[FGP_AXIS_LX] = dz * 1.2f; /* out of the deadzone: activity */
    r.feed(1, ps);
    const dev::Input &in2 = r.poll();
    CHECK(in2.activity);
    CHECK(in2.family == FGP_FAMILY_PLAYSTATION);
}

TEST_CASE("disconnect emits release_all and runs the reset hooks") {
    Rig r;
    fgp_device_state a = Rig::pad();
    a.buttons = 1u << FGP_BTN_SOUTH;
    r.feed(0, a);
    CHECK(r.poll().connected);
    CHECK(r.release_all_events() == 0);
    fgp_feed_device(r.ctx, 0, nullptr);
    const dev::Input &in = r.poll();
    CHECK_FALSE(in.connected);
    CHECK(in.buttons == 0u);
    CHECK(r.release_all_events() == 1);
    CHECK(dev::disconnect_count(*r.ctx) == 1u);
    r.poll();
    CHECK(r.release_all_events() == 1); /* once, not every poll */
    /* connected = 0 in a fed struct is a disconnect too */
    r.feed(2, Rig::pad());
    r.poll();
    fgp_device_state gone = Rig::pad();
    gone.connected = 0;
    r.feed(2, gone);
    r.poll();
    CHECK(r.release_all_events() == 2);
}

TEST_CASE("device: note_unmapped is once per GUID and carries the pad's ids") {
    Rig r;
    r.poll();
    CHECK(dev::unmapped_count(*r.ctx) == 0u);
    CHECK(dev::note_unmapped(*r.ctx, "03000000aa", "Odd \"Pad\"", 0x1209, 0xF001));
    CHECK(dev::unmapped_count(*r.ctx) == 1u);
    CHECK_FALSE(dev::note_unmapped(*r.ctx, "03000000aa", "Odd \"Pad\"", 0x1209, 0xF001));
    CHECK(dev::unmapped_count(*r.ctx) == 1u);
    int n = 0;
    for (const std::string &e : r.events) {
        if (e.find("device.unmapped") == std::string::npos)
            continue;
        ++n;
        CHECK(e == "{\"event\":\"device.unmapped\",\"guid\":\"03000000aa\",\"name\":\"Odd "
                   "\\\"Pad\\\"\",\"vendor_id\":4617,\"product_id\":61441}");
    }
    CHECK(n == 1);
    CHECK(dev::note_unmapped(*r.ctx, "03000000bb", nullptr, 0, 0));
    CHECK(dev::unmapped_count(*r.ctx) == 2u);
    CHECK_FALSE(dev::note_unmapped(*r.ctx, nullptr, "x", 0, 0));
    char *json = nullptr;
    REQUIRE(fgp_debug_state_json(r.ctx, &json) == FGP_OK);
    CHECK(std::string(json).find("\"unmapped\":2") != std::string::npos);
    fgp_free(json);
}

TEST_CASE("script device timelines produce the expected per-poll states") {
    Rig r;
    r.poll();
    CHECK_FALSE(scr::active(*r.ctx));
    CHECK_FALSE(scr::press(*r.ctx, FGP_BTN_SOUTH)); /* no script running */
    scr::begin(*r.ctx);
    CHECK(scr::active(*r.ctx));
    const uint32_t A = 1u << FGP_BTN_SOUTH, B = 1u << FGP_BTN_EAST;

    /* one-poll tap now */
    REQUIRE(scr::press(*r.ctx, FGP_BTN_SOUTH));
    REQUIRE(scr::hold(*r.ctx, FGP_BTN_EAST, 3 * kPoll, 2 * kPoll)); /* down on polls 2..4 */
    REQUIRE(scr::trigger(*r.ctx, 1, 1.0f, 2 * kPoll, 0));
    REQUIRE(scr::stick(*r.ctx, 0, 1.0f, 0.0f, kPoll, 4 * kPoll));
    CHECK(scr::pending(*r.ctx) == 4);

    std::vector<uint32_t> buttons;
    std::vector<bool> rt, right;
    for (int i = 0; i < 8; ++i) {
        const dev::Input &in = r.poll();
        buttons.push_back(in.buttons);
        rt.push_back(in.rt_down);
        right.push_back((in.menu_dirs & dev::kMenuRight) != 0);
    }
    CHECK(buttons == std::vector<uint32_t>{A, 0, B, B, B, 0, 0, 0});
    CHECK(rt == std::vector<bool>{true, true, false, false, false, false, false, false});
    CHECK(right == std::vector<bool>{false, false, false, false, true, false, false, false});
    CHECK(scr::pending(*r.ctx) == 0);
    CHECK(dev::input(*r.ctx).connected); /* the script pad stays connected while active */
    CHECK(dev::input(*r.ctx).family == FGP_FAMILY_XBOX);
}

TEST_CASE("script entries clamp and validate their arguments") {
    Rig r;
    scr::begin(*r.ctx, FGP_FAMILY_PLAYSTATION);
    CHECK_FALSE(scr::stick(*r.ctx, 2, 0, 0, 0));
    CHECK_FALSE(scr::trigger(*r.ctx, -1, 0.5f, 0));
    CHECK_FALSE(scr::press(*r.ctx, static_cast<fgp_button>(FGP_BTN_COUNT)));
    CHECK(scr::stick(*r.ctx, 1, 0.0f, -5.0f, kPoll));
    CHECK(r.poll().ry == doctest::Approx(-1.0f).epsilon(0.001));
    for (int i = 0; i < dev::kScriptMaxEntries; ++i)
        scr::press(*r.ctx, FGP_BTN_SOUTH, 100 * kPoll);
    CHECK_FALSE(scr::press(*r.ctx, FGP_BTN_SOUTH)); /* queue full */
    scr::clear(*r.ctx);
    CHECK(scr::pending(*r.ctx) == 0);
}

TEST_CASE("real-device input is ignored while a script runs") {
    SUBCASE("gated by the device layer") {
        Rig r;
        fgp_device_state real = Rig::pad(FGP_FAMILY_NINTENDO);
        real.buttons = 1u << FGP_BTN_NORTH;
        real.axes[FGP_AXIS_RX] = 1.0f;
        r.feed(0, real);
        r.feed(1, real);
        CHECK(r.poll().buttons == real.buttons);
        scr::begin(*r.ctx);
        r.feed(0, real);
        r.feed(1, real);
        const dev::Input &in = r.poll();
        CHECK(in.buttons == 0u);
        CHECK(in.rx == 0.0f);
        /* the real pad was the last one used; the idle script pad is no activity */
        CHECK(in.family == FGP_FAMILY_NINTENDO);
        CHECK_FALSE(r.ctx->devices[1].connected);
        scr::press(*r.ctx, FGP_BTN_SOUTH);
        r.feed(0, real);
        CHECK(r.poll().buttons == (1u << FGP_BTN_SOUTH));
        /* script ends: real devices count again */
        scr::end(*r.ctx);
        r.feed(0, real);
        CHECK(r.poll().buttons == real.buttons);
    }
    SUBCASE("FGP_IF_DISABLE_REAL_DEVICES drops fgp_feed_device at the source") {
        Rig r(FGP_IF_DISABLE_REAL_DEVICES);
        scr::begin(*r.ctx);
        fgp_device_state real = Rig::pad();
        real.buttons = 1u << FGP_BTN_NORTH;
        r.feed(0, real);
        CHECK(r.poll().buttons == 0u);
        scr::hold(*r.ctx, FGP_BTN_WEST, 2 * kPoll);
        r.feed(0, real);
        CHECK(r.poll().buttons == (1u << FGP_BTN_WEST));
    }
}

TEST_CASE("script begin and end are boundaries: ending releases the script pad") {
    Rig r;
    scr::begin(*r.ctx);
    scr::hold(*r.ctx, FGP_BTN_SOUTH, 100 * kPoll);
    CHECK(r.poll().buttons != 0u);
    scr::end(*r.ctx);
    CHECK_FALSE(scr::active(*r.ctx));
    const dev::Input &in = r.poll();
    CHECK(in.buttons == 0u);
    CHECK_FALSE(in.connected);
    CHECK(r.release_all_events() == 1); /* the script pad disconnecting */
}
