/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* .fgps v1 parser (L12). */

#include "doctest.h"

#include "fallout_gamepad/fallout_gamepad.h"
#include "harness/script.h"

#include <fstream>
#include <sstream>
#include <string>

namespace h = fgp::harness;

namespace {

std::string fixture(const std::string &name) {
    std::ifstream f(std::string(FGP_FIXTURE_DIR) + "/scripts/" + name, std::ios::binary);
    REQUIRE_MESSAGE(f.good(), "missing fixture " << name);
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

bool parse(const std::string &text, h::Script *s, h::ParseError *e) {
    return h::parse(text.data(), text.size(), s, e);
}

} // namespace

TEST_CASE("fgps: the all-commands fixture parses") {
    h::Script s;
    h::ParseError e;
    REQUIRE_MESSAGE(parse(fixture("valid-all.fgps"), &s, &e), e.line << ": " << e.message);
    REQUIRE(s.cmds.size() == 27);

    const h::Command &profile = s.cmds[0];
    CHECK(profile.op == h::Op::Profile);
    CHECK(profile.line == 3);
    CHECK(profile.name == "fo2");

    CHECK(s.cmds[1].op == h::Op::Device);
    CHECK(s.cmds[1].ival == FGP_FAMILY_PLAYSTATION);
    CHECK(s.cmds[2].op == h::Op::Timeout);
    CHECK(s.cmds[2].dur_us == 120000000ull);
    CHECK(s.cmds[3].op == h::Op::Preset);
    CHECK(s.cmds[3].name == "walk-medium");
    CHECK(s.cmds[3].text == "preset walk-medium"); /* comment cut */

    const h::Command &wu = s.cmds[4];
    CHECK(wu.op == h::Op::WaitUntil);
    CHECK(wu.line == 8);
    CHECK(wu.has_dur);
    CHECK(wu.dur_us == 20000000ull);
    REQUIRE(wu.preds.size() == 1);
    CHECK(wu.preds[0].path == "screen");
    CHECK(wu.preds[0].cmp == h::Cmp::Eq);
    CHECK(wu.preds[0].value == "mainmenu");

    const h::Command &wu2 = s.cmds[5];
    CHECK_FALSE(wu2.has_dur);
    REQUIRE(wu2.preds.size() == 2);
    CHECK(wu2.preds[0].path == "conditions");
    CHECK(wu2.preds[0].value == "combat,!dialog");
    CHECK(wu2.preds[1].path == "tunables.values.stick.l.deadzone");
    CHECK(wu2.preds[1].cmp == h::Cmp::Ge);
    CHECK(wu2.preds[1].value == "0.1");

    CHECK(s.cmds[6].op == h::Op::Wait);
    CHECK(s.cmds[6].dur_us == 500000ull);
    CHECK_FALSE(s.cmds[6].polls);
    CHECK(s.cmds[7].polls);
    CHECK(s.cmds[7].ival == 3);

    const h::Command &ex = s.cmds[9];
    CHECK(ex.op == h::Op::Expect);
    REQUIRE(ex.preds.size() == 3);
    CHECK(ex.preds[0].cmp == h::Cmp::Ne);
    CHECK(ex.preds[1].cmp == h::Cmp::Le);
    CHECK(ex.preds[2].path == "host.screen_tag");
    CHECK(ex.preds[2].value == "main menu");

    CHECK(s.cmds[10].op == h::Op::Press);
    CHECK(s.cmds[10].ival == FGP_BTN_DPAD_DOWN);
    CHECK(s.cmds[10].count == 1);
    CHECK(s.cmds[11].count == 6);
    CHECK(s.cmds[12].op == h::Op::Hold);
    CHECK(s.cmds[12].ival == FGP_BTN_START);
    CHECK(s.cmds[12].dur_us == 500000ull);

    const h::Command &st = s.cmds[13];
    CHECK(st.op == h::Op::Stick);
    CHECK(st.ival == 0);
    CHECK(st.x == doctest::Approx(0.0));
    CHECK(st.y == doctest::Approx(-1.0));
    CHECK(s.cmds[14].ival == 1);
    CHECK(s.cmds[15].op == h::Op::Trigger);
    CHECK(s.cmds[15].ival == 1);
    CHECK(s.cmds[15].x == doctest::Approx(1.0));

    CHECK(s.cmds[16].op == h::Op::Key);
    CHECK(s.cmds[16].ival == 0);
    CHECK(s.cmds[17].ival == 1);
    CHECK(s.cmds[18].op == h::Op::Host);
    CHECK(s.cmds[18].name == "quickload");
    CHECK(s.cmds[19].op == h::Op::Dump);
    CHECK(s.cmds[19].name.empty());
    CHECK(s.cmds[20].name == "mainmenu");
    CHECK(s.cmds[21].op == h::Op::SnapshotUi);
    CHECK(s.cmds[22].op == h::Op::SnapshotScene);
    CHECK(s.cmds[22].name == "arroyo-1");
    CHECK(s.cmds[23].op == h::Op::Step);
    CHECK(s.cmds[23].ival == 0);
    CHECK(s.cmds[24].ival == 5);
    const h::Command &fc = s.cmds[25];
    CHECK(fc.op == h::Op::FrameCheck);
    CHECK(fc.name == "fc-world");
    CHECK(fc.frame.margin == 3);
    CHECK_FALSE(fc.frame.margins_black);
    CHECK(fc.frame.exclude);
    CHECK(s.cmds[26].op == h::Op::Exit);
    CHECK(s.cmds[26].line == 30);
}

TEST_CASE("fgps: error fixtures report their line and problem") {
    struct Case {
        const char *file;
        int line;
        const char *message;
    };
    const Case cases[] = {
        {"err-unknown-command.fgps", 3, "unknown command 'frobnicate'"},
        {"err-bad-duration.fgps", 2, "invalid duration '20sec'"},
        {"err-bad-button.fgps", 2, "unknown button 'jump'"},
        {"err-trigger-as-button.fgps", 1, "'rt' is a trigger"},
        {"err-missing-arg.fgps", 3, "usage: hold BUTTON DUR"},
        {"err-version.fgps", 1, "unsupported script version"},
        {"err-unterminated-quote.fgps", 1, "unterminated quote"},
        {"err-bad-predicate.fgps", 1, "expected a predicate"},
        {"err-stick-range.fgps", 1, "-1..1"},
        {"err-snapshot-kind.fgps", 1, "usage: snapshot ui|scene NAME"},
    };
    for (const Case &c : cases) {
        CAPTURE(c.file);
        h::Script s;
        h::ParseError e;
        CHECK_FALSE(parse(fixture(c.file), &s, &e));
        CHECK(e.line == c.line);
        CHECK_MESSAGE(e.message.find(c.message) != std::string::npos, e.message);
    }
}

TEST_CASE("fgps: lexical details") {
    h::Script s;
    h::ParseError e;
    SUBCASE("empty and comment-only scripts are valid and empty") {
        CHECK(parse("", &s, &e));
        CHECK(s.cmds.empty());
        CHECK(parse("# fgps v1\n\n   # nothing\n", &s, &e));
        CHECK(s.cmds.empty());
    }
    SUBCASE("CRLF line ends and a missing final newline") {
        REQUIRE(parse("press a\r\nstep\r\nexit", &s, &e));
        REQUIRE(s.cmds.size() == 3);
        CHECK(s.cmds[2].line == 3);
        CHECK(s.cmds[0].text == "press a");
    }
    SUBCASE("a '#' inside a token is not a comment") {
        REQUIRE(parse("expect screen=a#b # real comment\n", &s, &e));
        CHECK(s.cmds[0].preds[0].value == "a#b");
        CHECK(s.cmds[0].text == "expect screen=a#b");
    }
    SUBCASE("a version header after the first command is just a comment") {
        CHECK(parse("press a\n# fgps v9\n", &s, &e));
    }
    SUBCASE("a quoted command word is unknown") {
        CHECK_FALSE(parse("\"press\" a\n", &s, &e));
        CHECK(e.message.find("unknown command") != std::string::npos);
    }
    SUBCASE("argument errors") {
        CHECK_FALSE(parse("press a 0\n", &s, &e));
        CHECK_FALSE(parse("press a 101\n", &s, &e));
        CHECK_FALSE(parse("trigger rt 1.5 100ms\n", &s, &e));
        CHECK_FALSE(parse("trigger up 1 100ms\n", &s, &e));
        CHECK_FALSE(parse("device gamecube\n", &s, &e));
        CHECK_FALSE(parse("key escape sideways\n", &s, &e));
        CHECK_FALSE(parse("wait 3 seconds\n", &s, &e));
        CHECK_FALSE(parse("step 0\n", &s, &e));
        CHECK_FALSE(parse("exit 1\n", &s, &e));
        CHECK_FALSE(parse("dump ../x\n", &s, &e));
        CHECK_FALSE(parse("expect screen=\n", &s, &e));
        CHECK_FALSE(parse("expect scr$een=x\n", &s, &e));
    }
}

TEST_CASE("fgps: nowait on hold, stick and trigger (K01)") {
    h::Script s;
    h::ParseError e;
    REQUIRE(parse("trigger lt 1 2s nowait\nstick right 1 0 1s nowait\nhold a 100ms nowait\n"
                  "stick left 0 1 50ms\n",
                  &s, &e));
    REQUIRE(s.cmds.size() == 4);
    CHECK(s.cmds[0].nowait);
    CHECK(s.cmds[0].x == 1.0f);
    CHECK(s.cmds[0].dur_us == 2000000u);
    CHECK(s.cmds[1].nowait);
    CHECK(s.cmds[2].nowait);
    CHECK_FALSE(s.cmds[3].nowait);
    CHECK_FALSE(parse("trigger lt 1 nowait\n", &s, &e));
    CHECK_FALSE(parse("press a nowait\n", &s, &e));
}

TEST_CASE("fgps: durations and names") {
    uint64_t us = 0;
    CHECK(h::parse_duration("500ms", &us));
    CHECK(us == 500000ull);
    CHECK(h::parse_duration("1.5s", &us));
    CHECK(us == 1500000ull);
    CHECK(h::parse_duration("2m", &us));
    CHECK(us == 120000000ull);
    CHECK(h::parse_duration("0ms", &us));
    CHECK(us == 0ull);
    CHECK_FALSE(h::parse_duration("5", &us));
    CHECK_FALSE(h::parse_duration("ms", &us));
    CHECK_FALSE(h::parse_duration("-1s", &us));
    CHECK_FALSE(h::parse_duration("1h", &us));
    CHECK_FALSE(h::parse_duration("1.2.3s", &us));
    CHECK_FALSE(h::parse_duration("99999m", &us));

    CHECK(h::button_from_name("a") == FGP_BTN_SOUTH);
    CHECK(h::button_from_name("north") == FGP_BTN_NORTH);
    CHECK(h::button_from_name("view") == FGP_BTN_BACK);
    CHECK(h::button_from_name("dpad_left") == FGP_BTN_DPAD_LEFT);
    CHECK(h::button_from_name("touchpad") == FGP_BTN_TOUCHPAD);
    CHECK(h::button_from_name("A") == -1);
    CHECK(h::family_from_name("steamdeck") == FGP_FAMILY_STEAMDECK);
    CHECK(h::family_from_name("") == -1);
}

TEST_CASE("fgps: walk_graph options (L13)") {
    h::Script s;
    h::ParseError e;
    REQUIRE_MESSAGE(parse("walk_graph\n"
                          "walk_graph report=mm.json frames=on activate=none\n"
                          "walk_graph activate=safe safe=options,credits screen=mainmenu\n",
                          &s, &e),
                    e.message);
    REQUIRE(s.cmds.size() == 3);
    CHECK(s.cmds[0].op == h::Op::WalkGraph);
    CHECK(s.cmds[0].walk.report.empty());
    CHECK_FALSE(s.cmds[0].walk.frames);
    CHECK_FALSE(s.cmds[0].walk.activate_safe);
    CHECK(s.cmds[1].walk.report == "mm.json");
    CHECK(s.cmds[1].walk.frames);
    CHECK_FALSE(s.cmds[1].walk.activate_safe);
    CHECK(s.cmds[2].walk.activate_safe);
    REQUIRE(s.cmds[2].walk.safe.size() == 2);
    CHECK(s.cmds[2].walk.safe[1] == "credits");
    CHECK(s.cmds[2].walk.screen == "mainmenu");

    const struct {
        const char *text, *message;
    } bad[] = {
        {"walk_graph frames=yes\n", "frames=on|off"},
        {"walk_graph activate=all\n", "activate=none|safe"},
        {"walk_graph activate=safe\n", "needs the whitelist safe="},
        {"walk_graph safe=options\n", "only used with activate=safe"},
        {"walk_graph report=a.json report=b.json\n", "given twice"},
        {"walk_graph colour=red\n", "expected OPTION=VALUE"},
        {"walk_graph frames\n", "expected OPTION=VALUE"},
        {"walk_graph activate=safe safe=a,,b\n", "invalid node id"},
    };
    for (const auto &b : bad) {
        CAPTURE(b.text);
        h::Script t;
        h::ParseError te;
        CHECK_FALSE(parse(b.text, &t, &te));
        CHECK(te.line == 1);
        CHECK_MESSAGE(te.message.find(b.message) != std::string::npos, te.message);
    }
}

TEST_CASE("fgps: walk primitives (W01)") {
    h::Script s;
    h::ParseError e;
    REQUIRE_MESSAGE(parse("move_to 17488\n"
                          "move_to @-96,48 run\n"
                          "move_to 5 walk\n"
                          "stop_move\n"
                          "query_path @0,-24\n"
                          "query_tile 100\n",
                          &s, &e),
                    e.message);
    REQUIRE(s.cmds.size() == 6);
    CHECK(s.cmds[0].op == h::Op::MoveTo);
    CHECK_FALSE(s.cmds[0].tile_rel);
    CHECK(s.cmds[0].ival == 17488);
    CHECK_FALSE(s.cmds[0].run);
    CHECK(s.cmds[1].tile_rel);
    CHECK(s.cmds[1].tile_dx == -96);
    CHECK(s.cmds[1].tile_dy == 48);
    CHECK(s.cmds[1].run);
    CHECK_FALSE(s.cmds[2].run);
    CHECK(s.cmds[3].op == h::Op::StopMove);
    CHECK(s.cmds[4].op == h::Op::QueryPath);
    CHECK(s.cmds[4].tile_rel);
    CHECK(s.cmds[4].tile_dy == -24);
    CHECK(s.cmds[5].op == h::Op::QueryTile);
    CHECK(s.cmds[5].ival == 100);

    const struct {
        const char *text, *message;
    } bad[] = {
        {"move_to\n", "usage: move_to TILE"},
        {"move_to 12 sprint\n", "usage: move_to TILE [walk|run]"},
        {"move_to -3\n", "expected a tile number or @DX,DY"},
        {"move_to @5\n", "expected a tile number or @DX,DY"},
        {"query_path @1,x\n", "expected a tile number or @DX,DY"},
        {"stop_move now\n", "usage: stop_move"},
        {"query_tile\n", "usage: query_tile TILE"},
    };
    for (const auto &b : bad) {
        CAPTURE(b.text);
        h::Script t;
        h::ParseError te;
        CHECK_FALSE(parse(b.text, &t, &te));
        CHECK(te.line == 1);
        CHECK_MESSAGE(te.message.find(b.message) != std::string::npos, te.message);
    }
}

TEST_CASE("fgps: hold_with (P01)") {
    h::Script s;
    h::ParseError e;
    REQUIRE_MESSAGE(
        parse("hold_with lb stick right 0.0 -1.0 300ms\n"
              "hold_with lb press dpad_right 2 then stick right 1 0 200ms then wait 100ms\n"
              "hold_with lb hold b 50ms\n",
              &s, &e),
        e.message);
    REQUIRE(s.cmds.size() == 3);
    CHECK(s.cmds[0].op == h::Op::HoldWith);
    CHECK(s.cmds[0].ival == FGP_BTN_LSHOULDER);
    REQUIRE(s.cmds[0].with.size() == 1);
    CHECK(s.cmds[0].with[0].op == h::Op::Stick);
    CHECK(s.cmds[0].with[0].ival == 1);
    CHECK(s.cmds[0].with[0].y == -1.0f);
    CHECK(s.cmds[0].dur_us == h::kHoldWithLeadUs + 300000);
    REQUIRE(s.cmds[1].with.size() == 3);
    CHECK(s.cmds[1].with[0].op == h::Op::Press);
    CHECK(s.cmds[1].with[0].count == 2);
    CHECK(s.cmds[1].with[2].op == h::Op::Wait);
    CHECK(s.cmds[1].dur_us == h::kHoldWithLeadUs + 4 * h::kHoldWithTapUs + 300000);
    CHECK(s.cmds[2].with[0].op == h::Op::Hold);

    const struct {
        const char *text, *message;
    } bad[] = {
        {"hold_with lb\n", "usage: hold_with BUTTON PART"},
        {"hold_with lb jump 1\n", "unknown part 'jump'"},
        {"hold_with lb stick right 0 -1\n", "hold_with stick: usage: stick"},
        {"hold_with lb stick right 0 -1 1s then\n", "empty part"},
        {"hold_with xx stick right 0 -1 1s\n", "unknown button 'xx'"},
    };
    for (const auto &b : bad) {
        h::Script s2;
        h::ParseError e2;
        CHECK_FALSE(parse(b.text, &s2, &e2));
        CHECK_MESSAGE(e2.message.find(b.message) != std::string::npos, b.text, " -> ", e2.message);
    }
}

TEST_CASE("fgps: graph off|on SCREEN") {
    h::Script s;
    h::ParseError e;
    REQUIRE_MESSAGE(parse("graph off prefs\ngraph on prefs\n", &s, &e), e.message);
    REQUIRE(s.cmds.size() == 2);
    CHECK(s.cmds[0].op == h::Op::Graph);
    CHECK(s.cmds[0].ival == 0);
    CHECK(s.cmds[0].name == "prefs");
    CHECK(s.cmds[1].ival == 1);
    CHECK_FALSE(parse("graph prefs\n", &s, &e));
    CHECK_FALSE(parse("graph toggle prefs\n", &s, &e));
    CHECK_FALSE(parse("graph off a b\n", &s, &e));
}

TEST_CASE("fgps: frame_check NAME [margin=N] [margins=black|skip] [exclude=on|off] (T1.6)") {
    h::Script s;
    h::ParseError e;
    REQUIRE_MESSAGE(parse("frame_check fc-1\n"
                          "frame_check fc-neg exclude=off margins=black margin=0\n",
                          &s, &e),
                    e.message);
    REQUIRE(s.cmds.size() == 2);
    CHECK(s.cmds[0].op == h::Op::FrameCheck);
    CHECK(s.cmds[0].name == "fc-1");
    CHECK(s.cmds[0].frame.margin == -1); /* kFrameCheckMarginPx */
    CHECK(s.cmds[0].frame.margins_black);
    CHECK(s.cmds[0].frame.exclude);
    CHECK(s.cmds[1].frame.margin == 0);
    CHECK(s.cmds[1].frame.margins_black);
    CHECK_FALSE(s.cmds[1].frame.exclude);

    const char *bad[] = {
        "frame_check\n",                      /* NAME is required */
        "frame_check margin=2\n",             /* an option is not a name */
        "frame_check fc margin=-1\n",         /* out of range */
        "frame_check fc margin=65\n",         /* out of range */
        "frame_check fc margins=white\n",     /* black or skip */
        "frame_check fc exclude=maybe\n",     /* on or off */
        "frame_check fc colour=on\n",         /* unknown option */
        "frame_check fc margin=1 margin=2\n", /* given twice */
        "frame_check fc extra\n",             /* not KEY=VALUE */
    };
    for (const char *t : bad) {
        CAPTURE(t);
        CHECK_FALSE(parse(t, &s, &e));
    }
    CHECK_FALSE(parse("wait 1 polls\nframe_check fc extra\n", &s, &e));
    CHECK(e.line == 2);
    CHECK(e.message.find("frame_check") != std::string::npos);
}

TEST_CASE("fgps: trace start/stop parse; nested start and stray stop are errors") {
    h::Script s;
    h::ParseError e;
    REQUIRE_MESSAGE(parse("trace start k01\nwait 1s\ntrace stop\nwalk_route r.json "
                          "trace_csv=off\n",
                          &s, &e),
                    e.message);
    REQUIRE(s.cmds.size() == 4);
    CHECK(s.cmds[0].op == h::Op::Trace);
    CHECK(s.cmds[0].ival == 1);
    CHECK(s.cmds[0].name == "k01");
    CHECK(s.cmds[2].op == h::Op::Trace);
    CHECK(s.cmds[2].ival == 0);
    CHECK_FALSE(s.cmds[3].trace_csv);
    CHECK(parse("walk_route r.json report=x trace_csv=on\n", &s, &e));
    CHECK(s.cmds[0].trace_csv);
    CHECK_FALSE(parse("walk_route r.json trace_csv=maybe\n", &s, &e));
    CHECK_FALSE(parse("trace start a\ntrace start b\ntrace stop\n", &s, &e));
    CHECK(e.line == 2);
    CHECK_FALSE(parse("trace stop\n", &s, &e));
    CHECK(e.line == 1);
    CHECK_FALSE(parse("trace start a\nwalk_route r.json\ntrace stop\n", &s, &e));
    CHECK(e.line == 2);
    CHECK_FALSE(parse("trace start a\n", &s, &e)); /* never stopped */
    CHECK_FALSE(parse("trace start\n", &s, &e));
    CHECK_FALSE(parse("trace stop now\n", &s, &e));
    CHECK_FALSE(parse("trace pause\n", &s, &e));
    CHECK_FALSE(parse("trace start bad/name\ntrace stop\n", &s, &e));
}
