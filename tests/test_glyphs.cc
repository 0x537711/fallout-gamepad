/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* G01: the embedded glyph atlas covers every input the binding files use, in every family and
 * both sets, and the embedded atlas images match the atlas.json layout. */

#include "doctest.h"

#include "config/embedded.h"

#include <cJSON.h>

#include <cstdint>
#include <cstring>
#include <set>
#include <string>

namespace {

const char *const kFamilies[] = {"xbox", "playstation", "nintendo", "deck", "generic"};
const char *const kSets[] = {"mono", "coloured"};

/* Not input names: glyphs the UX spec uses next to the inputs (arrows, hold/tap/release marks). */
const char *const kExtra[] = {"arrow_up", "arrow_down",   "arrow_left", "arrow_right",
                              "mark_tap", "mark_release", "dpad",       "dpad_lr",
                              "dpad_ud",  "ls_click",     "rs_click",   "rs"};

cJSON *parse_embedded(const char *path) {
    const fgp::embedded::File *f = fgp::embedded::find(path);
    REQUIRE_MESSAGE(f, path);
    cJSON *j = cJSON_Parse(reinterpret_cast<const char *>(f->data));
    REQUIRE_MESSAGE(j, path);
    return j;
}

const cJSON *lookup(const cJSON *sets, const char *set, const char *family, const char *id) {
    const cJSON *s = cJSON_GetObjectItem(sets, set);
    for (const char *fam : {family, "common"}) {
        const cJSON *g = cJSON_GetObjectItem(cJSON_GetObjectItem(s, fam), id);
        if (g)
            return g;
    }
    return nullptr;
}

uint32_t be32(const unsigned char *p) {
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | p[3];
}

} // namespace

TEST_CASE("glyphs: every input the bindings use has a glyph in every family and set") {
    std::set<std::string> ids(std::begin(kExtra), std::end(kExtra));
    int files = 0;
    for (const fgp::embedded::File *f = fgp::embedded::kFiles; f->path; ++f) {
        if (std::strncmp(f->path, "bindings/", 9) != 0)
            continue;
        ++files;
        cJSON *root = parse_embedded(f->path);
        const cJSON *ctxs = cJSON_GetObjectItem(root, "contexts");
        const cJSON *c = nullptr;
        cJSON_ArrayForEach(c, ctxs) {
            const cJSON *in = nullptr;
            cJSON_ArrayForEach(in, cJSON_GetObjectItem(c, "inputs")) ids.insert(in->string);
        }
        cJSON_Delete(root);
    }
    REQUIRE(files >= 3);
    REQUIRE(ids.count("a"));
    REQUIRE(ids.count("ls_up"));
    REQUIRE(ids.count("dpad_down"));
    REQUIRE(ids.count("view"));

    cJSON *atlas = parse_embedded("glyphs/atlas.json");
    const cJSON *sets = cJSON_GetObjectItem(atlas, "sets");
    for (const char *set : kSets)
        for (const char *fam : kFamilies)
            for (const std::string &id : ids) {
                INFO(set << "/" << fam << "/" << id);
                CHECK(lookup(sets, set, fam, id.c_str()) != nullptr);
            }
    cJSON_Delete(atlas);
}

TEST_CASE("glyphs: atlas images are embedded at 1x, 2x, 3x and match atlas.json") {
    cJSON *atlas = parse_embedded("glyphs/atlas.json");
    const cJSON *size = cJSON_GetObjectItem(atlas, "size");
    const int w = cJSON_GetArrayItem(size, 0)->valueint, h = cJSON_GetArrayItem(size, 1)->valueint;
    for (int n = 1; n <= 3; ++n) {
        std::string path = "glyphs/atlas@" + std::to_string(n) + "x.png";
        const fgp::embedded::File *f = fgp::embedded::find(path.c_str());
        REQUIRE_MESSAGE(f, path);
        REQUIRE(*f->len > 33);
        static const unsigned char sig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
        CHECK(std::memcmp(f->data, sig, 8) == 0);
        CHECK(be32(f->data + 16) == uint32_t(w * n));
        CHECK(be32(f->data + 20) == uint32_t(h * n));
    }
    /* every rect lies inside the atlas */
    const cJSON *set = nullptr;
    cJSON_ArrayForEach(set, cJSON_GetObjectItem(atlas, "sets")) {
        const cJSON *fam = nullptr;
        cJSON_ArrayForEach(fam, set) {
            const cJSON *g = nullptr;
            cJSON_ArrayForEach(g, fam) {
                int x = cJSON_GetArrayItem(g, 0)->valueint, y = cJSON_GetArrayItem(g, 1)->valueint;
                int gw = cJSON_GetArrayItem(g, 2)->valueint,
                    gh = cJSON_GetArrayItem(g, 3)->valueint;
                INFO(g->string);
                CHECK(x >= 0);
                CHECK(y >= 0);
                CHECK(x + gw <= w);
                CHECK(y + gh <= h);
                /* badge sizes (UX 6.1), and 28x28 for our own wheel icons */
                const bool ok = (gw == 11 && gh == 11) || (gw == 15 && gh == 9) ||
                                (gw == 7 && gh == 7) || (gw == 28 && gh == 28);
                CHECK(ok);
            }
        }
    }
    cJSON_Delete(atlas);
}
