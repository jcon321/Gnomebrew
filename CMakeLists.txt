cmake_minimum_required(VERSION 3.16)
project(my-client CXX C)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "" FORCE)
endif()

if(MSVC)
    set(MYCLIENT_WARNINGS /W4 /permissive- /utf-8)
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
else()
    set(MYCLIENT_WARNINGS -Wall -Wextra)
endif()
if(WIN32)
    add_compile_definitions(UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
endif()

# Vendored rdplib: the recovered EQ RDP transport (MIT), copied from EQMacEmu's server/submodules/rdplib.
set(RDPLIB_BUILD_SHARED OFF CACHE BOOL "" FORCE)
add_subdirectory(third_party/rdplib)

# Vendored FreeType (FTL): the text renderer's TrueType fonts, hinted and antialiased. Only the
# TrueType driver, SFNT and the smooth renderer (third_party/freetype/README.my-client).
add_library(freetype STATIC
    third_party/freetype/src/base/ftsystem.c
    third_party/freetype/src/base/ftinit.c
    third_party/freetype/src/base/ftdebug.c
    third_party/freetype/src/base/ftbase.c
    third_party/freetype/src/truetype/truetype.c
    third_party/freetype/src/sfnt/sfnt.c
    third_party/freetype/src/smooth/smooth.c
)
target_include_directories(freetype SYSTEM PUBLIC third_party/freetype/include)
target_include_directories(freetype SYSTEM PUBLIC third_party/freetype/config)
target_compile_definitions(freetype PRIVATE FT2_BUILD_LIBRARY)
target_compile_definitions(freetype PUBLIC
    "FT_CONFIG_OPTIONS_H=<my_ftoption.h>" "FT_CONFIG_MODULES_H=<my_ftmodule.h>")
set_target_properties(freetype PROPERTIES C_STANDARD 99)
if(MSVC)
    target_compile_options(freetype PRIVATE /w)
else()
    target_compile_options(freetype PRIVATE -w)
endif()

# core: networking, crypto and asset formats. Portable (Linux and Windows).
add_library(eqcore STATIC
    core/rdp_session.cpp
    core/login_client.cpp
    core/login_guard.cpp
    core/world_client.cpp
    core/zone_names.cpp
    core/spawn_names.cpp
    core/zone_session.cpp
    core/chat_session.cpp
    core/packet_log.cpp
    core/ini_file.cpp
    core/des.cpp
    core/inflate.cpp
    core/pfs.cpp
    core/bitmap.cpp
    core/eqtext.cpp
    core/eqstr.cpp
    core/tga.cpp
    core/xml.cpp
    core/dds.cpp
    core/block_compress.cpp
    core/wld.cpp
    core/creation_rules.cpp
    core/inventory.cpp
    core/spell_file.cpp
    core/alt_adv.cpp
)
target_include_directories(eqcore PUBLIC core)
target_link_libraries(eqcore PUBLIC rdplib)
if(WIN32)
    # rdplib only adds these for MSVC; MinGW (the Linux cross-check build) needs them too.
    target_link_libraries(eqcore PUBLIC ws2_32 winmm)
endif()
target_compile_options(eqcore PRIVATE ${MYCLIENT_WARNINGS})

find_package(Threads REQUIRED)

# audio: the sound and music (the mix, WAV, MP3, XMI, the client's sound manager). Portable.
add_library(eqaudio STATIC
    audio/wav.cpp
    audio/xmi.cpp
    audio/synth.cpp
    audio/mixer.cpp
    audio/reverb.cpp
    audio/eq_sound.cpp
    audio/actor_sound_table.cpp
)
target_include_directories(eqaudio PUBLIC audio)
target_link_libraries(eqaudio PUBLIC eqcore Threads::Threads)
target_compile_options(eqaudio PRIVATE ${MYCLIENT_WARNINGS})

# eqrules: the front end's rules that need only core (no windows, no drawing), for the front end,
# the console client (skills: --move auto's dual wield) and the bots.
add_library(eqrules STATIC
    frontend/buffs.cpp
    frontend/chat_text.cpp
    frontend/pvp_rules.cpp
    frontend/raid_state.cpp
    frontend/skills.cpp
    frontend/strikes.cpp
)
target_include_directories(eqrules PUBLIC frontend)
target_link_libraries(eqrules PUBLIC eqcore)
target_compile_options(eqrules PRIVATE ${MYCLIENT_WARNINGS})

# eqclient: console client, used for testing against a server.
add_executable(eqclient console/main.cpp)
target_link_libraries(eqclient PRIVATE eqrules)
target_compile_options(eqclient PRIVATE ${MYCLIENT_WARNINGS})

# render: the 3D view (zone and model loading, software rasterizer). Portable.
add_library(eqrender STATIC
    render/renderer.cpp
    render/rasterizer.cpp
    render/textures.cpp
    render/animations.cpp
    render/point_lights.cpp
    render/skeleton.cpp
    render/zone_scene.cpp
    render/zone_regions.cpp
    render/occlusion.cpp
    render/character_model.cpp
    render/actor_tags.cpp
    render/grass.cpp
    render/sky.cpp
    render/particles.cpp
    render/spell_particles.cpp
)
target_include_directories(eqrender PUBLIC render)
target_link_libraries(eqrender PUBLIC eqcore Threads::Threads)
target_compile_options(eqrender PRIVATE ${MYCLIENT_WARNINGS})

# frontend/default_ui.ini, built in: the window layout new characters start with. A line a literal, since MSVC
# takes no long ones.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/frontend/default_ui.ini)
file(READ ${CMAKE_CURRENT_SOURCE_DIR}/frontend/default_ui.ini DEFAULT_UI_TEXT)
string(REPLACE "\r" "" DEFAULT_UI_TEXT "${DEFAULT_UI_TEXT}")
string(REPLACE "\\" "\\\\" DEFAULT_UI_TEXT "${DEFAULT_UI_TEXT}")
string(REPLACE "\"" "\\\"" DEFAULT_UI_TEXT "${DEFAULT_UI_TEXT}")
string(REPLACE "\n" "\\n\"\n\t\t\"" DEFAULT_UI_TEXT "${DEFAULT_UI_TEXT}")
set(DEFAULT_UI_TEXT "\"${DEFAULT_UI_TEXT}\"")
configure_file(frontend/default_ui.cpp.in ${CMAKE_CURRENT_BINARY_DIR}/default_ui.cpp @ONLY)

# frontend: the login/server-select screens. The logic and drawing are portable (text too:
# FreeType); only the window and input glue (win32_main.cpp) are Windows-specific.
add_library(eqfrontend STATIC
    frontend/canvas.cpp
    frontend/retained_ui.cpp
    frontend/art.cpp
    frontend/widgets.cpp
    frontend/frontend.cpp
    frontend/sidl.cpp
    frontend/charselect_view.cpp
    frontend/day_light.cpp
    frontend/charselect_anim_window.cpp
    frontend/charcreate.cpp
    frontend/zone_view.cpp
    frontend/player_movement.cpp
    frontend/spawn_actor.cpp
    frontend/zone_doors.cpp
    frontend/actor_sound.cpp
    frontend/weather.cpp
    frontend/debug_menu.cpp
    frontend/window_manager.cpp
    frontend/chat_manager.cpp
    frontend/chat_menus.cpp
    frontend/chat_window.cpp
    frontend/item_tags.cpp
    frontend/chat_commands.cpp
    frontend/character_switch.cpp
    frontend/bot_groups.cpp
    frontend/bots_window.cpp
    frontend/sidl_xml.cpp
    frontend/quest_data.cpp
    frontend/quest_journal.cpp
    frontend/selector_extras.cpp
    frontend/new_bot.cpp
    frontend/chat_server.cpp
    frontend/game_values.cpp
    frontend/game_windows.cpp
    frontend/containers.cpp
    frontend/edit_box.cpp
    frontend/text_entry.cpp
    frontend/babel.cpp
    frontend/bank_window.cpp
    frontend/merchant_window.cpp
    frontend/train_window.cpp
    frontend/loot_window.cpp
    frontend/trade_window.cpp
    frontend/group.cpp
    frontend/mounts.cpp
    frontend/raid.cpp
    frontend/raid_window.cpp
    frontend/pet_window.cpp
    frontend/aa_window.cpp
    frontend/guild.cpp
    frontend/ranged_attack.cpp
    frontend/melee_attack.cpp
    frontend/auto_abilities.cpp
    ${CMAKE_CURRENT_BINARY_DIR}/default_ui.cpp
    frontend/death.cpp
    frontend/friends.cpp
    frontend/inspect_window.cpp
    frontend/player_notes.cpp
    frontend/bug_report.cpp
    frontend/screenshot.cpp
    frontend/face_pick.cpp
    frontend/net_status.cpp
    frontend/alarm_window.cpp
    frontend/help_window.cpp
    frontend/stml.cpp
    frontend/stml_window.cpp
    frontend/window_children.cpp
    frontend/loadskin_window.cpp
    frontend/video_modes_window.cpp
    frontend/gems_game.cpp
    frontend/time_left.cpp
    frontend/tracking.cpp
    frontend/disciplines.cpp
    frontend/gm_commands.cpp
    frontend/duel.cpp
    frontend/bazaar_window.cpp
    frontend/bazaar_search.cpp
    frontend/ground_items.cpp
    frontend/spell_book.cpp
    frontend/spell_cast.cpp
    frontend/spell_focus.cpp
    frontend/color_picker.cpp
    frontend/book_window.cpp
    frontend/compass.cpp
    frontend/loading_screen.cpp
    frontend/spell_casting.cpp
    frontend/combat.cpp
    frontend/abilities.cpp
    frontend/filters.cpp
    frontend/spell_effects.cpp
    frontend/missiles.cpp
    frontend/item_display.cpp
    frontend/item_info.cpp
    frontend/spell_texts.cpp
    frontend/name_sprites.cpp
    frontend/settings_file.cpp
    frontend/key_map.cpp
    frontend/options_window.cpp
    frontend/font_text.cpp
    frontend/setup_panel.cpp
    frontend/options_screen.cpp
    frontend/notice_panel.cpp
    frontend/panel_style.cpp
)
target_include_directories(eqfrontend PUBLIC frontend)
target_link_libraries(eqfrontend PUBLIC eqcore eqrules eqrender eqaudio freetype)
target_compile_options(eqfrontend PRIVATE ${MYCLIENT_WARNINGS})

# Detour, for the bots' routes over the zones' .nav files (third_party/detour/README.my-client).
add_library(detour STATIC
    third_party/detour/Source/DetourAlloc.cpp
    third_party/detour/Source/DetourAssert.cpp
    third_party/detour/Source/DetourCommon.cpp
    third_party/detour/Source/DetourNavMesh.cpp
    third_party/detour/Source/DetourNavMeshQuery.cpp
    third_party/detour/Source/DetourNode.cpp
)
target_include_directories(detour SYSTEM PUBLIC third_party/detour/Include)

# bots: headless characters that play beside you (HeadlessClientBots.md). gnomebrew-bots runs them
# from a console, for testing against a local server.
add_library(eqbots STATIC
    bots/bot.cpp
    bots/bot_connection.cpp
    bots/bot_runner.cpp
    bots/brain.cpp
    bots/buffing.cpp
    bots/curing.cpp
    bots/healing.cpp
    bots/party.cpp
    bots/spell_use.cpp
    bots/trail.cpp
    bots/walk.cpp
    bots/flank.cpp
    bots/zone_routes.cpp
    bots/zone_walls.cpp
)
target_include_directories(eqbots PUBLIC bots)
target_link_libraries(eqbots PUBLIC eqcore eqrules Threads::Threads PRIVATE detour)
target_compile_options(eqbots PRIVATE ${MYCLIENT_WARNINGS})
add_executable(gnomebrew-bots bots/main.cpp bots/load_meter.cpp)
target_link_libraries(gnomebrew-bots PRIVATE eqbots)
target_compile_options(gnomebrew-bots PRIVATE ${MYCLIENT_WARNINGS})
if(MINGW)
    target_link_options(gnomebrew-bots PRIVATE -static)
endif()

# Single player (singleplayer/): the launcher for the local server behind the start screen's
# SINGLE PLAYER button. Off: the button is off.
option(GNOMEBREW_SINGLE_PLAYER "Build the single player launcher" ON)
if(GNOMEBREW_SINGLE_PLAYER)
    add_subdirectory(singleplayer)
endif()

# parser_tests: the file and data parsers (tests/parser_tests.cpp); ctest runs it where it can.
# MYCLIENT_EQDIR in the environment adds checks against a real EQ install.
enable_testing()
add_executable(parser_tests tests/parser_tests.cpp)
target_link_libraries(parser_tests PRIVATE eqfrontend eqbots)
if(GNOMEBREW_SINGLE_PLAYER)
    target_link_libraries(parser_tests PRIVATE gnomebrew_singleplayer)
endif()
target_compile_options(parser_tests PRIVATE ${MYCLIENT_WARNINGS})
if(MINGW)
    target_link_options(parser_tests PRIVATE -static)
endif()
if(NOT CMAKE_CROSSCOMPILING)
    add_test(NAME parser_tests COMMAND parser_tests)
endif()

if(WIN32)
    # Direct3D 11 draws the 3D views and presents; d3dcompiler_47.dll is loaded at runtime.
    add_executable(eqclient_gui WIN32 frontend/win32_main.cpp frontend/win32_strings.cpp frontend/win32_crash.cpp frontend/win32_d3d11.cpp
        frontend/win32_audio.cpp)
    target_link_libraries(eqclient_gui PRIVATE eqfrontend eqbots gdi32 user32 shell32 ole32 uuid winmm d3d11 dxgi)
    if(GNOMEBREW_SINGLE_PLAYER)
        target_link_libraries(eqclient_gui PRIVATE gnomebrew_singleplayer)
    endif()
    target_compile_options(eqclient_gui PRIVATE ${MYCLIENT_WARNINGS})
    set_target_properties(eqclient_gui PROPERTIES OUTPUT_NAME Gnomebrew) # Gnomebrew.exe
    if(MINGW)
        # Self-contained exe: no libstdc++/libgcc/libwinpthread DLLs to ship.
        target_link_options(eqclient_gui PRIVATE -static -municode) # -municode: wWinMain entry point
        target_link_options(eqclient PRIVATE -static)
    endif()
else()
    # Linux-only developer tool: drives the front end headlessly and writes PNG snapshots.
    add_executable(frontend_preview tools/frontend_preview.cpp)
    target_link_libraries(frontend_preview PRIVATE eqfrontend eqbots)
    if(GNOMEBREW_SINGLE_PLAYER)
        target_link_libraries(frontend_preview PRIVATE gnomebrew_singleplayer) # --singleplayer
    endif()
    target_compile_options(frontend_preview PRIVATE ${MYCLIENT_WARNINGS})

    # Linux-only developer tool: plays the client's sound headlessly and writes a WAV.
    add_executable(sound_preview tools/sound_preview.cpp)
    target_link_libraries(sound_preview PRIVATE eqfrontend) # eqaudio, and the weather
    target_compile_options(sound_preview PRIVATE ${MYCLIENT_WARNINGS})

    # Linux-only developer tool: renders the 3D view to PNG.
    add_executable(scene_preview tools/scene_preview.cpp)
    target_link_libraries(scene_preview PRIVATE eqfrontend)
    target_compile_options(scene_preview PRIVATE ${MYCLIENT_WARNINGS})
endif()
