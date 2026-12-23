/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* G02 / G02c: glyph badges and toasts (overlay/hud.h): badges on the focused control and on
 * buttons with their own shortcut, "[A] <verb>" beside the world focus' name label, the
 * fallback ladder's A badge; no hint bar (owner decision 2026-12-19). Pixel goldens of
 * overlay-only output (our own art and the built-in font; no game pixels). */

#include "doctest.h"

#include "bind_rig.h"
#include "cJSON.h"
#include "config/embedded.h"
#include "device/device.h"
#include "fake_host/snapshot.h"
#include "focus/runtime.h"
#include "input/bindings.h"
#include "overlay/glyphs.h"
#include "overlay/hud.h"
#include "overlay_test_util.h"
#include "widgets/libscreens.h"
#include "widgets/wheel.h"
#include "world/focus.h"

#ifdef FGP_TEST_SDL2
#include "fallout_gamepad/fallout_gamepad_sdl2.h"
#include <SDL.h>
#endif

#include <cstring>
#include <string>

using bindtest::Rig;
namespace hud = fgp::overlay::hud;
namespace fv = fgp::focus;

namespace {

/* Rig without the host text rasteriser (the built-in font draws the words) and, optionally,
 * with a user dir. */
struct HudRig : Rig {
    explicit HudRig(const std::vector<std::string> &docs = {}, const char *user_dir = nullptr,
                    bool host_font = false)
        : Rig(docs, true, user_dir) {
        if (!host_font) {
            /* the context copied the vtable at creation: patch the copy */
            ctx->host.rasterize_text = nullptr;
        }
    }
    void pad_mode() { click(FGP_BTN_GUIDE); }
    void mainmenu(int w = 1280, int h = 720) {
        std::string err;
        REQUIRE_MESSAGE(
            fgp_test::load_snapshot_file(
                fh, std::string(FGP_FIXTURE_DIR) + "/snapshots/e03-mainmenu-fo2.json", &err),
            err);
        fh.state.screen_w = w;
        fh.state.screen_h = h;
        fh.int_queries["saves.exist"] = 0;
    }
    void world() {
        fh.windows.clear();
        fh.screen_tag.clear();
        fh.state.player_tile = 5000;
        fh.state.player_x = 640;
        fh.state.player_y = 300;
        fh.state.screen_w = 1280;
        fh.state.screen_h = 720;
        fh.state.map_generation = 1;
        fh.add_window(3, {320, 620, 640, 100}, "ifacebar");
        REQUIRE(fgp_tunable_set(ctx, "ambient.enabled", 0) == FGP_OK);
        fgp_test::FakeObject f;
        std::memset(&f.obj, 0, sizeof f.obj);
        f.obj.handle = 7;
        f.obj.kind = FGP_OBJ_DOOR;
        f.obj.flags = FGP_OF_ON_SCREEN | FGP_OF_HAS_DEFAULT_ACTION;
        f.obj.hot_x = 700;
        f.obj.hot_y = 260;
        f.obj.sprite_rect = {690, 230, 20, 40};
        f.obj.hex_distance = 3;
        std::snprintf(f.obj.name, sizeof f.obj.name, "Door");
        std::snprintf(f.target.name, sizeof f.target.name, "Door");
        std::snprintf(f.target.verb, sizeof f.target.verb, "Open");
        fh.objects.push_back(f);
    }
    std::string badge() const { return hud::world_badge(*ctx); }
    int toasts() const {
        int n = 0;
        for (const std::string &e : events)
            n += e.find("\"event\":\"toast\"") != std::string::npos;
        return n;
    }
    /* glyph commands drawn with this tint (rims excluded) */
    int glyphs_tinted(uint32_t rgba) const {
        int n = 0;
        for (int i = 0; i < ctx->draw_list.cmd_count; ++i) {
            const fgp_draw_cmd &c = ctx->draw_list.cmds[i];
            n += c.op == FGP_DRAW_GLYPH && c.image_id == 2 && c.rgba == rgba;
        }
        return n;
    }
};

const uint32_t kAmber = 0xFFB000FFu, kGreen = 0x5CD65CFFu;

/* Source rect (in the uploaded atlas) of the first glyph command with this tint. */
fgp_rect src_tinted(const HudRig &r, uint32_t rgba) {
    for (int i = 0; i < r.ctx->draw_list.cmd_count; ++i) {
        const fgp_draw_cmd &c = r.ctx->draw_list.cmds[i];
        if (c.op == FGP_DRAW_GLYPH && c.image_id == 2 && c.rgba == rgba)
            return c.src;
    }
    return fgp_rect{-1, -1, 0, 0};
}

/* Atlas upload scale, from a drawn glyph and its 1x rect. */
bool is_glyph(const fgp_rect &src, const char *family, const char *id) {
    fgp_rect want;
    if (!fgp::overlay::embedded_atlas().find("mono", family, id, &want) || want.w <= 0)
        return false;
    const int n = src.w / want.w;
    return n >= 1 && src.x == want.x * n && src.y == want.y * n;
}

} // namespace

/* ---- data ---------------------------------------------------------------------------- */

TEST_CASE("hud: the embedded atlas loads") {
    const fgp::overlay::GlyphAtlas &a = fgp::overlay::embedded_atlas();
    REQUIRE(a.loaded());
    CHECK(a.everywhere("a"));
    CHECK(a.everywhere("dpad"));
    CHECK(a.everywhere("arrow_left"));
    CHECK(!a.everywhere("touchpad"));
    fgp_rect r;
    REQUIRE(a.find("mono", "xbox", "lb", &r));
    CHECK(r.w == 15);
    CHECK(r.h == 9);
    for (int s = 1; s <= 3; ++s) {
        int w = 0, h = 0;
        REQUIRE(fgp::overlay::embedded_atlas_pixels(s, &w, &h));
        CHECK(w == a.width() * s);
        CHECK(h == a.height() * s);
    }
}

/* ---- screens with a graph --------------------------------------------------------------- */

TEST_CASE("hud: nothing is drawn until the pad is used (mouse mode looks original)") {
    HudRig r;
    r.mainmenu();
    r.run(200);
    CHECK(hud::badge_count(*r.ctx) == 0);
    r.pad_mode();
    r.tick();
    CHECK(hud::badge_count(*r.ctx) == 1);
}

TEST_CASE("hud: main menu: the A badge sits on the focused round button, amber, with a rim") {
    HudRig r;
    r.mainmenu();
    r.pad_mode();
    r.tick();
    fv::FocusInfo fi;
    REQUIRE(fv::current(*r.ctx, &fi));
    CHECK(fi.screen->nodes[size_t(fi.node)].id == "new");
    bool found = false;
    for (int i = 0; i < r.ctx->draw_list.cmd_count; ++i) {
        const fgp_draw_cmd &c = r.ctx->draw_list.cmds[i];
        if (c.op != FGP_DRAW_GLYPH || c.rgba != kAmber)
            continue;
        /* centred on the 39x39 button */
        CHECK(c.rect.w == 11);
        CHECK(c.rect.x + c.rect.w / 2 == fi.rect.x + fi.rect.w / 2);
        CHECK(c.rect.y + c.rect.h / 2 == fi.rect.y + fi.rect.h / 2);
        found = true;
    }
    CHECK(found);
    CHECK(r.glyphs_tinted(0x101010FFu) >= 8); /* rim copies */
    /* focus moves, the badge follows; nothing else is drawn (no list of bindings) */
    r.click(FGP_BTN_DPAD_DOWN);
    REQUIRE(fv::current(*r.ctx, &fi));
    CHECK(fi.screen->nodes[size_t(fi.node)].id == "load");
    CHECK(hud::badge_count(*r.ctx) == 1);
    CHECK(r.glyphs_tinted(kAmber) == 1);
    CHECK(r.glyphs_tinted(kGreen) == 0);
}

TEST_CASE("hud: overlay.badges off draws no badge; View does nothing") {
    HudRig r;
    r.mainmenu();
    r.pad_mode();
    r.tick();
    CHECK(hud::badge_count(*r.ctx) == 1);
    REQUIRE(fgp_tunable_set(r.ctx, "overlay.badges", 0) == FGP_OK);
    r.tick();
    CHECK(hud::badge_count(*r.ctx) == 0);
    REQUIRE(fgp_tunable_set(r.ctx, "overlay.badges", 1) == FGP_OK);
    r.down(FGP_BTN_BACK);
    r.run(500);
    CHECK(hud::badge_count(*r.ctx) == 1);
    r.up(FGP_BTN_BACK);
    r.tick();
}

TEST_CASE("hud: large badges double the badge; the coloured style draws untinted") {
    HudRig r;
    r.mainmenu();
    r.pad_mode();
    REQUIRE(fgp_tunable_set(r.ctx, "overlay.large_badges", 1) == FGP_OK);
    REQUIRE(fgp_tunable_set(r.ctx, "overlay.glyph_style", 1) == FGP_OK);
    r.tick();
    int big = 0;
    for (int i = 0; i < r.ctx->draw_list.cmd_count; ++i) {
        const fgp_draw_cmd &c = r.ctx->draw_list.cmds[i];
        if (c.op == FGP_DRAW_GLYPH && c.image_id == 2 && c.rect.w == 22)
            ++big;
    }
    CHECK(big >= 9); /* the A badge and its rim */
    CHECK(r.glyphs_tinted(0xFFFFFFFFu) >= 1);
    CHECK(r.glyphs_tinted(kAmber) == 0);
    bool at2 = false;
    for (int i = 0; i < r.ctx->draw_list.image_count; ++i)
        at2 = at2 || (r.ctx->draw_list.images[i].id == 2 &&
                      r.ctx->draw_list.images[i].w == fgp::overlay::embedded_atlas().width() * 2);
    CHECK(at2);
}

TEST_CASE("hud: swapped confirm/cancel shows the button the pad must press") {
    HudRig r({R"({"bindings": {"remap": {"a": "b", "b": "a"}}})"});
    r.mainmenu();
    r.pad_mode();
    r.tick();
    CHECK(is_glyph(src_tinted(r, kAmber), "generic", "b")); /* the rig's pad is generic */
}

namespace {

/* swap_sticks of embedded preset `name`, following its "extends" chain. */
bool preset_swaps_sticks(const std::string &name) {
    const fgp::embedded::File *f = fgp::embedded::find(("bindings/" + name + ".json").c_str());
    REQUIRE_MESSAGE(f, name);
    cJSON *root = cJSON_Parse(reinterpret_cast<const char *>(f->data));
    REQUIRE(root);
    const cJSON *sw = cJSON_GetObjectItemCaseSensitive(root, "swap_sticks");
    const cJSON *ext = cJSON_GetObjectItemCaseSensitive(root, "extends");
    bool swap = false;
    if (cJSON_IsBool(sw))
        swap = cJSON_IsTrue(sw);
    else if (cJSON_IsString(ext) && name != ext->valuestring)
        swap = preset_swaps_sticks(ext->valuestring);
    cJSON_Delete(root);
    return swap;
}

} // namespace

TEST_CASE("hud: stick glyphs name the physical stick under every binding preset (B2)") {
    int swapping = 0;
    for (const fgp::embedded::File *f = fgp::embedded::kFiles; f->path; ++f) {
        const std::string path = f->path;
        if (path.rfind("bindings/", 0) != 0 || path.size() < 15 ||
            path.compare(path.size() - 5, 5, ".json") != 0)
            continue;
        const std::string name = path.substr(9, path.size() - 14);
        const bool swap = preset_swaps_sticks(name);
        swapping += swap;
        HudRig r({R"({"bindings":{"preset":")" + name + R"("}})"});
        r.tick();
        REQUIRE(std::string(fgp::bindings::preset(*r.ctx)) == name);
        INFO("preset " << name << std::string(swap ? " (swaps sticks)" : ""));
        auto other = [swap](const char *ls, const char *rs) { return swap ? rs : ls; };
        /* logical inputs: the left-stick directions and the right stick's steps */
        CHECK(hud::glyph_for(*r.ctx, "ls_up") == other("ls_up", "rs_up"));
        CHECK(hud::glyph_for(*r.ctx, "ls_down") == other("ls_down", "rs_down"));
        CHECK(hud::glyph_for(*r.ctx, "ls_left") == other("ls_left", "rs_left"));
        CHECK(hud::glyph_for(*r.ctx, "ls_right") == other("ls_right", "rs_right"));
        CHECK(hud::glyph_for(*r.ctx, "rs_up") == other("rs_up", "ls_up"));
        CHECK(hud::glyph_for(*r.ctx, "rs_down") == other("rs_down", "ls_down"));
        CHECK(hud::glyph_for(*r.ctx, "l3") == other("ls_click", "rs_click"));
        CHECK(hud::glyph_for(*r.ctx, "r3") == other("rs_click", "ls_click"));
        /* whole-stick atlas ids (the scroll controls' RS badge) */
        CHECK(hud::glyph_for(*r.ctx, "ls") == other("ls", "rs"));
        CHECK(hud::glyph_for(*r.ctx, "rs") == other("rs", "ls"));
        CHECK(hud::glyph_for(*r.ctx, "ls_click") == other("ls_click", "rs_click"));
        CHECK(hud::glyph_for(*r.ctx, "rs_click") == other("rs_click", "ls_click"));
        /* not sticks: unchanged */
        CHECK(hud::glyph_for(*r.ctx, "dpad") == "dpad");
        CHECK(hud::glyph_for(*r.ctx, "dpad_up") == "dpad_up");
    }
    CHECK(swapping >= 1); /* southpaw */
    /* every glyph the swap can name has art in every family */
    for (const char *fam : {"xbox", "playstation", "nintendo", "deck", "generic"})
        for (const char *id : {"rs_up", "rs_down", "rs_left", "rs_right"}) {
            fgp_rect g;
            CHECK_MESSAGE(fgp::overlay::embedded_atlas().find("mono", fam, id, &g),
                          fam << " " << id);
            CHECK_MESSAGE(fgp::overlay::embedded_atlas().find("coloured", fam, id, &g),
                          fam << " " << id);
        }
}

TEST_CASE("hud: the glyph family follows overlay.glyph_set") {
    HudRig r;
    r.mainmenu();
    r.pad_mode();
    r.tick();
    CHECK(is_glyph(src_tinted(r, kAmber), "generic", "a")); /* auto: the rig's generic pad */
    REQUIRE(fgp_tunable_set(r.ctx, "overlay.glyph_set", 1) == FGP_OK); /* xbox */
    r.tick();
    CHECK(is_glyph(src_tinted(r, kAmber), "xbox", "a"));
    REQUIRE(fgp_tunable_set(r.ctx, "overlay.glyph_set", 2) == FGP_OK); /* playstation */
    r.tick();
    CHECK(is_glyph(src_tinted(r, kAmber), "playstation", "a"));
    REQUIRE(fgp_tunable_set(r.ctx, "overlay.glyph_set", 3) == FGP_OK); /* nintendo */
    r.tick();
    CHECK(is_glyph(src_tinted(r, kAmber), "nintendo", "a"));
}

TEST_CASE("hud: a button with its own shortcut always wears it; focused, A goes beside it") {
    /* Controller settings: Done is what B does, so it wears B all the time */
    HudRig r;
    r.fh.state.screen_w = 640;
    r.fh.state.screen_h = 480;
    r.pad_mode();
    REQUIRE(fgp::libscreens::open(*r.ctx, "controller"));
    r.tick();
    r.tick();
    fv::LiveView lv;
    REQUIRE(fv::live_view(*r.ctx, &lv));
    int done = -1;
    for (size_t i = 0; i < lv.screen->nodes.size(); ++i)
        if (lv.screen->nodes[i].glyph.always == "nav.back")
            done = static_cast<int>(i);
    REQUIRE(done >= 0);
    fgp_rect done_rect{0, 0, 0, 0};
    for (const fv::Resolved &x : *lv.res)
        if (x.node == done)
            done_rect = x.rect;
    REQUIRE(done_rect.w > 0);
    auto glyphs_in = [&](uint32_t tint) {
        std::vector<fgp_rect> v;
        for (int i = 0; i < r.ctx->draw_list.cmd_count; ++i) {
            const fgp_draw_cmd &c = r.ctx->draw_list.cmds[i];
            if (c.op == FGP_DRAW_GLYPH && c.image_id == 2 && c.rgba == tint &&
                c.rect.x + c.rect.w > done_rect.x && c.rect.x < done_rect.x + done_rect.w &&
                c.rect.y + c.rect.h > done_rect.y && c.rect.y < done_rect.y + done_rect.h)
                v.push_back(c.rect);
        }
        return v;
    };
    REQUIRE(glyphs_in(kGreen).size() == 1); /* B, while something else is focused */
    CHECK(is_glyph(src_tinted(r, kGreen), "generic", "b"));
    /* walk the focus onto Done: A appears beside B, not on top of it */
    for (int i = 0; i < 20; ++i) {
        fv::FocusInfo fi;
        if (fv::current(*r.ctx, &fi) && fi.node == done)
            break;
        r.click(FGP_BTN_DPAD_DOWN);
    }
    fv::FocusInfo fi;
    REQUIRE(fv::current(*r.ctx, &fi));
    REQUIRE(fi.node == done);
    const std::vector<fgp_rect> b = glyphs_in(kGreen), a = glyphs_in(kAmber);
    REQUIRE(b.size() == 1);
    REQUIRE(a.size() == 1);
    CHECK(a[0].x >= b[0].x + b[0].w);
}

TEST_CASE("hud: a focused button wearing only its shortcut still gets A beside it") {
    fgp::focus::Node n;
    n.activate.kind = fgp::focus::ActKind::Click;
    n.glyph.always = "nav.secondary"; /* e.g. Barter in dialogue: X always */
    CHECK(fgp::focus::focus_badge_action(n) == "nav.activate");
    n.glyph.focus = "nav.tertiary";
    CHECK(fgp::focus::focus_badge_action(n) == "nav.tertiary");
    n.glyph.focus.clear();
    n.activate.kind = fgp::focus::ActKind::None;
    CHECK(fgp::focus::focus_badge_action(n).empty());
    n.activate.kind = fgp::focus::ActKind::Click;
    n.glyph.always.clear(); /* no badge at all stays no badge */
    CHECK(fgp::focus::focus_badge_action(n).empty());
}

/* ---- world ------------------------------------------------------------------------------- */

TEST_CASE("hud: world: [A] <verb> beside the focused thing's name label, nothing else") {
    HudRig r;
    r.world();
    r.tick();
    r.pad_mode();
    CHECK(r.badge().empty()); /* no focus yet */
    fgp::world::focus::choose(*r.ctx, 7, fgp::world::focus::Source::Step);
    r.tick();
    CHECK(r.badge() == "a Open");
    fgp_rect lr;
    REQUIRE(fgp::world::focus::label_rect(*r.ctx, &lr));
    bool beside = false;
    for (int i = 0; i < r.ctx->draw_list.cmd_count; ++i) {
        const fgp_draw_cmd &c = r.ctx->draw_list.cmds[i];
        if (c.op == FGP_DRAW_GLYPH && c.image_id == 2 && c.rgba == kAmber)
            beside =
                c.rect.x >= lr.x + lr.w && c.rect.y < lr.y + lr.h && c.rect.y + c.rect.h > lr.y;
    }
    CHECK(beside);
    CHECK(r.glyphs_tinted(kAmber) == 1); /* only the A: no LB/LT/D-pad hints */
    CHECK(r.glyphs_tinted(kGreen) == 0);
    CHECK(hud::drawn_items(*r.ctx) == 1);
    /* B drops the focus: nothing */
    r.click(FGP_BTN_EAST);
    r.tick();
    CHECK(r.badge().empty());
}

TEST_CASE("hud: world: the verb shows while the right stick browses too, and not under an open "
          "wheel") {
    HudRig r;
    r.world();
    r.tick();
    r.pad_mode();
    r.pad.axes[FGP_AXIS_RX] = 0.9f; /* a bare push browses; the door is right of the player */
    r.pad.axes[FGP_AXIS_RY] = -0.3f;
    r.run(200);
    REQUIRE(fgp::world::focus::info(*r.ctx).browsing);
    REQUIRE(fgp::world::focus::info(*r.ctx).shown != FGP_HANDLE_NONE);
    CHECK(r.badge().rfind("a ", 0) == 0);
    r.pad.axes[FGP_AXIS_RX] = 0;
    r.pad.axes[FGP_AXIS_RY] = 0;
    r.run(100);
    fgp::world::focus::choose(*r.ctx, 7, fgp::world::focus::Source::Step);
    r.tick();
    CHECK(r.badge() == "a Open");
    r.down(FGP_BTN_SOUTH);
    r.run(800);
    REQUIRE(fgp::wheel::is_open(*r.ctx));
    CHECK(r.badge().empty());
    r.up(FGP_BTN_SOUTH);
    r.run(100);
}

/* ---- toasts ------------------------------------------------------------------------------ */

TEST_CASE("hud: toasts show for overlay.toast_ms, one line, and emit the toast event") {
    HudRig r;
    r.world();
    r.tick();
    r.pad_mode();
    r.events.clear();
    hud::toast(*r.ctx, "Quick saved");
    r.tick();
    CHECK(r.toasts() == 1);
    CHECK(hud::drawn_items(*r.ctx) == 1);
    r.run(1400);
    CHECK(hud::drawn_items(*r.ctx) == 1);
    r.run(200);
    CHECK(hud::drawn_items(*r.ctx) == 0);
    /* a pad disconnect toasts too */
    r.pad.connected = 0;
    r.tick();
    r.tick();
    CHECK(r.toasts() == 2);
}

namespace {
std::string hud_toast_json(fgp_ctx *ctx) {
    char *json = nullptr;
    REQUIRE(fgp_debug_state_json(ctx, &json) == FGP_OK);
    cJSON *doc = cJSON_Parse(json);
    fgp_free(json);
    REQUIRE(doc);
    const cJSON *h =
        cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(doc, "modules"), "hud");
    const cJSON *t = h ? cJSON_GetObjectItemCaseSensitive(h, "toast") : nullptr;
    std::string out = cJSON_IsString(t) ? t->valuestring : "";
    cJSON_Delete(doc);
    return out;
}
} // namespace

TEST_CASE("hud: the unmapped-pad toast waits for a ui or world context without suppression") {
    const std::string kText = "Controller not recognised: add it to gamecontrollerdb.txt";
    HudRig r;
    r.fh.state.overlay_suppressed = 1;
    r.tick();
    r.events.clear();
    CHECK(fgp::device::note_unmapped(*r.ctx, "guid-a", "Odd Pad", 0x1209, 0xF001));
    r.tick();
    r.tick();
    CHECK(r.toasts() == 0);

    r.fh.state.overlay_suppressed = 0;
    r.fh.screen_tag = "movie";
    r.tick();
    r.tick();
    CHECK(r.top() == "movie");
    CHECK(r.toasts() == 0);

    r.mainmenu();
    r.tick();
    r.tick();
    CHECK(r.top() == "mainmenu");
    CHECK(r.toasts() == 1);
    int with_text = 0;
    for (const std::string &e : r.events)
        with_text += e.find("\"event\":\"toast\"") != std::string::npos &&
                     e.find(kText) != std::string::npos;
    CHECK(with_text == 1);
    CHECK(hud_toast_json(r.ctx) == kText);

    CHECK_FALSE(fgp::device::note_unmapped(*r.ctx, "guid-a", "Odd Pad", 0x1209, 0xF001));
    r.tick();
    r.tick();
    CHECK(r.toasts() == 1);
}

/* T2.4: the host's skipped-dialog notices (query_int "notice.seq", query_text "notice.text"). */

namespace {

const char *const kAtMax = "Small Guns: At maximum level. Unable to increment it.";

int toasts_with(const HudRig &r, const std::string &text) {
    int n = 0;
    for (const std::string &e : r.events)
        n +=
            e.find("\"event\":\"toast\"") != std::string::npos && e.find(text) != std::string::npos;
    return n;
}

/* Counts query_text("notice.text") calls, then forwards to the fake host. */
int g_notice_text_calls = 0;
int (*g_inner_query_text)(void *, const char *, int32_t, char *, int32_t) = nullptr;
int counting_query_text(void *u, const char *name, int32_t arg, char *out, int32_t cap) {
    if (name && std::strcmp(name, "notice.text") == 0)
        ++g_notice_text_calls;
    return g_inner_query_text(u, name, arg, out, cap);
}

} // namespace

TEST_CASE("hud: a host notice shows as a toast once per new seq") {
    HudRig r;
    r.world();
    r.fh.int_queries["notice.seq"] = 3;
    r.fh.text_queries["notice.text"] = kAtMax;
    r.tick();
    r.pad_mode();
    r.tick();
    CHECK(r.toasts() == 0); /* the first answer is a baseline */
    CHECK(hud_toast_json(r.ctx).empty());

    r.events.clear();
    r.fh.int_queries["notice.seq"] = 4;
    r.tick();
    CHECK(r.toasts() == 1);
    CHECK(toasts_with(r, kAtMax) == 1);
    CHECK(hud_toast_json(r.ctx) == kAtMax);

    r.events.clear();
    r.tick();
    CHECK(r.toasts() == 0);

    r.fh.int_queries["notice.seq"] = 6; /* two notices in one tick: one toast */
    r.fh.text_queries["notice.text"] = "Not enough skill points available.";
    r.tick();
    CHECK(r.toasts() == 1);
    CHECK(hud_toast_json(r.ctx) == "Not enough skill points available.");
}

TEST_CASE("hud: host notices off, or a host without notice.seq, never toast") {
    SUBCASE("overlay.host_notices off") {
        HudRig r;
        r.world();
        REQUIRE(fgp_tunable_set(r.ctx, "overlay.host_notices", 0) == FGP_OK);
        r.fh.int_queries["notice.seq"] = 0;
        r.fh.text_queries["notice.text"] = kAtMax;
        r.tick();
        r.pad_mode();
        r.events.clear();
        for (int seq = 1; seq <= 5; ++seq) {
            r.fh.int_queries["notice.seq"] = seq;
            r.tick();
        }
        CHECK(r.toasts() == 0);
        /* turned on again: an old notice does not toast, the next one does */
        REQUIRE(fgp_tunable_set(r.ctx, "overlay.host_notices", 1) == FGP_OK);
        r.tick();
        CHECK(r.toasts() == 0);
        r.fh.int_queries["notice.seq"] = 6;
        r.tick();
        CHECK(r.toasts() == 1);
    }
    SUBCASE("no notice.seq answer") {
        HudRig r;
        r.world();
        r.fh.text_queries["notice.text"] = kAtMax;
        g_notice_text_calls = 0;
        g_inner_query_text = r.ctx->host.query_text;
        r.ctx->host.query_text = counting_query_text;
        r.tick();
        r.pad_mode();
        r.events.clear();
        r.run(500);
        CHECK(r.toasts() == 0);
        CHECK(g_notice_text_calls == 0);
        r.ctx->host.query_text = g_inner_query_text;
    }
}

TEST_CASE("hud: state JSON section") {
    HudRig r;
    r.world();
    r.tick();
    r.pad_mode();
    fgp::world::focus::choose(*r.ctx, 7, fgp::world::focus::Source::Step);
    r.tick();
    char *json = nullptr;
    REQUIRE(fgp_debug_state_json(r.ctx, &json) == FGP_OK);
    cJSON *doc = cJSON_Parse(json);
    fgp_free(json);
    REQUIRE(doc);
    const cJSON *h =
        cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(doc, "modules"), "hud");
    REQUIRE(h);
    CHECK(std::string(cJSON_GetObjectItemCaseSensitive(h, "world_badge")->valuestring) == "a Open");
    CHECK(cJSON_GetObjectItemCaseSensitive(h, "bar") == nullptr);
    cJSON_Delete(doc);
}

/* ---- pixel goldens ------------------------------------------------------------------------ */

#ifdef FGP_TEST_SDL2

namespace {

/* Render the published draw list over a flat background in a software renderer the size of
 * the logical screen, and compare the crop `c` with tests/golden/<name>. */
void golden(HudRig &r, const char *name, fgp_rect c) {
    const int w = r.fh.state.screen_w, h = r.fh.state.screen_h;
    SDL_Surface *surf = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_RGBA32);
    REQUIRE(surf);
    SDL_Renderer *ren = SDL_CreateSoftwareRenderer(surf);
    REQUIRE(ren);
    SDL_SetRenderDrawColor(ren, 70, 60, 48, 255);
    SDL_RenderClear(ren);
    REQUIRE(fgp_sdl2_render_overlay(r.ctx, ren) == FGP_OK);
    std::vector<uint8_t> px(size_t(w) * h * 4), crop(size_t(c.w) * c.h * 4);
    SDL_RenderReadPixels(ren, nullptr, SDL_PIXELFORMAT_RGBA32, px.data(), w * 4);
    for (int y = 0; y < c.h; ++y)
        std::memcpy(&crop[size_t(y) * c.w * 4], &px[(size_t(c.y + y) * w + c.x) * 4],
                    size_t(c.w) * 4);
    ovtest::check_png_golden(name, crop.data(), c.w, c.h);
    fgp_sdl2_shutdown(r.ctx);
    SDL_DestroyRenderer(ren);
    SDL_FreeSurface(surf);
}

} // namespace

TEST_CASE("hud golden: main menu badge (mono, the generic pad)") {
    HudRig r;
    r.mainmenu();
    r.pad_mode();
    r.tick();
    fv::FocusInfo fi;
    REQUIRE(fv::current(*r.ctx, &fi));
    golden(r, "hud_mainmenu_badge.png", {fi.rect.x - 20, fi.rect.y - 10, 80, 60});
}

TEST_CASE("hud golden: world: [A] Open beside the name label") {
    HudRig r;
    r.world();
    r.tick();
    r.pad_mode();
    fgp::world::focus::choose(*r.ctx, 7, fgp::world::focus::Source::Step);
    r.tick();
    fgp_rect lr;
    REQUIRE(fgp::world::focus::label_rect(*r.ctx, &lr));
    golden(r, "hud_world_badge.png", {lr.x - 10, lr.y - 10, 120, 32});
}

TEST_CASE("hud golden: coloured, large, PlayStation badges and a toast") {
    HudRig r;
    r.mainmenu();
    REQUIRE(fgp_tunable_set(r.ctx, "overlay.large_badges", 1) == FGP_OK);
    REQUIRE(fgp_tunable_set(r.ctx, "overlay.glyph_style", 1) == FGP_OK);
    REQUIRE(fgp_tunable_set(r.ctx, "overlay.glyph_set", 2) == FGP_OK);
    r.pad_mode();
    hud::toast(*r.ctx, "Quick saved");
    r.tick();
    fv::FocusInfo fi;
    REQUIRE(fv::current(*r.ctx, &fi));
    golden(r, "hud_large_coloured.png", {fi.rect.x - 20, fi.rect.y - 10, 80, 60});
    golden(r, "hud_toast.png", {520, 470, 240, 60});
}

#endif
