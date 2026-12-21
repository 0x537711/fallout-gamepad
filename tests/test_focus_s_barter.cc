/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* S-barter: the shipped barter and loot graphs on their live snapshots
 * (snapshots/<profile>/{barter,loot}-*.json), through the full pipeline. */

#include "doctest.h"

#include "bind_rig.h"
#include "cJSON.h"
#include "fake_host/snapshot.h"
#include "focus/runtime.h"

#include <initializer_list>
#include <map>
#include <string>
#include <utility>

using bindtest::Rig;
namespace focus = fgp::focus;

namespace {

/* The shared rig loads the Fallout 2 profile; the Fallout 1 in 2 graphs are covered by the
 * validator (coverage on their snapshots) and the live walks. */
struct EngineRig {
    Rig r;
    EngineRig(const std::string &profile, const std::string &snapshot,
              std::initializer_list<const char *> conditions,
              const std::map<std::string, int32_t> &queries) {
        r.fh.int_queries = queries;
        r.fh.keys["1"] = 49; /* the quantity graph's X (minimum) types the digit 1 */
        std::string err;
        REQUIRE_MESSAGE(
            fgp_test::load_snapshot_file(
                r.fh, std::string(FGP_FIXTURE_DIR) + "/../../snapshots/" + profile + "/" + snapshot,
                &err),
            err);
        r.set_conditions(conditions); /* the snapshot's bit numbers are the engine's */
        r.tick();
        r.tick();
    }
    std::string focused() {
        focus::FocusInfo fi;
        if (!focus::current(*r.ctx, &fi) || !fi.screen || fi.node < 0)
            return "";
        return fi.screen->nodes[static_cast<size_t>(fi.node)].id;
    }
    std::string screen() {
        focus::FocusInfo fi;
        return focus::current(*r.ctx, &fi) && fi.screen ? fi.screen->id : "";
    }
    void press(int b) { r.click(b); }
};

} // namespace

TEST_CASE("focus: shipped loot graph (S-barter), Fallout 2: lists, Take All, Done") {
    EngineRig e("fo2", "loot-1.json", {"loot"}, {{"inv.rows.yours", 0}, {"inv.rows.theirs", 2}});
    REQUIRE(e.screen() == "loot");
    CHECK(e.focused() == "theirs");
    e.press(FGP_BTN_DPAD_LEFT); /* yours is empty: the edge holds the focus */
    CHECK(e.focused() == "theirs");
    e.press(FGP_BTN_DPAD_DOWN); /* two rows: the second, then off the list */
    CHECK(e.focused() == "theirs");
    e.press(FGP_BTN_DPAD_DOWN);
    CHECK(e.focused() == "take_all");
    e.press(FGP_BTN_DPAD_RIGHT);
    CHECK(e.focused() == "done");
    e.press(FGP_BTN_DPAD_UP);
    CHECK(e.focused() == "theirs");
}

TEST_CASE("focus: shipped barter graph (S-barter): tables, Offer, Talk") {
    EngineRig e("fo2", "barter-1.json", {"barter"},
                {{"inv.rows.yours", 0},
                 {"inv.rows.your_offer", 0},
                 {"inv.rows.their_offer", 0},
                 {"inv.rows.theirs", 3}});
    REQUIRE(e.screen() == "barter");
    CHECK(e.focused() == "their_inv");
    e.press(FGP_BTN_DPAD_LEFT); /* their offer is empty: Talk */
    CHECK(e.focused() == "talk");
    e.press(FGP_BTN_DPAD_LEFT);
    CHECK(e.focused() == "offer");
    e.press(FGP_BTN_DPAD_RIGHT);
    CHECK(e.focused() == "talk");
    e.press(FGP_BTN_DPAD_RIGHT); /* back to the list, where it was */
    CHECK(e.focused() == "their_inv");
}

/* The quantity prompt opened by moving a stack: the engine keeps the barter (or loot) game mode
 * under it and adds counter, and the prompt's window is modal, so the barter and loot graphs
 * (which sort before quantity) must not match it (regression: barter claimed the prompt's window
 * and drew its focus below the barter window). quantity-3 is live: the prompt over Maida's barter
 * screen (harness-scripts/fo2/barter-stack.fgps). */
TEST_CASE("focus: the quantity prompt over barter gets the quantity graph, not barter") {
    EngineRig e("fo2", "quantity-3.json", {"dialog", "barter", "counter"},
                {{"inv.rows.yours", 1},
                 {"inv.rows.your_offer", 0},
                 {"inv.rows.their_offer", 0},
                 {"inv.rows.theirs", 3}});
    REQUIRE(e.screen() == "quantity");
    CHECK(e.focused() == "value");
    e.press(FGP_BTN_DPAD_DOWN);
    CHECK(e.focused() == "all");
}

TEST_CASE("focus: the quantity prompt over loot gets the quantity graph, not loot") {
    EngineRig e("fo2", "quantity-1.json", {"loot", "counter"},
                {{"inv.rows.yours", 1}, {"inv.rows.theirs", 2}});
    REQUIRE(e.screen() == "quantity");
    CHECK(e.focused() == "value");
}

namespace {
cJSON *state_module(EngineRig &e, const char *module) {
    char *json = nullptr;
    REQUIRE(fgp_debug_state_json(e.r.ctx, &json) == FGP_OK);
    cJSON *doc = cJSON_Parse(json);
    fgp_free(json);
    REQUIRE(doc);
    cJSON *m = cJSON_DetachItemFromObjectCaseSensitive(
        cJSON_GetObjectItemCaseSensitive(doc, "modules"), module);
    cJSON_Delete(doc);
    REQUIRE(m);
    return m;
}

std::string hud_labels(EngineRig &e) {
    e.r.run(100);
    cJSON *h = state_module(e, "hud");
    const cJSON *l = cJSON_GetObjectItemCaseSensitive(h, "focus_labels");
    std::string out = cJSON_IsString(l) ? l->valuestring : "<none>";
    cJSON_Delete(h);
    return out;
}

/* modules.focus.window: z (0 = the top-most window) and whether the frame lies on it */
std::pair<int, bool> focus_window(EngineRig &e) {
    cJSON *f = state_module(e, "focus");
    const cJSON *w = cJSON_GetObjectItemCaseSensitive(f, "window");
    const cJSON *z = cJSON_GetObjectItemCaseSensitive(w, "z");
    const cJSON *in = cJSON_GetObjectItemCaseSensitive(w, "focus_inside");
    std::pair<int, bool> out(cJSON_IsNumber(z) ? z->valueint : -1, cJSON_IsTrue(in));
    cJSON_Delete(f);
    return out;
}
} // namespace

/* Badge words (activation labels): the focused item says what A does; a focused button says it
 * for A and for the shortcut it wears, which joins the legend. */
TEST_CASE("badge words: loot items and buttons") {
    EngineRig e("fo2", "loot-1.json", {"loot"}, {{"inv.rows.yours", 0}, {"inv.rows.theirs", 2}});
    e.press(FGP_BTN_DPAD_LEFT); /* the pad takes over (badges are drawn in pad mode); yours is
                                   empty: the focus stays */
    REQUIRE(e.focused() == "theirs");
    CHECK(hud_labels(e) == "a Take");
    e.press(FGP_BTN_DPAD_DOWN);
    e.press(FGP_BTN_DPAD_DOWN);
    REQUIRE(e.focused() == "take_all");
    CHECK(hud_labels(e) == "a Take All, x Take All");
    e.press(FGP_BTN_DPAD_RIGHT);
    REQUIRE(e.focused() == "done");
    CHECK(hud_labels(e) == "a Done, b Done");
}

TEST_CASE("badge words: barter lists, Offer and Talk") {
    EngineRig e("fo2", "barter-1.json", {"barter"},
                {{"inv.rows.yours", 0},
                 {"inv.rows.your_offer", 0},
                 {"inv.rows.their_offer", 0},
                 {"inv.rows.theirs", 3}});
    e.press(FGP_BTN_DPAD_DOWN); /* the pad takes over (badges are drawn in pad mode) */
    e.press(FGP_BTN_DPAD_UP);
    REQUIRE(e.focused() == "their_inv");
    CHECK(hud_labels(e) == "a Ask for");
    e.press(FGP_BTN_DPAD_LEFT);
    REQUIRE(e.focused() == "talk");
    CHECK(hud_labels(e) == "a Talk, b Talk");
    e.press(FGP_BTN_DPAD_LEFT);
    REQUIRE(e.focused() == "offer");
    CHECK(hud_labels(e) == "a Offer, menu Offer");
}

/* The quantity prompt over barter: All, Done, Cancel and back keep the prompt the front window
 * with the frame on it (focus.window), and each button carries its words. */
TEST_CASE("quantity prompt: All, Done, Cancel, Done stay on the prompt, with words") {
    EngineRig e("fo2", "quantity-3.json", {"dialog", "barter", "counter"},
                {{"inv.rows.yours", 1},
                 {"inv.rows.your_offer", 0},
                 {"inv.rows.their_offer", 0},
                 {"inv.rows.theirs", 3}});
    REQUIRE(e.focused() == "value");
    const std::pair<int, bool> front(0, true);
    e.press(FGP_BTN_DPAD_DOWN);
    REQUIRE(e.focused() == "all");
    CHECK(hud_labels(e) == "a All, x One, y All");
    CHECK(focus_window(e) == front);
    e.press(FGP_BTN_DPAD_DOWN);
    REQUIRE(e.focused() == "done");
    CHECK(hud_labels(e) == "a Done, x One");
    CHECK(focus_window(e) == front);
    e.press(FGP_BTN_DPAD_DOWN);
    REQUIRE(e.focused() == "cancel");
    CHECK(hud_labels(e) == "a Cancel, b Cancel");
    CHECK(focus_window(e) == front);
    e.press(FGP_BTN_DPAD_UP);
    REQUIRE(e.focused() == "done");
    CHECK(focus_window(e) == front);
}
