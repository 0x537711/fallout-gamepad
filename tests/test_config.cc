/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* L03: cJSON wrapper, located errors, layered data model. */

#include "doctest.h"

#include "config_host.h"

#include "config/config.h"
#include "config/embedded.h"
#include "config/json.h"
#include "core/ctx_internal.h"
#include "tuning/tunables.h"

#include "cJSON.h"

#include <cstring>
#include <string>

using cfgtest::Host;

namespace {

bool contains(const std::string &hay, const char *needle) {
    return hay.find(needle) != std::string::npos;
}

} // namespace

TEST_CASE("json paths render plain and quoted members") {
    CHECK(fgp::json::member("$", "tunables") == "$.tunables");
    CHECK(fgp::json::member("$.tunables", "walk.run_on") == "$.tunables[\"walk.run_on\"]");
    CHECK(fgp::json::member("$", "a\"b") == "$[\"a\\\"b\"]");
    CHECK(fgp::json::index("$.tunable_defs", 3) == "$.tunable_defs[3]");
}

TEST_CASE("a syntax error reports origin, line, column and JSON path") {
    const char *text =
        "{\n  \"tunables\": {\n    \"walk.run_on\": 0.7,\n    \"walk.run_off\": oops\n  "
        "}\n}\n";
    std::string err;
    cJSON *root = fgp::json::parse(text, std::strlen(text), "mod.json", &err);
    CHECK(root == nullptr);
    INFO(err);
    CHECK(contains(err, "mod.json:4:"));
    CHECK(contains(err, "$.tunables[\"walk.run_off\"]"));
    CHECK(contains(err, "syntax error"));

    /* inside an array */
    const char *arr = "{\"tunable_defs\": [ {}, {\"key\": } ]}";
    root = fgp::json::parse(arr, std::strlen(arr), "defs.json", &err);
    CHECK(root == nullptr);
    INFO(err);
    CHECK(contains(err, "defs.json:1:"));
    CHECK(contains(err, "$.tunable_defs[1].key"));

    /* truncated and trailing garbage */
    root = fgp::json::parse("{\"a\": [1, 2", 11, "t.json", &err);
    CHECK(root == nullptr);
    CHECK(contains(err, "$.a[1]"));
    root = fgp::json::parse("{} x", 4, "g.json", &err);
    CHECK(root == nullptr);
    CHECK(contains(err, "g.json:1:4"));
    root = fgp::json::parse("  \n ", 4, "e.json", &err);
    CHECK(root == nullptr);
    CHECK(contains(err, "e.json: empty document"));

    root = fgp::json::parse("{\"ok\": true}\n", 13, "ok.json", &err);
    REQUIRE(root != nullptr);
    cJSON_Delete(root);
}

TEST_CASE("fgp_load_data rejects bad documents at once, naming the origin and path") {
    Host h;
    fgp_ctx *ctx = cfgtest::create(&h);
    REQUIRE(ctx);
    const char *bad = "{\"tunables\": {\"walk.run_on\": }}";
    CHECK(fgp_load_data(ctx, bad, std::strlen(bad), "mymod/gamepad.json") == FGP_E_PARSE);
    CHECK(contains(fgp_last_error(ctx), "mymod/gamepad.json:1:"));
    CHECK(contains(fgp_last_error(ctx), "$.tunables[\"walk.run_on\"]"));

    CHECK(fgp_load_data(ctx, "[1]", 3, "arr.json") == FGP_E_PARSE);
    CHECK(contains(fgp_last_error(ctx), "arr.json: $: expected an object, got array"));
    CHECK(fgp_load_data(ctx, nullptr, 0, "x") == FGP_E_INVALID_ARG);

    /* a well-formed document with a wrong value type: accepted, the problem is logged with
       origin and path when the data is resolved */
    const char *wrong = "{\"tunables\": {\"walk.run_on\": \"fast\", \"no.such_key\": 1}}";
    CHECK(fgp_load_data(ctx, wrong, std::strlen(wrong), "mod2.json") == FGP_OK);
    CHECK(cfgtest::tget(ctx, "walk.run_on") == doctest::Approx(0.75));
    INFO(h.dump_log());
    CHECK(h.logged_all({"mod2.json", "$.tunables[\"walk.run_on\"]", "expected a number"}));
    CHECK(h.logged_all({"mod2.json", "$.tunables[\"no.such_key\"]", "unknown tunable"}));
    fgp_destroy(ctx);
}

TEST_CASE("a broken user file is logged with file and path and does not stop the library") {
    Host h;
    h.put("fallout-gamepad.json", "{\"tunables\": {\"walk.run_on\": 0.8,}}", 1);
    h.put("fallout-gamepad-tuning.json", "{\"tunables\": {\"hold.face_ms\": [1]}}", 1);
    fgp_ctx *ctx = cfgtest::create(&h);
    REQUIRE(ctx);
    INFO(h.dump_log());
    CHECK(h.logged_all({"fallout-gamepad.json:1:", "$.tunables", "file ignored"}));
    CHECK(cfgtest::tget(ctx, "walk.run_on") == doctest::Approx(0.75));
    CHECK(
        h.logged_all({"fallout-gamepad-tuning.json", "$.tunables[\"hold.face_ms\"]", "got array"}));
    CHECK(cfgtest::tget(ctx, "hold.face_ms") == 300);
    CHECK(h.frees == h.reads); /* host buffers released with free_buffer */
    fgp_destroy(ctx);
}

TEST_CASE("layers apply in order: embedded, mod, user settings, user tuning") {
    Host h;
    h.put("fallout-gamepad.json",
          "{\"tunables\": {\"walk.run_on\": 0.85, \"walk.min_issue_ms\": 200}}", 1);
    h.put("fallout-gamepad-tuning.json", "{\"tunables\": {\"walk.run_on\": 0.9}}", 1);
    fgp_ctx *ctx = cfgtest::create(&h);
    REQUIRE(ctx);
    const char *mod = "{\"tunables\": {\"walk.run_on\": 0.8, \"walk.min_issue_ms\": 150, "
                      "\"walk.reissue_deg\": 30}}";
    REQUIRE(fgp_load_data(ctx, mod, std::strlen(mod), "mod.json") == FGP_OK);

    CHECK(cfgtest::tget(ctx, "walk.run_on") == doctest::Approx(0.9));        /* tuning file */
    CHECK(cfgtest::tget(ctx, "walk.min_issue_ms") == 200);                   /* user settings */
    CHECK(cfgtest::tget(ctx, "walk.reissue_deg") == doctest::Approx(30));    /* mod */
    CHECK(cfgtest::tget(ctx, "walk.lookahead_hexes") == doctest::Approx(4)); /* embedded */

    const auto &docs = fgp::config::docs(*ctx);
    REQUIRE(docs.size() >= 4);
    std::string order;
    for (const auto &d : docs)
        order += std::string(fgp::config::layer_name(d.layer)) + ":" + d.origin + " ";
    INFO(order);
    CHECK(docs.front().layer == fgp::config::Layer::Embedded);
    CHECK(docs[docs.size() - 3].origin == "mod.json");
    CHECK(docs[docs.size() - 2].origin == "fallout-gamepad.json");
    CHECK(docs.back().origin == "fallout-gamepad-tuning.json");

    /* a later mod still sits below the user files */
    const char *mod2 = "{\"tunables\": {\"walk.run_on\": 0.5}}";
    REQUIRE(fgp_load_data(ctx, mod2, std::strlen(mod2), nullptr) == FGP_OK);
    CHECK(fgp::config::docs(*ctx)[docs.size() - 3].origin == "mod#2");
    CHECK(cfgtest::tget(ctx, "walk.run_on") == doctest::Approx(0.9));
    fgp_destroy(ctx);
}

TEST_CASE("a user diff overrides exactly one key") {
    Host h;
    h.put("fallout-gamepad-tuning.json", "{\"tunables\": {\"camera.pan_speed\": 1.7}}", 1);
    fgp_ctx *ctx = cfgtest::create(&h);
    REQUIRE(ctx);
    Host h0;
    fgp_ctx *ref = cfgtest::create(&h0, 0, nullptr);
    REQUIRE(ref);
    int n = fgp::tunables::count(*ctx);
    REQUIRE(n > 50);
    int differ = 0;
    for (int i = 0; i < n; ++i) {
        const char *key = fgp::tunables::def(*ctx, i)->key.c_str();
        if (cfgtest::tget(ctx, key) != cfgtest::tget(ref, key)) {
            ++differ;
            CHECK(std::string(key) == "camera.pan_speed");
        }
    }
    CHECK(differ == 1);
    CHECK(cfgtest::tget(ctx, "camera.pan_speed") == doctest::Approx(1.7));
    fgp_destroy(ref);
    fgp_destroy(ctx);
}

TEST_CASE("no user_dir means no user files are read") {
    Host h;
    h.put("fallout-gamepad-tuning.json", "{\"tunables\": {\"camera.pan_speed\": 1.7}}", 1);
    fgp_ctx *ctx = cfgtest::create(&h, 0, nullptr);
    REQUIRE(ctx);
    fgp_tick(ctx, 0);
    fgp_tick(ctx, 5000000);
    CHECK(h.reads == 0);
    CHECK(cfgtest::tget(ctx, "camera.pan_speed") == doctest::Approx(1.0));
    fgp_destroy(ctx);
}

TEST_CASE("embedded data is indexed by path under data/") {
    const fgp::embedded::File *f = fgp::embedded::find("tunables.json");
    REQUIRE(f != nullptr);
    CHECK(*f->len > 100);
    CHECK(f->data[*f->len] == 0);
    CHECK(fgp::embedded::find("presets/walk-medium.json") != nullptr);
    CHECK(fgp::embedded::find("schema/tunables.schema.json") == nullptr);
    CHECK(fgp::embedded::find("nope.json") == nullptr);
}
