cmake_minimum_required(VERSION 3.20)
project(SomariRecomp C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)

# nesrecomp/ and recomp-ui/ are submodules pinned to the commits this port was
# built and validated with (see .gitmodules and setup.bat).
set(NESRECOMP_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/nesrecomp" CACHE PATH "NESRecomp engine checkout")
set(NESRECOMP_GAME_VERSION "1.0.0" CACHE STRING "Game release version")

# ---------------------------------------------------------------------------
# ROM variant selection
#
# Somari's engine was re-skinned by Hummer Team several times. The variant only
# decides which owner-provided image the native code is generated from, the
# name the window shows and the saves directory; all game integration code is
# shared. Build one directory per variant.
# ---------------------------------------------------------------------------
set(SOMARI_VARIANT "Somari" CACHE STRING "Somari | Sonic1 | SuperSonic5 | Sonic3DBlast6 | Hummer")
set_property(CACHE SOMARI_VARIANT PROPERTY STRINGS Somari Sonic1 SuperSonic5 Sonic3DBlast6 Hummer)

set(_somari_ids Somari Sonic1 SuperSonic5 Sonic3DBlast6 Hummer)
set(_somari_titles
    "Somari"
    "Sonic The Hedgehog"
    "Super Sonic 5"
    "Sonic 3D Blast 6"
    "The Hummer")
list(FIND _somari_ids "${SOMARI_VARIANT}" _somari_variant_at)
if(_somari_variant_at LESS 0)
    message(FATAL_ERROR "Unknown SOMARI_VARIANT '${SOMARI_VARIANT}'; choose ${_somari_ids}")
endif()
list(GET _somari_titles ${_somari_variant_at} SOMARI_VARIANT_TITLE)

set(NESRECOMP_ROM "" CACHE FILEPATH "Owner-provided cartridge image (default: the variant's file in ROMs/)")
if(NOT NESRECOMP_ROM)
    file(GLOB _somari_rom_candidates
        "${CMAKE_CURRENT_SOURCE_DIR}/ROMs/*${SOMARI_VARIANT_TITLE}*.nes"
        "${CMAKE_CURRENT_SOURCE_DIR}/ROMs/*${SOMARI_VARIANT}*.nes"
        "${CMAKE_CURRENT_SOURCE_DIR}/*${SOMARI_VARIANT_TITLE}*.nes")
    list(LENGTH _somari_rom_candidates _somari_rom_count)
    if(_somari_rom_count GREATER 0)
        list(GET _somari_rom_candidates 0 NESRECOMP_ROM)
        set(NESRECOMP_ROM "${NESRECOMP_ROM}" CACHE FILEPATH "Owner-provided cartridge image" FORCE)
    endif()
endif()
if(NOT NESRECOMP_ROM OR NOT EXISTS "${NESRECOMP_ROM}")
    message(FATAL_ERROR
        "No ROM for variant '${SOMARI_VARIANT}'.\n"
        "Place the image in ROMs/ or pass -DNESRECOMP_ROM=\"C:/path/game.nes\".")
endif()
message(STATUS "Somari port: variant ${SOMARI_VARIANT} (${SOMARI_VARIANT_TITLE}), ROM ${NESRECOMP_ROM}")

find_package(Python3 3.11 REQUIRED COMPONENTS Interpreter)
find_package(ZLIB REQUIRED)

# Hummer's re-skins were sold on 卡聖 MMC3-clone boards whose dumps name the
# clone (mapper 121 or 187) instead of the MMC3 the payload programs. Build
# from a re-headered copy in the build tree; the owner's image is never
# modified.
set(SOMARI_BUILD_ROM "${NESRECOMP_ROM}")
file(READ "${NESRECOMP_ROM}" _somari_rom_header LIMIT 16 HEX)
string(SUBSTRING "${_somari_rom_header}" 12 2 _somari_flags6)
string(SUBSTRING "${_somari_rom_header}" 14 2 _somari_flags7)
# mapper = (flags7 & 0xF0) | (flags6 >> 4)
string(SUBSTRING "${_somari_flags7}" 0 1 _somari_high)
string(SUBSTRING "${_somari_flags6}" 0 1 _somari_low)
if(NOT "${_somari_high}${_somari_low}" STREQUAL "04")
    set(SOMARI_BUILD_ROM "${CMAKE_BINARY_DIR}/roms/${SOMARI_VARIANT}.nes")
    execute_process(
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/prepare_rom.py"
                "${NESRECOMP_ROM}" "${SOMARI_BUILD_ROM}"
        RESULT_VARIABLE _somari_prepare_result)
    if(NOT _somari_prepare_result EQUAL 0)
        message(FATAL_ERROR "Could not prepare a buildable image from ${NESRECOMP_ROM}")
    endif()
    message(STATUS "Somari port: building from a re-headered MMC3 copy (${SOMARI_BUILD_ROM})")
endif()

include("${NESRECOMP_ROOT}/runner/cyc/project.cmake")

set(SOMARI_SOURCES
    src/somari_host.c
    src/somari_pause.c
    src/somari_play.c
    src/somari_wide.c
)

# The title-screen menu is an ImGui overlay, so it only exists for a windowed
# build: a headless host has neither SDL nor recomp-ui to draw it with.
if(NOT NESRECOMP_HEADLESS)
    list(APPEND SOMARI_SOURCES src/somari_pause_imgui.cpp)
endif()



# Native code is generated per image: a reskin's changed banks compile from
# its own bytes. seeds/<variant>_seeds.txt holds the instruction starts a
# scripted route observed running on the interpreter (see tools/collect_seeds).
set(SOMARI_SEEDS "${CMAKE_CURRENT_SOURCE_DIR}/seeds/${SOMARI_VARIANT}_seeds.txt")
if(EXISTS "${SOMARI_SEEDS}")
    set(_somari_seed_args SEED_FILE "${SOMARI_SEEDS}")
else()
    set(_somari_seed_args "")
endif()

nesrecomp_add_cycle_game(SomariRecomp
    ROM "${SOMARI_BUILD_ROM}"
    GAME_CONFIG "${CMAKE_CURRENT_SOURCE_DIR}/game.toml"
    ${_somari_seed_args}
    HOST_EXTRAS ${SOMARI_SOURCES}
    PLAYERS 1
    REGION NTSC)

target_include_directories(SomariRecomp PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_definitions(SomariRecomp PRIVATE
    SOMARI_VARIANT_NAME="${SOMARI_VARIANT}"
    SOMARI_VARIANT_TITLE="${SOMARI_VARIANT_TITLE}")

if(WIN32)
    target_link_libraries(SomariRecomp PRIVATE ws2_32 dbghelp)
endif()

if(MSVC)
    target_compile_options(SomariRecomp PRIVATE /W3 /utf-8 /wd4102)
endif()

# Reference build for diagnosing a variant: TriCNES's machine with the same
# host and the same --hash-out/--trace-out files, but no generated code.
option(SOMARI_BUILD_ORACLE "Build the TriCNES reference executable (diagnostics)" OFF)
if(SOMARI_BUILD_ORACLE)
    set(NESRECOMP_CYC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/nesrecomp/runner/cyc")
    nesrecomp_cyc_add_oracle(SomariOracle)
    target_compile_definitions(SomariOracle PRIVATE SOMARI_VARIANT_NAME="${SOMARI_VARIANT}")
endif()
