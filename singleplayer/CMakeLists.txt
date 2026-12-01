# Gnomebrew's single player launcher (see README.md here). Self-contained: the front end only sees
# frontend/single_player_hooks.h, and the host (frontend/win32_main.cpp) wires the two together under
# GNOMEBREW_SINGLE_PLAYER. Removing this folder and its add_subdirectory leaves the button off.

# singleplayer.ini, built in.
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/singleplayer.ini)
file(READ ${CMAKE_CURRENT_SOURCE_DIR}/singleplayer.ini SP_PINS_TEXT)
configure_file(pins.cpp.in ${CMAKE_CURRENT_BINARY_DIR}/pins.cpp @ONLY)

add_library(gnomebrew_singleplayer STATIC
    launcher.cpp
    json.cpp
    sha256.cpp
    zip_reader.cpp
    frontend_hooks.cpp
    ${CMAKE_CURRENT_BINARY_DIR}/pins.cpp
)
if(WIN32)
    target_sources(gnomebrew_singleplayer PRIVATE platform_win32.cpp)
    target_link_libraries(gnomebrew_singleplayer PUBLIC winhttp bcrypt ws2_32)
else()
    target_sources(gnomebrew_singleplayer PRIVATE platform_posix.cpp)
endif()
target_include_directories(gnomebrew_singleplayer PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
# eqcore: Inflate for the zip. frontend/: single_player_hooks.h (a header only; no eqfrontend link).
target_link_libraries(gnomebrew_singleplayer PUBLIC eqcore Threads::Threads)
target_include_directories(gnomebrew_singleplayer PUBLIC ${CMAKE_SOURCE_DIR}/frontend)
target_compile_options(gnomebrew_singleplayer PRIVATE ${MYCLIENT_WARNINGS})
target_compile_definitions(gnomebrew_singleplayer PUBLIC GNOMEBREW_SINGLE_PLAYER)

if(NOT WIN32)
    # Linux-only developer tool: the launcher against a bundle made from the native server build
    # (the server repo's singleplayer/linux-test-bundle.sh).
    add_executable(sp_check sp_check.cpp)
    target_link_libraries(sp_check PRIVATE gnomebrew_singleplayer)
    target_compile_options(sp_check PRIVATE ${MYCLIENT_WARNINGS})
endif()
