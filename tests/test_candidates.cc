/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* World candidates, scene dump, hex_probe and pin (C01). */

#include "doctest.h"

#include "cJSON.h"
#include "core/ctx_internal.h"
#include "fake_host/fake_host.h"
#include "fallout_gamepad/fallout_gamepad.h"
#include "world/candidates.h"

#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

using namespace fgp_test;
namespace w = fgp::world;

namespace {

constexpr uint64_t kPoll = 16000; /* 16 ms per tick */

fgp_object obj(fgp_handle h, uint32_t kind, uint32_t flags, int dist, const char *name, int x = 100,
               int y = 100) {
    fgp_object o;
    std::memset(&o, 0, sizeof o);
    o.handle = h;
    o.kind = kind;
    o.flags = flags | FGP_OF_ON_SCREEN;
    o.hex_distance = dist;
    o.tile = static_cast<int32_t>(h) * 10;
    o.hot_x = x;
    o.hot_y = y;
    o.sprite_rect = {x - 10, y - 30, 20, 40};
    std::snprintf(o.name, sizeof o.name, "%s", name);
    return o;
}

constexpr uint32_t kAct = FGP_OF_HAS_DEFAULT_ACTION;

struct Rig {
    FakeHost fh;
    fgp_ctx *ctx = nullptr;
    uint64_t now = 0;

    explicit Rig(const char *script = nullptr) {
        fh.state.player_tile = 5000;
        fh.state.player_x = 320;
        fh.state.player_y = 240;
        fh.state.map_generation = 1;
        if (script) {
            fh.set_file("/s.fgps", script, 1);
        }
        fgp_host h = fh.host();
        fgp_init init;
        fgp_init_defaults(&init);
        init.profile = "fo2";
        if (script) {
            init.script_path = "/s.fgps";
            init.dump_dir = "/out";
            init.flags = FGP_IF_HARNESS_EXIT | FGP_IF_DISABLE_REAL_DEVICES;
        }
        ctx = fgp_create(&h, &init);
        REQUIRE(ctx);
    }
    ~Rig() { fgp_destroy(ctx); }
    void poll(int n = 1) {
        for (int i = 0; i < n; ++i) {
            now += kPoll;
            fgp_tick(ctx, now);
            fgp_safe_point(ctx, FGP_PHASE_WORLD);
        }
    }
    void add(const fgp_object &o) {
        FakeObject f;
        f.obj = o;
        fh.objects.push_back(f);
    }
    int run(int max_polls = 2000) {
        for (int i = 0; i < max_polls && fh.exit_codes.empty(); ++i)
            poll();
        return fh.exit_codes.empty() ? -1 : fh.exit_codes.back();
    }
    std::vector<std::string> names(w::Set s = w::Set::All) {
        std::vector<std::string> out;
        for (const fgp_object &o : w::candidates(*ctx, s))
            out.push_back(o.name);
        return out;
    }
    int enum_calls_since(uint64_t base) { return static_cast<int>(w::enum_count(*ctx) - base); }
};

using Names = std::vector<std::string>;

} // namespace

TEST_CASE("candidates: build_all drops the player and off-screen things, collapses exit grids") {
    std::vector<fgp_object> raw = {
        obj(1, FGP_OBJ_PLAYER, 0, 0, "You"),
        obj(2, FGP_OBJ_CRITTER, kAct | FGP_OF_NEUTRAL, 4, "Villager"),
        obj(3, FGP_OBJ_EXIT_GRID, kAct, 9, "Exit Grid: Arroyo Village"),
        obj(4, FGP_OBJ_EXIT_GRID, kAct, 7, "Exit Grid: Arroyo Village"),
        obj(5, FGP_OBJ_EXIT_GRID, kAct, 8, "Exit Grid: Arroyo Bridge"),
        obj(6, FGP_OBJ_ITEM, kAct, 2, "Rock"),
        obj(7, FGP_OBJ_ITEM, kAct, 1, "Far away"),
    };
    raw[6].flags &= ~FGP_OF_ON_SCREEN;
    std::vector<fgp_object> all = w::build_all(raw.data(), static_cast<int>(raw.size()));
    REQUIRE(all.size() == 4);
    CHECK(std::string(all[0].name) == "Rock");
    CHECK(std::string(all[1].name) == "Villager");
    CHECK(all[2].handle == 4); /* the nearer grid of the Arroyo Village exit */
    CHECK(std::string(all[3].name) == "Exit Grid: Arroyo Bridge");
}

TEST_CASE("candidates: sets and the target order") {
    std::vector<fgp_object> all = {
        obj(1, FGP_OBJ_ITEM, kAct, 1, "Spear"),
        obj(2, FGP_OBJ_CRITTER, kAct | FGP_OF_NEUTRAL, 2, "Villager"),
        obj(3, FGP_OBJ_CRITTER, kAct | FGP_OF_HOSTILE, 6, "Gecko"),
        obj(4, FGP_OBJ_CRITTER, FGP_OF_DEAD, 3, "Dead gecko"),
        obj(5, FGP_OBJ_CRITTER, kAct | FGP_OF_HOSTILE | FGP_OF_KNOCKED_OUT, 4, "Dazed gecko"),
        obj(6, FGP_OBJ_SCENERY_USABLE, 0, 5, "Pot (look only)"),
        obj(7, FGP_OBJ_CRITTER, kAct | FGP_OF_HOSTILE, 5, "Rat"),
    };
    std::vector<std::string> inter, tgt;
    for (const fgp_object &o : w::select(all, w::Set::Interactable))
        inter.push_back(o.name);
    for (const fgp_object &o : w::select(all, w::Set::Targets))
        tgt.push_back(o.name);
    CHECK(inter == Names{"Spear", "Villager", "Gecko", "Dazed gecko", "Rat"});
    /* hostiles (living, conscious) by distance, then other living critters, then objects */
    CHECK(tgt == Names{"Rat", "Gecko", "Villager", "Dazed gecko", "Spear"});
    CHECK(w::target_group(all[3]) == -1);
    CHECK(w::target_group(all[5]) == -1);
}

TEST_CASE("candidates: is_empty_loot and is_lootable") {
    constexpr uint32_t kLoot = FGP_OF_HAS_LOOT;
    const fgp_object full = obj(1, FGP_OBJ_CONTAINER, kAct | kLoot, 2, "Chest");
    const fgp_object empty = obj(2, FGP_OBJ_CONTAINER, kAct, 2, "Empty chest");
    const fgp_object corpse = obj(3, FGP_OBJ_CRITTER, FGP_OF_DEAD | kLoot | kAct, 3, "Corpse");
    const fgp_object bare = obj(4, FGP_OBJ_CRITTER, FGP_OF_DEAD, 3, "Bare corpse");
    const fgp_object alive = obj(5, FGP_OBJ_CRITTER, kAct | kLoot | FGP_OF_CAN_TALK, 2, "Trader");
    const fgp_object item = obj(6, FGP_OBJ_ITEM, kAct, 1, "Rock");
    const fgp_object door = obj(7, FGP_OBJ_DOOR, kAct, 4, "Door");
    const fgp_object locked_full =
        obj(8, FGP_OBJ_CONTAINER, kAct | kLoot | FGP_OF_LOCKED, 5, "Locked chest");
    const fgp_object locked_empty = obj(9, FGP_OBJ_CONTAINER, kAct | FGP_OF_LOCKED, 5, "Locked");

    CHECK_FALSE(w::is_empty_loot(full));
    CHECK(w::is_lootable(full));
    CHECK(w::is_empty_loot(empty));
    CHECK_FALSE(w::is_lootable(empty));
    CHECK_FALSE(w::is_empty_loot(corpse));
    CHECK(w::is_lootable(corpse));
    CHECK(w::is_empty_loot(bare));
    CHECK_FALSE(w::is_lootable(bare));
    /* a living critter is neither, whatever it carries */
    CHECK_FALSE(w::is_empty_loot(alive));
    CHECK_FALSE(w::is_lootable(alive));
    CHECK_FALSE(w::is_empty_loot(item));
    CHECK(w::is_lootable(item));
    CHECK_FALSE(w::is_empty_loot(door));
    CHECK_FALSE(w::is_lootable(door));
    /* a locked container keeps its secret: never empty (owner, F4) and always lootable,
       whatever it holds (owner, F8) */
    CHECK_FALSE(w::is_empty_loot(locked_full));
    CHECK(w::is_lootable(locked_full));
    CHECK_FALSE(w::is_empty_loot(locked_empty));
    CHECK(w::is_lootable(locked_empty));
    /* a locked door is neither, as an unlocked one */
    const fgp_object locked_door = obj(12, FGP_OBJ_DOOR, kAct | FGP_OF_LOCKED, 4, "Locked door");
    CHECK_FALSE(w::is_empty_loot(locked_door));
    CHECK_FALSE(w::is_lootable(locked_door));
    /* a locked container still needs a default action to be lootable */
    CHECK_FALSE(w::is_lootable(obj(13, FGP_OBJ_CONTAINER, FGP_OF_LOCKED, 5, "Locked, no verb")));
    /* lootable needs a default action: a full container without one is not */
    CHECK_FALSE(w::is_lootable(obj(10, FGP_OBJ_CONTAINER, kLoot, 2, "Shut")));
    CHECK_FALSE(w::is_lootable(obj(11, FGP_OBJ_ITEM, 0, 2, "Look only")));
}

TEST_CASE("candidates: enumeration budget, revalidation, vanishing things") {
    Rig r;
    r.add(obj(1, FGP_OBJ_CRITTER, kAct | FGP_OF_NEUTRAL, 3, "Villager"));
    r.add(obj(2, FGP_OBJ_DOOR, kAct, 5, "Door"));
    r.poll();
    CHECK(r.names() == Names{"Villager", "Door"});
    const uint64_t e0 = w::enum_count(*r.ctx);

    SUBCASE("at most candidates.enum_hz enumerations a second") {
        r.poll(62); /* ~1 s */
        const int n = r.enum_calls_since(e0);
        CHECK(n >= 8); /* 16 ms polls quantise the 100 ms period to 112 ms */
        CHECK(n <= 10);
        REQUIRE(fgp_tunable_set(r.ctx, "candidates.enum_hz", 2) == FGP_OK);
        const uint64_t e1 = w::enum_count(*r.ctx);
        r.poll(63);
        CHECK(r.enum_calls_since(e1) == 2);
    }
    SUBCASE("revalidation between enumerations drops a vanished thing") {
        REQUIRE(fgp_tunable_set(r.ctx, "candidates.enum_hz", 1) == FGP_OK);
        r.poll(); /* the new period starts from the last enumeration */
        r.fh.objects.erase(r.fh.objects.begin()); /* the villager is gone */
        const uint64_t v0 = w::revalidation_count(*r.ctx);
        r.poll(9); /* 144 ms: one revalidation at 8 Hz, no enumeration */
        CHECK(w::revalidation_count(*r.ctx) > v0);
        CHECK(r.enum_calls_since(e0) == 0);
        CHECK(r.names() == Names{"Door"});
    }
    SUBCASE("revalidate() before an act") {
        fgp_object o;
        CHECK(w::revalidate(*r.ctx, 2, &o));
        CHECK(std::string(o.name) == "Door");
        r.fh.objects[1].obj.flags &= ~FGP_OF_ON_SCREEN; /* scrolled away */
        CHECK_FALSE(w::revalidate(*r.ctx, 2, &o));
        CHECK(r.names() == Names{"Villager"});
        CHECK_FALSE(w::revalidate(*r.ctx, 99, nullptr));
    }
    SUBCASE("refresh() enumerates on demand") {
        r.add(obj(3, FGP_OBJ_ITEM, kAct, 1, "Spear"));
        CHECK(w::refresh(*r.ctx));
        CHECK(r.names() == Names{"Spear", "Villager", "Door"});
    }
}

TEST_CASE("candidates: off the map, and a map change") {
    Rig r;
    r.add(obj(1, FGP_OBJ_CRITTER, kAct | FGP_OF_NEUTRAL, 3, "Villager"));
    r.poll();
    REQUIRE(r.names().size() == 1);
    w::highlight(*r.ctx, 1, FGP_HL_FOCUS);
    w::highlight(*r.ctx, 1, FGP_HL_FOCUS); /* no repeat call */
    REQUIRE(r.fh.highlights.size() == 1);
    CHECK(w::highlight_of(*r.ctx, 1) == FGP_HL_FOCUS);

    SUBCASE("a new map generation empties the list and clears our outline") {
        r.fh.state.map_generation = 2;
        r.fh.objects.clear();
        r.poll();
        CHECK(r.names().empty());
        REQUIRE(r.fh.highlights.size() == 2);
        CHECK(r.fh.highlights[1].style == FGP_HL_NONE);
        CHECK(w::highlight_of(*r.ctx, 1) == FGP_HL_NONE);
    }
    SUBCASE("a screen over the map (or no map) stops enumeration") {
        r.fh.screen_tag = "dialogbox";
        r.poll();
        CHECK(r.names().empty());
        const uint64_t e = w::enum_count(*r.ctx);
        r.poll(20);
        CHECK(w::enum_count(*r.ctx) == e);
        r.fh.screen_tag.clear();
        r.fh.state.player_tile = -1;
        r.poll(20);
        CHECK(w::enum_count(*r.ctx) == e);
    }
    SUBCASE("a thing that vanishes loses its outline") {
        r.fh.objects.clear();
        r.poll(10);
        CHECK(r.fh.highlights.back().handle == 1);
        CHECK(r.fh.highlights.back().style == FGP_HL_NONE);
    }
}

TEST_CASE("candidates: fgp_debug_dump_scene") {
    Rig r;
    r.add(
        obj(1, FGP_OBJ_CRITTER, kAct | FGP_OF_NEUTRAL | FGP_OF_CAN_TALK, 3, "Villager", 300, 200));
    r.add(obj(2, FGP_OBJ_CONTAINER, kAct | FGP_OF_HAS_LOOT, 2, "Pot", 360, 260));
    r.add(obj(3, FGP_OBJ_PLAYER, 0, 0, "Chosen One", 320, 240));
    r.poll();
    char *json = nullptr;
    REQUIRE(fgp_debug_dump_scene(r.ctx, &json) == FGP_OK);
    REQUIRE(json);
    const std::string text = json;
    cJSON *root = cJSON_Parse(json);
    fgp_free(json);
    REQUIRE(root);
    CHECK(std::string(cJSON_GetObjectItem(root, "format")->valuestring) == "fgp-scene");
    CHECK(cJSON_GetObjectItem(cJSON_GetObjectItem(root, "player"), "tile")->valueint == 5000);
    const cJSON *cands = cJSON_GetObjectItem(root, "candidates");
    REQUIRE(cJSON_GetArraySize(cands) == 2);
    const cJSON *pot = cJSON_GetArrayItem(cands, 0);
    CHECK(std::string(cJSON_GetObjectItem(pot, "name")->valuestring) == "Pot");
    CHECK(std::string(cJSON_GetObjectItem(pot, "kind")->valuestring) == "container");
    CHECK(std::string(cJSON_GetObjectItem(pot, "handle")->valuestring) == "0x2");
    CHECK(cJSON_GetObjectItem(cJSON_GetObjectItem(pot, "hot"), "x")->valueint == 360);
    CHECK(cJSON_GetObjectItem(pot, "hex_distance")->valueint == 2);
    CHECK(text.find("\"has_loot\"") != std::string::npos);
    CHECK(text.find("\"can_talk\"") != std::string::npos);
    CHECK(cJSON_GetArraySize(cJSON_GetObjectItem(root, "interactable_order")) == 2);
    cJSON_Delete(root);
#ifdef FGP_TEST_OUT_DIR
    std::ofstream(std::string(FGP_TEST_OUT_DIR) + "/scenes/scene-sample.json") << text;
#endif

    SUBCASE("without enum_objects there is no scene") {
        FakeHost fh;
        fgp_host h = fh.host();
        h.enum_objects = nullptr;
        fgp_init init;
        fgp_init_defaults(&init);
        fgp_ctx *c = fgp_create(&h, &init);
        REQUIRE(c);
        char *j = reinterpret_cast<char *>(1);
        CHECK(fgp_debug_dump_scene(c, &j) == FGP_E_UNSUPPORTED);
        CHECK(j == nullptr);
        fgp_destroy(c);
    }
}
