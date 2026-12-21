/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* Hex lattice data file (C01, architecture §3.10). */

#include "doctest.h"

#include "world/lattice.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>

namespace w = fgp::world;

TEST_CASE("lattice: the shipped data for every profile") {
    for (const char *profile : {"fo2", "fo1in2", "fo1ce"}) {
        CAPTURE(profile);
        w::Lattice l;
        std::string err;
        REQUIRE_MESSAGE(w::load_lattice(profile, &l, &err), err);
        CHECK(l.name == "fallout");
        /* the engine's tile box (tile.cc grid art) and tileToScreenXY + (16, 8) */
        CHECK(l.box_w == 32);
        CHECK(l.box_h == 16);
        CHECK(l.centre_x == 16);
        CHECK(l.centre_y == 8);
        REQUIRE(l.directions.size() == 12);
        const char *order[] = {"e", "ene", "ne", "n", "nw", "wnw",
                               "w", "wsw", "sw", "s", "se", "ese"};
        double prev = -1;
        for (size_t i = 0; i < 12; ++i) {
            const w::LatticeDirection &d = l.directions[i];
            CAPTURE(d.name);
            CHECK(d.name == order[i]);
            CHECK(d.between == (i % 2 == 1));
            /* the reference angle matches the net offset (screen +y is down) */
            double a = std::atan2(-static_cast<double>(d.net.dy), d.net.dx) * 180.0 / M_PI;
            const double diff = std::fmod(std::fabs(a - d.angle_deg), 360.0);
            CHECK(std::min(diff, 360.0 - diff) < 1.0);
            /* counter-clockwise order */
            const double ccw = a < 0 ? a + 360 : a;
            CHECK(ccw > prev);
            prev = ccw;
        }
        /* pointy-top: E/W abut at the box width; diagonal rows are 3/4 of the box height apart */
        CHECK(l.find("e")->first.dx == l.box_w);
        CHECK(l.find("e")->first.dy == 0);
        CHECK(l.find("ne")->first.dx == l.box_w / 2);
        CHECK(l.find("ne")->first.dy == -l.box_h * 3 / 4);
        CHECK(l.find("n")->net.dx == 0);
        CHECK(l.find("n")->net.dy == -24);
        CHECK(l.find("ene")->net.dx == 48);
        /* opposite directions cancel */
        for (size_t i = 0; i < 6; ++i) {
            const w::LatticeDirection &a = l.directions[i], &b = l.directions[i + 6];
            CHECK(a.net.dx == -b.net.dx);
            CHECK(a.net.dy == -b.net.dy);
        }
    }
}

TEST_CASE("lattice: errors name the file and the JSON path") {
    w::Lattice l;
    std::string err;
    CHECK_FALSE(w::load_lattice("nope", &l, &err));
    CHECK(err.find("profiles/hex.json") != std::string::npos);
    CHECK(err.find("nope") != std::string::npos);
    const char bad[] =
        R"({"version":1,"profiles":{"x":"y"},"lattices":{"y":{"box":{"w":32,"h":16},)"
        R"("centre":{"x":16,"y":8},"neighbours":{"e":{"dx":32,"dy":0}},"between":{},)"
        R"("order":["e","up"]}}})";
    CHECK_FALSE(w::parse_lattice(bad, std::strlen(bad), "t.json", "x", &l, &err));
    CHECK(err.find("t.json") != std::string::npos);
    CHECK(err.find("order") != std::string::npos);
}
