/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* A full-pipeline rig for the context and binding tests (L06): FakeHost with the condition
 * names, keys and host actions the default data uses, one pad, and ticks at explicit times. */
#ifndef FGP_TESTS_BIND_RIG_H
#define FGP_TESTS_BIND_RIG_H

#include "doctest.h"

#include "context/context.h"
#include "core/ctx_internal.h"
#include "fake_host/fake_host.h"
#include "fallout_gamepad/fallout_gamepad.h"
#include "input/bindings.h"

#include <string>
#include <vector>

namespace bindtest {

/* Condition names the adapter is expected to register (the rules in data/contexts.json). */
inline const std::vector<std::string> &condition_names() {
    static const std::vector<std::string> kNames = {
        "movie",         "death",       "counter", "perk",      "itempicker", "calledshot",
        "dialog_review", "barter",      "loot",    "inventory", "skilldex",   "save_game",
        "load_game",     "preferences", "options", "editor",    "pipboy",     "automap",
        "townmap",       "worldmap",    "dialog",  "use_on",    "combat",     "player_turn"};
    return kNames;
}

constexpr int32_t kEscape = 27;
constexpr int32_t kReturn = 13;

struct Rig {
    fgp_test::FakeHost fh;
    fgp_ctx *ctx = nullptr;
    fgp_device_state pad{};
    uint64_t t_ms = 0;
    std::vector<std::string> events;

    /* docs: extra fgp_load_data documents (mod layer), loaded before the first tick */
    explicit Rig(const std::vector<std::string> &docs = {}, bool register_conditions = true,
                 const char *user_dir = nullptr) {
        fh.keys["escape"] = kEscape;
        fh.keys["return"] = kReturn;
        fh.keys["arrow_up"] = 328; /* the dialogue graph's text_scroll keys (S-dialog) */
        fh.keys["arrow_down"] = 336;
        const char *acts[] = {"swap_hands",    "attack_mode",     "sneak",     "reload",
                              "combat_button", "use_active_item", "inventory", "options",
                              "end_turn",      "end_combat"};
        int id = 100;
        for (const char *a : acts)
            fh.actions[a] = id++;
        fgp_host h = fh.host();
        fgp_init init;
        fgp_init_defaults(&init);
        init.profile = "fo2";
        init.user_dir = user_dir;
        ctx = fgp_create(&h, &init);
        REQUIRE(ctx);
        if (register_conditions) {
            int bit = 0;
            for (const std::string &n : condition_names())
                REQUIRE(fgp_register_condition(ctx, n.c_str(), uint64_t(1) << bit++) == FGP_OK);
        }
        for (size_t i = 0; i < docs.size(); ++i)
            REQUIRE(fgp_load_data(ctx, docs[i].data(), docs[i].size(),
                                  ("test-doc-" + std::to_string(i)).c_str()) == FGP_OK);
        fgp_set_event_sink(
            ctx, [](void *u, const char *j) { static_cast<Rig *>(u)->events.push_back(j); }, this);
        pad.struct_size = sizeof pad;
        pad.connected = 1;
    }
    ~Rig() { fgp_destroy(ctx); }

    uint64_t cond(const char *name) const {
        uint64_t bit = 0;
        REQUIRE(fgp::condition_bit(*ctx, name, &bit));
        return bit;
    }
    void set_conditions(std::initializer_list<const char *> names) {
        fh.state.conditions = 0;
        for (const char *n : names)
            fh.state.conditions |= cond(n);
    }
    /* one tick at t_ms + step */
    void tick(uint64_t step = 16) {
        t_ms += step;
        fgp_feed_device(ctx, 0, &pad);
        fgp_tick(ctx, t_ms * 1000);
    }
    void run(uint64_t ms) {
        uint64_t end = t_ms + ms;
        while (t_ms < end)
            tick(end - t_ms < 16 ? end - t_ms : 16);
    }
    void down(int b) { pad.buttons |= 1u << b; }
    void up(int b) { pad.buttons &= ~(1u << b); }
    /* press and release with ticks between */
    void click(int b) {
        down(b);
        tick();
        up(b);
        tick();
    }
    std::string top() { return fgp::context::id_of(*ctx, fgp::context::top(*ctx)); }
    std::string chain() {
        std::string s;
        for (int c : fgp::context::chain(*ctx))
            s += std::string(s.empty() ? "" : ">") + fgp::context::id_of(*ctx, c);
        return s;
    }
    int key_downs(int32_t key) const {
        int n = 0;
        for (const fgp_test::KeyEvent &k : fh.key_events)
            n += k.key == key && k.down;
        return n;
    }
    /* actions fired since the last call (from the event sink) */
    std::vector<std::string> take_actions() {
        std::vector<std::string> out;
        for (const std::string &e : events) {
            if (e.find("\"event\":\"action\"") == std::string::npos)
                continue;
            size_t a = e.find("\"action\":\"") + 10;
            size_t p = e.find("\"phase\":\"") + 9;
            out.push_back(e.substr(a, e.find('"', a) - a) + "/" + e.substr(p, e.find('"', p) - p));
        }
        events.clear();
        return out;
    }
};

inline bool contains(const std::vector<std::string> &v, const std::string &s) {
    for (const std::string &x : v)
        if (x == s)
            return true;
    return false;
}

} // namespace bindtest

#endif
