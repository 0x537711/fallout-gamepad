/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* T01: the session measurement report. */

#include "doctest.h"

#include "bind_rig.h"
#include "tuning/report.h"

#include "cJSON.h"

#include <string>

using bindtest::Rig;
namespace report = fgp::report;

namespace {

cJSON *parse(const std::string &s) {
    cJSON *o = cJSON_Parse(s.c_str());
    REQUIRE(o);
    return o;
}

} // namespace

TEST_CASE("report: value sets split when the tunables change; measurements sit in their set") {
    Rig r;
    r.tick();
    CHECK(report::value_sets(*r.ctx) == 1);
    /* a declared edge in the main-menu-less fallback: emit one bump by hand through events */
    fgp::emit_event(*r.ctx,
                    "{\"event\":\"nav.bump\",\"screen\":\"s\",\"node\":\"n\",\"dir\":\"up\"}");
    REQUIRE(fgp_tunable_set(r.ctx, "walk.lookahead_hexes", 6) == FGP_OK);
    r.tick();
    CHECK(report::value_sets(*r.ctx) == 2);
    fgp::emit_event(*r.ctx, "{\"event\":\"focus\",\"screen\":\"s\",\"node\":\"n\"}");
    /* setting the same value again is no new set */
    REQUIRE(fgp_tunable_set(r.ctx, "walk.lookahead_hexes", 6) == FGP_OK);
    r.tick();
    CHECK(report::value_sets(*r.ctx) == 2);

    cJSON *o = parse(report::json_text(*r.ctx, "test"));
    const cJSON *sets = cJSON_GetObjectItemCaseSensitive(o, "value_sets");
    REQUIRE(cJSON_GetArraySize(sets) == 2);
    const cJSON *s0 = cJSON_GetArrayItem(sets, 0), *s1 = cJSON_GetArrayItem(sets, 1);
    const cJSON *m0 = cJSON_GetObjectItemCaseSensitive(s0, "measurements");
    CHECK(
        cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(m0, "nav_bumps"), "total")
            ->valuedouble == 1);
    const cJSON *m1 = cJSON_GetObjectItemCaseSensitive(s1, "measurements");
    CHECK(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(m1, "focus"), "moves")
              ->valuedouble == 1);
    CHECK_FALSE(cJSON_GetObjectItemCaseSensitive(m1, "nav_bumps"));
    const cJSON *ch = cJSON_GetObjectItemCaseSensitive(s1, "changed_from_previous");
    CHECK(cJSON_GetObjectItemCaseSensitive(ch, "walk.lookahead_hexes")->valuedouble == 6);
    CHECK(cJSON_GetObjectItemCaseSensitive(
        cJSON_GetObjectItemCaseSensitive(s1, "differs_from_default"), "walk.lookahead_hexes"));
    CHECK(cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(s0, "values"),
                                           "walk.lookahead_hexes"));
    /* contexts and input mode are sampled */
    CHECK(cJSON_GetObjectItemCaseSensitive(m0, "contexts"));
    cJSON_Delete(o);
}

TEST_CASE("report: written on demand and at exit to reports/, with a markdown summary") {
    fgp_test::FakeHost *fh = nullptr;
    {
        Rig r({}, true, "/user");
        fh = &r.fh;
        report::set_stamp_for_tests(*r.ctx, "20261219-120000");
        r.tick();
        r.run(200);
        std::string path, err;
        REQUIRE(report::write(*r.ctx, "on_demand", &path, &err));
        CHECK(path == "reports/20261219-120000.json");
        CHECK(r.fh.files.count("reports/20261219-120000.md") == 1);
        CHECK(r.fh.files["reports/20261219-120000.md"].data.find("No verdicts") !=
              std::string::npos);
        /* a second one in the same second gets its own name */
        REQUIRE(report::write(*r.ctx, "on_demand", &path, &err));
        CHECK(path == "reports/20261219-120000-2.json");
        r.fh.writes.clear();
        fgp_destroy(r.ctx);
        r.ctx = nullptr;
        bool exit_written = false;
        for (const std::string &w : r.fh.writes)
            exit_written = exit_written || w == "reports/20261219-120000-3.json";
        CHECK(exit_written);
        cJSON *o = parse(r.fh.files["reports/20261219-120000-3.json"].data);
        CHECK(std::string(cJSON_GetObjectItemCaseSensitive(o, "reason")->valuestring) == "exit");
        cJSON_Delete(o);
    }
    (void)fh;
}

TEST_CASE("report: a host that cannot create reports/ gets the flat fallback name") {
    Rig r({}, true, "/user");
    report::set_stamp_for_tests(*r.ctx, "20261219-130000");
    r.tick();
    fgp_host h = r.fh.host();
    (void)h;
    /* make every write under reports/ fail */
    r.fh.files.clear();
    std::string path, err;
    struct Guard {
        static int write(void *u, const char *p, const char *d, size_t n) {
            if (std::string(p).compare(0, 8, "reports/") == 0)
                return 0;
            fgp_test::FakeHost *f = static_cast<fgp_test::FakeHost *>(u);
            f->files[p].data.assign(d, n);
            return 1;
        }
    };
    r.ctx->host.write_file = Guard::write;
    REQUIRE(report::write(*r.ctx, "on_demand", &path, &err));
    CHECK(path == "fallout-gamepad-report-20261219-130000.json");
    CHECK(r.fh.files.count("fallout-gamepad-report-20261219-130000.md") == 1);
}

TEST_CASE("report: the state dump counts release_all events by reason (T1.5)") {
    Rig r;
    auto dump = [&r]() {
        char *json = nullptr;
        REQUIRE(fgp_debug_state_json(r.ctx, &json) == FGP_OK);
        cJSON *o = cJSON_Parse(json);
        fgp_free(json);
        REQUIRE(o);
        return o;
    };
    auto rp_num = [](cJSON *o, const char *k) {
        const cJSON *v = cJSON_GetObjectItemCaseSensitive(
            cJSON_GetObjectItem(cJSON_GetObjectItem(o, "modules"), "report"), k);
        return cJSON_IsNumber(v) ? v->valuedouble : -1;
    };
    /* before the first tick there is no value set: the event is still counted */
    CHECK(report::value_sets(*r.ctx) == 0);
    fgp::emit_event(*r.ctx, "{\"event\":\"release_all\",\"reason\":\"disconnect\"}");
    {
        cJSON *o = dump();
        CHECK(rp_num(o, "release_all") == 1);
        cJSON_Delete(o);
    }
    r.tick();
    REQUIRE(report::value_sets(*r.ctx) == 1);
    fgp::emit_event(*r.ctx, "{\"event\":\"release_all\",\"reason\":\"recovery_chord\"}");
    fgp::emit_event(*r.ctx, "{\"event\":\"focus\",\"screen\":\"s\",\"node\":\"n\"}");
    cJSON *o = dump();
    CHECK(rp_num(o, "release_all") == 2);
    const cJSON *by = cJSON_GetObjectItemCaseSensitive(
        cJSON_GetObjectItem(cJSON_GetObjectItem(o, "modules"), "report"), "release_all_by_reason");
    REQUIRE(cJSON_IsObject(by));
    CHECK(cJSON_GetObjectItemCaseSensitive(by, "disconnect")->valuedouble == 1);
    CHECK(cJSON_GetObjectItemCaseSensitive(by, "recovery_chord")->valuedouble == 1);
    cJSON_Delete(o);

    /* the per-value-set soft_locks group is unchanged: only the event inside the set counts */
    cJSON *rep = parse(report::json_text(*r.ctx, "test"));
    const cJSON *s0 = cJSON_GetArrayItem(cJSON_GetObjectItemCaseSensitive(rep, "value_sets"), 0);
    const cJSON *sl = cJSON_GetObjectItemCaseSensitive(
        cJSON_GetObjectItemCaseSensitive(s0, "measurements"), "soft_locks");
    REQUIRE(sl);
    CHECK(cJSON_GetObjectItemCaseSensitive(sl, "release_all.recovery_chord")->valuedouble == 1);
    CHECK(cJSON_GetObjectItemCaseSensitive(sl, "recovery_chord")->valuedouble == 1);
    CHECK_FALSE(cJSON_GetObjectItemCaseSensitive(sl, "release_all.disconnect"));
    cJSON_Delete(rep);
}
