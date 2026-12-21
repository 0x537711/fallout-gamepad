/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#include "doctest.h"

#include "embed_sample.h"

TEST_CASE("test harness runs") {
    CHECK(1 + 1 == 2);
}

TEST_CASE("cmake/embed.cmake turns a file into a C array") {
    static const char expected[] = "fgp embed sample\n";
    REQUIRE(fgp_embed_sample_txt_len == sizeof(expected) - 1);
    for (unsigned long i = 0; i < fgp_embed_sample_txt_len; ++i)
        CHECK(fgp_embed_sample_txt[i] == static_cast<unsigned char>(expected[i]));
}
