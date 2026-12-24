# This Source Code Form is subject to the terms of the Mozilla Public
# License, v. 2.0. If a copy of the MPL was not distributed with this
# file, You can obtain one at https://mozilla.org/MPL/2.0/.

cmake_minimum_required(VERSION 3.16)
project(fallout_gamepad VERSION 0.1.0 LANGUAGES C CXX)

set(FGP_IS_TOP_LEVEL OFF)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  set(FGP_IS_TOP_LEVEL ON)
endif()

option(FGP_BUILD_SDL2  "Build the SDL2 backend and renderer (fallout_gamepad::sdl2)" OFF)
option(FGP_BUILD_TESTS "Build the doctest suite" ${FGP_IS_TOP_LEVEL})
option(FGP_BUILD_TOOLS "Build tools (fgp-validate, fgps-check)" ${FGP_IS_TOP_LEVEL})
option(FGP_EMBED_DATA  "Embed data/ defaults into the library" ON)
option(FGP_HARNESS     "Compile the agent harness (inert without FGP_SCRIPT)" ON)
option(FGP_WERROR      "Treat warnings as errors" OFF)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(embed)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

function(fgp_warnings target)
  if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(${target} PRIVATE -Wall -Wextra)
    if(FGP_WERROR)
      target_compile_options(${target} PRIVATE -Werror)
    endif()
  endif()
endfunction()

# ---- vendored cJSON (MIT) ----
add_library(fgp_cjson STATIC third_party/cjson/cJSON.c)
target_include_directories(fgp_cjson PUBLIC third_party/cjson)
add_library(fallout_gamepad::cjson ALIAS fgp_cjson)

# ---- sources: modules are picked up by glob, so later tasks add no CMake lines ----
file(GLOB_RECURSE FGP_CORE_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cc")
set(FGP_SDL2_SOURCES ${FGP_CORE_SOURCES})
list(FILTER FGP_SDL2_SOURCES INCLUDE REGEX "/src/device/sdl2/")
list(FILTER FGP_CORE_SOURCES EXCLUDE REGEX "/src/device/sdl2/")
if(NOT FGP_HARNESS)
  list(FILTER FGP_CORE_SOURCES EXCLUDE REGEX "/src/harness/")
endif()

# Every data/**/*.json except the schemas (plus the glyph atlas PNGs) is embedded and indexed by its path under data/
# (src/config/embedded.h). FGP_EMBED_DATA=OFF leaves the index empty.
set(FGP_EMBED_FILES "")
if(FGP_EMBED_DATA)
  file(GLOB_RECURSE FGP_EMBED_FILES CONFIGURE_DEPENDS RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}/data"
       "${CMAKE_CURRENT_SOURCE_DIR}/data/*.json")
  list(FILTER FGP_EMBED_FILES EXCLUDE REGEX "^schema/")
  # The glyph atlas images (data/glyphs/atlas@{1,2,3}x.png; atlas.json is picked up above).
  file(GLOB _fgp_atlas_png CONFIGURE_DEPENDS RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}/data"
       "${CMAKE_CURRENT_SOURCE_DIR}/data/glyphs/atlas@*x.png")
  list(APPEND FGP_EMBED_FILES ${_fgp_atlas_png})
  list(SORT FGP_EMBED_FILES)
endif()
fgp_embed_data(FGP_CORE_SOURCES BASE "${CMAKE_CURRENT_SOURCE_DIR}/data" FILES ${FGP_EMBED_FILES})

# The overlay's crisp text font (src/overlay/ttf.cc): vendored Go fonts (third_party/gofont,
# BSD-3-Clause), embedded always (they are code assets, not data/ defaults).
fgp_embed_files(FGP_CORE_SOURCES DIR "${CMAKE_CURRENT_BINARY_DIR}/embed_fonts" FILES
  "${CMAKE_CURRENT_SOURCE_DIR}/third_party/gofont/Go-Regular.ttf"
  "${CMAKE_CURRENT_SOURCE_DIR}/third_party/gofont/Go-Mono.ttf")

# ---- fallout_gamepad::core (static, no SDL; built without exceptions or RTTI) ----
add_library(fgp_core STATIC ${FGP_CORE_SOURCES})
add_library(fallout_gamepad::core ALIAS fgp_core)
target_include_directories(fgp_core
  PUBLIC  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src ${CMAKE_CURRENT_SOURCE_DIR}/third_party/stb)
target_link_libraries(fgp_core PRIVATE fgp_cjson)
target_compile_features(fgp_core PUBLIC cxx_std_17)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(fgp_core PRIVATE -fno-exceptions -fno-rtti)
endif()
target_compile_definitions(fgp_core PRIVATE
  $<$<BOOL:${FGP_HARNESS}>:FGP_HARNESS=1>)
fgp_warnings(fgp_core)

# ---- fallout_gamepad::sdl2 (optional) ----
if(FGP_BUILD_SDL2)
  add_library(fgp_sdl2 STATIC ${FGP_SDL2_SOURCES})
  add_library(fallout_gamepad::sdl2 ALIAS fgp_sdl2)
  target_link_libraries(fgp_sdl2 PUBLIC fgp_core)
  target_include_directories(fgp_sdl2 PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
  if(DEFINED SDL2_INCLUDE_DIRS AND DEFINED SDL2_LIBRARIES)
    # Parent project (fallout2-ce third_party/sdl2) already provides SDL2.
    target_include_directories(fgp_sdl2 PUBLIC ${SDL2_INCLUDE_DIRS})
    target_link_libraries(fgp_sdl2 PUBLIC ${SDL2_LIBRARIES})
  else()
    find_package(SDL2 REQUIRED)
    if(TARGET SDL2::SDL2)
      target_link_libraries(fgp_sdl2 PUBLIC SDL2::SDL2)
    else()
      target_include_directories(fgp_sdl2 PUBLIC ${SDL2_INCLUDE_DIRS})
      target_link_libraries(fgp_sdl2 PUBLIC ${SDL2_LIBRARIES})
    endif()
  endif()
  target_compile_options(fgp_sdl2 PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-fno-exceptions>)
  fgp_warnings(fgp_sdl2)
endif()

# ---- bundled SDL_GameControllerDB (third_party/sdl_gamecontrollerdb, zlib licence) ----
# The SDL2 backend reads it from the executable's dir as gamecontrollerdb.bundled.txt
# (kBundledFile in src/device/sdl2/backend.h) and uses it only for joysticks nothing else maps.
set(FGP_GAMECONTROLLERDB "${CMAKE_CURRENT_SOURCE_DIR}/third_party/sdl_gamecontrollerdb/gamecontrollerdb.txt"
    CACHE INTERNAL "Bundled SDL_GameControllerDB file")
set(FGP_GAMECONTROLLERDB_LICENSE "${CMAKE_CURRENT_SOURCE_DIR}/third_party/sdl_gamecontrollerdb/LICENSE"
    CACHE INTERNAL "Licence of the bundled SDL_GameControllerDB")
# For the host's build: copy the DB next to `target`'s executable after every build.
function(fgp_bundle_gamecontrollerdb target)
  add_custom_command(TARGET ${target} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${FGP_GAMECONTROLLERDB}"
            "$<TARGET_FILE_DIR:${target}>/gamecontrollerdb.bundled.txt"
    COMMENT "fallout-gamepad: gamecontrollerdb.bundled.txt next to ${target}"
    VERBATIM)
endfunction()

# ---- tools ----
if(FGP_BUILD_TOOLS)
  add_executable(fgp-validate tools/fgp-validate.cc)
  target_link_libraries(fgp-validate PRIVATE fallout_gamepad::core)
  target_include_directories(fgp-validate PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
  fgp_warnings(fgp-validate)
  add_executable(choose-audit tools/choose-audit.cc)
  target_link_libraries(choose-audit PRIVATE fallout_gamepad::core fallout_gamepad::cjson)
  target_include_directories(choose-audit PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
  fgp_warnings(choose-audit)

  if(FGP_HARNESS)
    add_executable(fgps-check tools/fgps-check.cc)
    target_link_libraries(fgps-check PRIVATE fallout_gamepad::core)
    target_include_directories(fgps-check PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    fgp_warnings(fgps-check)
  endif()
endif()

# ---- tests ----
if(FGP_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()
