# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

# Test sources are picked up by glob: tests/test_*.cc (C++ doctest) and tests/main.cc.
file(GLOB FGP_TEST_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/test_*.cc")
if(NOT FGP_HARNESS)
  list(FILTER FGP_TEST_SOURCES EXCLUDE REGEX "/test_(script|runner|walker|probe|route|framecheck)\\.cc$")
endif()

fgp_embed_files(FGP_TEST_SOURCES FILES ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/sample.txt)

# FakeHost and snapshot loader (L07)
file(GLOB FGP_FAKE_HOST_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/fake_host/*.cc")

add_executable(fgp-tests main.cc ${FGP_TEST_SOURCES} ${FGP_FAKE_HOST_SOURCES})
target_compile_definitions(fgp-tests PRIVATE FGP_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
target_include_directories(fgp-tests PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}
  ${PROJECT_SOURCE_DIR}/third_party/doctest
  ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(fgp-tests PRIVATE fallout_gamepad::core fallout_gamepad::cjson)
target_compile_definitions(fgp-tests PRIVATE FGP_GOLDEN_DIR="${CMAKE_CURRENT_SOURCE_DIR}/golden")
# L09: tests write artefacts (screen dumps) here for the schema checks below.
target_compile_definitions(fgp-tests PRIVATE FGP_TEST_OUT_DIR="${CMAKE_CURRENT_BINARY_DIR}/out")
if(TARGET fgp_sdl2)
  # SDL2 renderer tests (offscreen software renderer only; no window is ever created)
  target_link_libraries(fgp-tests PRIVATE fallout_gamepad::sdl2)
  target_compile_definitions(fgp-tests PRIVATE FGP_TEST_SDL2=1
    FGP_BUNDLED_GAMECONTROLLERDB="${FGP_GAMECONTROLLERDB}")
endif()
fgp_warnings(fgp-tests)

add_test(NAME fgp-tests COMMAND fgp-tests)

# C99 smoke test (added by L02).
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/c_api_smoke.c")
  add_executable(c-api-smoke c_api_smoke.c)
  target_link_libraries(c-api-smoke PRIVATE fallout_gamepad::core)
  target_compile_options(c-api-smoke PRIVATE -std=c99 -pedantic -Wall -Wextra -Werror)
  add_test(NAME c-api-smoke COMMAND c-api-smoke)
endif()

# L03: no feel literals in feel modules (and the check itself detects them), data schemas.
add_test(NAME feel-literals COMMAND sh ${PROJECT_SOURCE_DIR}/tools/check-feel-literals.sh
         ${PROJECT_SOURCE_DIR})
add_test(NAME feel-literals-detects COMMAND sh ${PROJECT_SOURCE_DIR}/tools/check-feel-literals.sh
         ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/feel-literals)
set_tests_properties(feel-literals-detects PROPERTIES
  PASS_REGULAR_EXPRESSION "check-feel-literals: 3 literal\\(s\\) found"
  FAIL_REGULAR_EXPRESSION "'(64|2\\.5|0|1)'")
find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
  add_test(NAME data-schemas COMMAND ${Python3_EXECUTABLE}
           ${PROJECT_SOURCE_DIR}/tools/check-data-schemas.py ${PROJECT_SOURCE_DIR}/data
           tunables:tunables.json "preset:presets/*.json"
           contexts:contexts.json "bindings:bindings/*.json" hex:profiles/hex.json
           "wheel:wheels/*.json" help:help.json)
  set_tests_properties(data-schemas PROPERTIES SKIP_RETURN_CODE 77)
endif()

# G01: the checked-in glyph atlas is exactly what tools/build_glyphs.py produces from the SVG
# sources. Needs the pinned rasteriser (pip install -r tools/requirements-glyphs.txt); skipped
# without it. CI installs it and runs this in the data job.
if(Python3_Interpreter_FOUND)
  add_test(NAME glyph-atlas COMMAND ${Python3_EXECUTABLE}
           ${PROJECT_SOURCE_DIR}/tools/build_glyphs.py --check)
  set_tests_properties(glyph-atlas PROPERTIES SKIP_RETURN_CODE 77)
endif()

# L12: every result.json the runner tests produce validates against data/schema/result.schema.json.
if(Python3_Interpreter_FOUND AND FGP_HARNESS)
  set(FGP_RESULT_DIR "${CMAKE_CURRENT_BINARY_DIR}/harness-results")
  add_test(NAME harness-results COMMAND sh -c
           "rm -rf \"$1\" && mkdir -p \"$1/walk\" && FGP_TEST_RESULT_DIR=\"$1\" \"$2\" -tc='runner*,walker*'"
           sh ${FGP_RESULT_DIR} $<TARGET_FILE:fgp-tests>)
  set_tests_properties(harness-results PROPERTIES FIXTURES_SETUP fgp_harness_results)
  add_test(NAME result-schema COMMAND ${Python3_EXECUTABLE}
           ${PROJECT_SOURCE_DIR}/tools/check-data-schemas.py ${PROJECT_SOURCE_DIR}/data
           "result:${FGP_RESULT_DIR}/*.json")
  set_tests_properties(result-schema PROPERTIES FIXTURES_REQUIRED fgp_harness_results
                       SKIP_RETURN_CODE 77)
  # L13: the walk reports of the walker tests against data/schema/walk-report.schema.json.
  add_test(NAME walk-report-schema COMMAND ${Python3_EXECUTABLE}
           ${PROJECT_SOURCE_DIR}/tools/check-data-schemas.py ${PROJECT_SOURCE_DIR}/data
           "walk-report:${FGP_RESULT_DIR}/walk/*.json")
  set_tests_properties(walk-report-schema PROPERTIES FIXTURES_REQUIRED fgp_harness_results
                       SKIP_RETURN_CODE 77)
  # R02: the walk_route and choose_audit reports of the route tests, the trace report of the
  # runner's trace test (T1.1), and the committed routes and walk reports.
  add_test(NAME route-results COMMAND sh -c
           "rm -rf \"$1\" && mkdir -p \"$1/trace\" && FGP_TEST_RESULT_DIR=\"$1\" \"$2\" -tc='walk_route*,choose_audit*,runner: trace*'"
           sh ${CMAKE_CURRENT_BINARY_DIR}/route-results $<TARGET_FILE:fgp-tests>)
  set_tests_properties(route-results PROPERTIES FIXTURES_SETUP fgp_route_results)
  add_test(NAME route-schemas COMMAND ${Python3_EXECUTABLE}
           ${PROJECT_SOURCE_DIR}/tools/check-data-schemas.py ${PROJECT_SOURCE_DIR}/data
           "route-report:${CMAKE_CURRENT_BINARY_DIR}/route-results/route-*.json"
           "choose-audit:${CMAKE_CURRENT_BINARY_DIR}/route-results/choose-audit-*.json"
           "trace-report:${CMAKE_CURRENT_BINARY_DIR}/route-results/trace/*.trace.json"
           "route:${PROJECT_SOURCE_DIR}/harness-scripts/routes/*/*.json"
           "route-report:${PROJECT_SOURCE_DIR}/docs/plan/handover/reports/walk/route-*.json"
           "trace-report:${PROJECT_SOURCE_DIR}/docs/plan/handover/reports/walk/*.trace.json"
           "choose-audit:${PROJECT_SOURCE_DIR}/docs/plan/handover/reports/choose/choose-audit-*.json")
  set_tests_properties(route-schemas PROPERTIES FIXTURES_REQUIRED fgp_route_results
                       SKIP_RETURN_CODE 77)
endif()

# L09: screen graphs and snapshots against their schemas, including fresh fgp_debug_dump_screen
# output (written by the dump test cases, run as a ctest fixture first).
add_test(NAME screen-dumps COMMAND sh -c "rm -rf \"$1\" && \"$2\" -tc=\"$3\""
         sh ${CMAKE_CURRENT_BINARY_DIR}/out/dumps $<TARGET_FILE:fgp-tests>
         "*fgp_debug_dump_screen*,*dump without*")
set_tests_properties(screen-dumps PROPERTIES FIXTURES_SETUP screen_dumps)
if(Python3_Interpreter_FOUND)
  add_test(NAME screen-schemas COMMAND ${Python3_EXECUTABLE}
           ${PROJECT_SOURCE_DIR}/tools/check-data-schemas.py ${PROJECT_SOURCE_DIR}/data
           "screen:${CMAKE_CURRENT_SOURCE_DIR}/fixtures/screens/*/*.json"
           "snapshot:${CMAKE_CURRENT_SOURCE_DIR}/fixtures/snapshots/*.json"
           "snapshot:${CMAKE_CURRENT_BINARY_DIR}/out/dumps/*.json"
           "screen:${CMAKE_CURRENT_BINARY_DIR}/out/libscreens/*.json")
  set_tests_properties(screen-schemas PROPERTIES SKIP_RETURN_CODE 77 FIXTURES_REQUIRED screen_dumps)
endif()

# L10: fgp-validate exit codes (0 clean, 1 errors, 2 usage) and the validator fixtures' schemas.
if(TARGET fgp-validate)
  set(FGP_CLI_VALID ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/cli/valid)
  # The fixture main menu against its E03 snapshots and the shipped L06 contexts and bindings
  # (the library-drawn screens are checked by fgp-validate-data; they have no snapshots here).
  add_test(NAME fgp-validate-clean COMMAND fgp-validate --all --no-library --data ${FGP_CLI_VALID}
           --snapshots ${FGP_CLI_VALID}/snapshots --contexts ${PROJECT_SOURCE_DIR}/data/contexts.json
           --bindings ${PROJECT_SOURCE_DIR}/data/bindings/default.json)
  set_tests_properties(fgp-validate-clean PROPERTIES FAIL_REGULAR_EXPRESSION "warning\\[|error\\[")
  # The shipped data tree, with each binding preset layered on the defaults.
  add_test(NAME fgp-validate-data COMMAND fgp-validate --all --data ${PROJECT_SOURCE_DIR}/data
           --bindings ${PROJECT_SOURCE_DIR}/data/bindings/southpaw.json
           --bindings ${PROJECT_SOURCE_DIR}/data/bindings/x-wheel.json)
  add_test(NAME fgp-validate-errors COMMAND sh -c "\"$1\" --data \"$2\" >/dev/null 2>&1; test $? -eq 1"
           sh $<TARGET_FILE:fgp-validate> ${CMAKE_CURRENT_SOURCE_DIR}/fixtures)
  add_test(NAME fgp-validate-usage COMMAND sh -c "\"$1\" --bogus 2>/dev/null; test $? -eq 2"
           sh $<TARGET_FILE:fgp-validate>)
  add_test(NAME fgp-validate-json COMMAND sh -c "\"$1\" --json --data \"$2\" | grep -q '\"ok\":.*false'"
           sh $<TARGET_FILE:fgp-validate> ${CMAKE_CURRENT_SOURCE_DIR}/fixtures)
endif()
if(Python3_Interpreter_FOUND)
  add_test(NAME validate-fixture-schemas COMMAND ${Python3_EXECUTABLE}
           ${PROJECT_SOURCE_DIR}/tools/check-data-schemas.py ${PROJECT_SOURCE_DIR}/data
           "screen:${CMAKE_CURRENT_SOURCE_DIR}/fixtures/cli/valid/screens/*/*.json"
           "snapshot:${CMAKE_CURRENT_SOURCE_DIR}/fixtures/cli/valid/snapshots/*.json")
  set_tests_properties(validate-fixture-schemas PROPERTIES SKIP_RETURN_CODE 77)
endif()

# L13: every committed harness script parses (and declares the profile of its directory); the
# error fixtures do not.
if(TARGET fgps-check)
  add_test(NAME fgps-check-scripts COMMAND fgps-check ${PROJECT_SOURCE_DIR}/harness-scripts
           ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/scripts/valid-all.fgps)
  add_test(NAME fgps-check-errors COMMAND sh -c "\"$1\" \"$2\" >/dev/null; test $? -eq 1"
           sh $<TARGET_FILE:fgps-check> ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/scripts)
endif()

# C01: scene dumps (fgp_debug_dump_scene, written by the dump test case) against
# data/schema/scene.schema.json.
add_test(NAME scene-dumps COMMAND sh -c "rm -rf \"$1\" && mkdir -p \"$1\" && \"$2\" -tc=\"$3\""
         sh ${CMAKE_CURRENT_BINARY_DIR}/out/scenes $<TARGET_FILE:fgp-tests>
         "candidates: fgp_debug_dump_scene")
set_tests_properties(scene-dumps PROPERTIES FIXTURES_SETUP scene_dumps)
if(Python3_Interpreter_FOUND)
  add_test(NAME scene-schemas COMMAND ${Python3_EXECUTABLE}
           ${PROJECT_SOURCE_DIR}/tools/check-data-schemas.py ${PROJECT_SOURCE_DIR}/data
           "scene:${CMAKE_CURRENT_BINARY_DIR}/out/scenes/*.json")
  set_tests_properties(scene-schemas PROPERTIES SKIP_RETURN_CODE 77 FIXTURES_REQUIRED scene_dumps)
endif()

# P01: the offline choosing-things audit (tools/choose-audit) over the committed scene dumps
# (scenes/<profile>/*.json, live) and the synthetic ones (fixtures/scenes), default tunables.
# Gates: stepping 100%, pointing 100%, highlight = target, nothing drawn, no unprompted change.
if(TARGET choose-audit)
  add_test(NAME choose-audit COMMAND choose-audit ${PROJECT_SOURCE_DIR}/scenes
           ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/scenes)
  # T2.3: the same gates with empty containers / corpses demoted or left out of stepping;
  # pointing must still reach every candidate.
  foreach(mode demote skip)
    add_test(NAME choose-audit-empty-loot-${mode} COMMAND choose-audit --set
             cycle.empty_loot=${mode} ${PROJECT_SOURCE_DIR}/scenes
             ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/scenes)
  endforeach()
  # The reach gate: an empty chest straight behind a nearer rock is the D-pad's alone, so skip
  # must keep it in the stepping set (cycle.cc step_filter, sel::unpointable).
  foreach(mode off skip)
    add_test(NAME choose-audit-shadowed-empty-${mode} COMMAND choose-audit --set
             cycle.empty_loot=${mode} ${CMAKE_CURRENT_SOURCE_DIR}/fixtures/scenes-shadowed-empty)
  endforeach()
  if(Python3_Interpreter_FOUND)
    add_test(NAME committed-scene-schemas COMMAND ${Python3_EXECUTABLE}
             ${PROJECT_SOURCE_DIR}/tools/check-data-schemas.py ${PROJECT_SOURCE_DIR}/data
             "scene:${PROJECT_SOURCE_DIR}/scenes/*/*.json"
             "scene:${CMAKE_CURRENT_SOURCE_DIR}/fixtures/scenes/*.json"
             "scene:${CMAKE_CURRENT_SOURCE_DIR}/fixtures/scenes-shadowed-empty/*.json")
    set_tests_properties(committed-scene-schemas PROPERTIES SKIP_RETURN_CODE 77)
  endif()
endif()
