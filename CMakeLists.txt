# The launcher, the in-game runtime and their tests.
cmake_minimum_required(VERSION 3.25)
project(Resurvarium LANGUAGES CXX RC)

if(NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "Resurvarium builds with MSVC for x64 only: the game is a 64-bit Windows program")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")  # players need no Visual C++ runtime installed
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})

set(WEBVIEW2_VERSION 1.0.2903.40)
set(WEBVIEW2_SHA256 ef128016dd1e51c59178c827ed5b8aa3322c57afa8675d930f8109505542ad74)
set(WEBVIEW2_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/webview2)
if(NOT EXISTS ${WEBVIEW2_DIR}/build/native/include/WebView2.h)
    message(STATUS "Fetching the WebView2 SDK ${WEBVIEW2_VERSION}")
    file(DOWNLOAD https://www.nuget.org/api/v2/package/Microsoft.Web.WebView2/${WEBVIEW2_VERSION}
         ${CMAKE_BINARY_DIR}/webview2.nupkg EXPECTED_HASH SHA256=${WEBVIEW2_SHA256} TLS_VERIFY ON)
    file(ARCHIVE_EXTRACT INPUT ${CMAKE_BINARY_DIR}/webview2.nupkg DESTINATION ${WEBVIEW2_DIR})
endif()

add_compile_definitions(UNICODE _UNICODE _CRT_SECURE_NO_WARNINGS WIN32_LEAN_AND_MEAN NOMINMAX)

# Left empty, the launcher takes its site and server from launcher.cfg and accepts no signed release.
set(LAUNCHER_SITE "" CACHE STRING "the website host: /launcher.json, the account, the page's links")
set(LAUNCHER_SERVER "" CACHE STRING "the game's login server, host:port")
set(LAUNCHER_COMMUNITY_URL "" CACHE STRING "https:// link of the page's community button; empty hides it")
set(LAUNCHER_DISCORD_APPLICATION "" CACHE STRING "the Discord application id for the player's status; empty: none")
set(LAUNCHER_RELEASE_KEYS "" CACHE STRING
    "the release keys' public halves, 128 hex digits each, separated by commas: the working key, then the offline backup")
foreach(setting LAUNCHER_SITE LAUNCHER_SERVER LAUNCHER_COMMUNITY_URL LAUNCHER_DISCORD_APPLICATION)
    if(NOT "${${setting}}" MATCHES "^[A-Za-z0-9.:/_-]*$")
        message(FATAL_ERROR "${setting}: letters, digits and . : / _ - only")
    endif()
endforeach()
string(TOLOWER "${LAUNCHER_RELEASE_KEYS}" LAUNCHER_RELEASE_KEYS)  # release.py sign looks for this text in the exe
string(REPLACE "," ";" RELEASE_KEY_LIST "${LAUNCHER_RELEASE_KEYS}")
foreach(release_key IN LISTS RELEASE_KEY_LIST)
    string(LENGTH "${release_key}" RELEASE_KEY_DIGITS)
    if(NOT release_key MATCHES "^[0-9a-f]+$" OR NOT RELEASE_KEY_DIGITS EQUAL 128 OR
       LAUNCHER_RELEASE_KEYS MATCHES "(^,|,,|,$)")
        message(FATAL_ERROR "LAUNCHER_RELEASE_KEYS: 128 hex digits per key, keys separated by commas, or empty")
    endif()
endforeach()
configure_file(src/app/endpoints.h.in ${CMAKE_BINARY_DIR}/generated/endpoints.h @ONLY)

option(RESURVARIUM_FUZZ "build only the fuzz targets" OFF)
if(RESURVARIUM_FUZZ)
    add_compile_options(/permissive- /W4 /WX /utf-8 /EHsc /Zi /fsanitize=address /fsanitize=fuzzer)
    add_link_options(/INCREMENTAL:NO /DEBUG)
    add_executable(file_list_fuzz tests/fuzz/file_list_fuzz.cpp src/app/file_list.cpp)
    add_executable(runtime_settings_fuzz tests/fuzz/runtime_settings_fuzz.cpp runtime/core/settings.cpp
                   runtime/core/text.cpp)
    add_executable(release_fuzz tests/fuzz/release_fuzz.cpp src/app/release.cpp src/app/net.cpp src/core.cpp)
    target_link_libraries(release_fuzz PRIVATE bcrypt crypt32 winhttp)
    target_include_directories(release_fuzz PRIVATE ${CMAKE_BINARY_DIR}/generated)
    add_executable(sections_fuzz tests/fuzz/sections_fuzz.cpp src/app/entries.cpp src/app/reach.cpp src/app/release.cpp
                   src/app/settings.cpp src/app/disk.cpp src/app/net.cpp src/core.cpp)
    target_link_libraries(sections_fuzz PRIVATE bcrypt crypt32 winhttp ws2_32 advapi32 ole32 shell32)
    target_include_directories(sections_fuzz PRIVATE ${CMAKE_BINARY_DIR}/generated)
    return()
endif()

add_compile_options(/permissive- /W4 /WX /sdl /utf-8 /EHsc /guard:cf)
add_link_options(/guard:cf /DYNAMICBASE /HIGHENTROPYVA /NXCOMPAT)
option(RESURVARIUM_ANALYZE "MSVC static analysis on every file" OFF)
if(RESURVARIUM_ANALYZE)
    add_compile_options(/analyze /analyze:external- /external:W0 /external:I${WEBVIEW2_DIR}/build/native/include)
endif()

add_library(resurvarium_core STATIC src/core.cpp)
target_link_libraries(resurvarium_core PUBLIC bcrypt)

# An object library, so each feature's registration line is linked (runtime/feature.h)
include(runtime/sources.cmake)
add_library(runtime_objects OBJECT ${RUNTIME_SOURCES})

# The forwarders go through lib first: as .def forwarders the linker refuses the plain C names of the C runtime.
set(PROXY_EXPORTS ${CMAKE_BINARY_DIR}/proxy_forwarders.exp)
add_custom_command(
    OUTPUT ${PROXY_EXPORTS}
    COMMAND ${CMAKE_AR} /NOLOGO /DEF:${CMAKE_CURRENT_SOURCE_DIR}/runtime/shells/proxy/forwarders.def /MACHINE:X64
            /NAME:vostok_scaleform.dll /OUT:${CMAKE_BINARY_DIR}/proxy_forwarders.lib
    DEPENDS runtime/shells/proxy/forwarders.def
    COMMENT "Proxy forwarders")
add_custom_target(proxy_forwarders DEPENDS ${PROXY_EXPORTS})
add_library(vostok_scaleform SHARED $<TARGET_OBJECTS:runtime_objects> runtime/shells/proxy/dll_main.cpp)
add_dependencies(vostok_scaleform proxy_forwarders)
target_link_libraries(vostok_scaleform PRIVATE user32 ${PROXY_EXPORTS})
set_target_properties(vostok_scaleform PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/proxy)

# shortcut: the starter and its injected DLL are for development and test tools only; they go once those use the proxy
add_executable(resurvarium src/launcher.cpp)
target_link_libraries(resurvarium PRIVATE resurvarium_core)
target_include_directories(resurvarium PRIVATE ${CMAKE_BINARY_DIR}/generated)
add_library(resurvarium_hook SHARED $<TARGET_OBJECTS:runtime_objects> runtime/shells/injector/dll_main.cpp)
target_link_libraries(resurvarium_hook PRIVATE user32)

# The launcher's logic without its window, for the tests too
set(LAUNCHER_LOGIC
    src/app/disk.cpp src/app/file_list.cpp src/app/files.cpp src/app/net.cpp src/app/owned.cpp src/app/prepare.cpp
    src/app/release.cpp src/app/runtime_files.cpp src/app/self_install.cpp src/app/settings.cpp src/app/staging.cpp
    src/app/uninstall.cpp src/app/update.cpp src/app/game.cpp src/app/patches.cpp src/app/entries.cpp
    src/app/reach.cpp src/app/network.cpp src/app/kept.cpp src/app/relocation.cpp src/app/phase.cpp
    src/app/steam_option.cpp)
add_library(launcher_logic STATIC ${LAUNCHER_LOGIC})
target_link_libraries(launcher_logic PUBLIC resurvarium_core winhttp crypt32 version shell32 ole32 advapi32 ws2_32)
target_include_directories(launcher_logic PUBLIC ${CMAKE_BINARY_DIR}/generated)

add_executable(ResurvariumLauncher WIN32
    src/app/main.cpp src/app/window.cpp src/app/ui_bridge.cpp src/app/app_state.cpp src/app/check.cpp
    src/app/jobs.cpp src/app/play.cpp src/app/account.cpp src/app/resources.cpp src/app/archive.cpp
    src/app/discord.cpp src/app/app.rc)
target_include_directories(ResurvariumLauncher PRIVATE ${WEBVIEW2_DIR}/build/native/include)
target_link_libraries(ResurvariumLauncher PRIVATE launcher_logic
    ${WEBVIEW2_DIR}/build/native/x64/WebView2LoaderStatic.lib
    user32 gdi32 ole32 oleaut32 shell32 shlwapi dwmapi advapi32 comctl32)
# /DEPENDENTLOADFLAG: a planted DLL beside a download never loads
target_link_options(ResurvariumLauncher PRIVATE /CETCOMPAT /RELEASE /MANIFEST:NO /DEPENDENTLOADFLAG:0x800)
add_dependencies(ResurvariumLauncher vostok_scaleform)

# Release signing (Authenticode): -DLAUNCHER_SIGN_THUMBPRINT=<sha1 of a code signing certificate in the user's store>.
# The proxy is signed right after its link, before app.rc embeds it: it links again on every build, so a signature
# added afterwards would be lost.
set(LAUNCHER_SIGN_THUMBPRINT "" CACHE STRING "code signing certificate thumbprint; empty: unsigned")
set(LAUNCHER_SIGN_TIMESTAMP "http://time.certum.pl" CACHE STRING "RFC 3161 timestamp server")
if(LAUNCHER_SIGN_THUMBPRINT)
    find_program(SIGNTOOL signtool REQUIRED)
    set(SIGN_COMMAND ${SIGNTOOL} sign /fd sha256 /tr ${LAUNCHER_SIGN_TIMESTAMP} /td sha256 /sha1 ${LAUNCHER_SIGN_THUMBPRINT})
    add_custom_command(TARGET vostok_scaleform POST_BUILD COMMAND ${SIGN_COMMAND} $<TARGET_FILE:vostok_scaleform>)
    add_custom_command(TARGET ResurvariumLauncher POST_BUILD COMMAND ${SIGN_COMMAND} $<TARGET_FILE:ResurvariumLauncher>)
endif()
# app.rc finds the proxy DLL of any build folder through a generated header
file(GENERATE OUTPUT ${CMAKE_BINARY_DIR}/generated/proxy_path.h
     CONTENT "// generated by CMakeLists.txt: the proxy DLL app.rc embeds\n#define PROXY_DLL_PATH \"${CMAKE_BINARY_DIR}/proxy/vostok_scaleform.dll\"\n")
# the resource compiler does not report the files it embeds
file(GLOB_RECURSE LAUNCHER_PAGE_FILES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/ui/app/* ${CMAKE_CURRENT_SOURCE_DIR}/ui/fonts/*)
set_source_files_properties(src/app/app.rc PROPERTIES OBJECT_DEPENDS
    "${CMAKE_BINARY_DIR}/proxy/vostok_scaleform.dll;${CMAKE_BINARY_DIR}/generated/proxy_path.h;${LAUNCHER_PAGE_FILES}")

# RESURVARIUM_GAME_COPY=<Survarium folder> adds the runtime's self-test in the real client (only read)
enable_testing()
add_executable(files_test tests/unit/files_test.cpp)
target_link_libraries(files_test PRIVATE launcher_logic)
add_test(NAME files COMMAND files_test)
add_executable(config_files_test tests/unit/config_files_test.cpp)
target_link_libraries(config_files_test PRIVATE launcher_logic)
add_test(NAME config_files COMMAND config_files_test)
add_executable(owned_test tests/unit/owned_test.cpp runtime/core/settings.cpp runtime/core/text.cpp)
target_link_libraries(owned_test PRIVATE launcher_logic)
add_test(NAME owned_folder COMMAND owned_test)
add_executable(steam_option_test tests/unit/steam_option_test.cpp)
target_link_libraries(steam_option_test PRIVATE launcher_logic)
add_test(NAME steam_option COMMAND steam_option_test)
add_executable(match_cost_test tests/unit/match_cost_test.cpp runtime/core/settings.cpp runtime/core/text.cpp
    runtime/features/match_cost_table.cpp)
target_link_libraries(match_cost_test PRIVATE launcher_logic)
add_test(NAME match_cost COMMAND match_cost_test)
add_executable(selftest_test tests/integration/selftest_test.cpp)
target_link_libraries(selftest_test PRIVATE launcher_logic)
add_dependencies(selftest_test vostok_scaleform resurvarium resurvarium_hook)
add_test(NAME runtime_selftest COMMAND selftest_test)
set_tests_properties(runtime_selftest PROPERTIES SKIP_RETURN_CODE 77)
add_executable(game_stub WIN32 tests/unit/game_stub.cpp)
add_executable(game_log_test tests/unit/game_log_test.cpp)
target_link_libraries(game_log_test PRIVATE launcher_logic)
add_test(NAME game_log COMMAND game_log_test $<TARGET_FILE:game_stub>)
add_executable(game_files_test tests/unit/game_files_test.cpp)
target_link_libraries(game_files_test PRIVATE launcher_logic)
add_test(NAME game_files_only COMMAND game_files_test)
add_library(dxgi_stub SHARED tests/unit/dxgi_stub.cpp)
add_executable(diagnostics_test tests/unit/diagnostics_test.cpp runtime/core/diagnostics.cpp runtime/core/text.cpp
               runtime/core/log.cpp)
add_test(NAME crash_diagnostics COMMAND diagnostics_test $<TARGET_FILE:dxgi_stub>)
add_executable(self_install_test tests/unit/self_install_test.cpp)
target_link_libraries(self_install_test PRIVATE launcher_logic)
add_dependencies(self_install_test ResurvariumLauncher)
add_test(NAME self_install COMMAND self_install_test)
add_executable(net_test tests/unit/net_test.cpp)
target_link_libraries(net_test PRIVATE launcher_logic)
add_test(NAME web_deadline COMMAND net_test)
add_executable(phase_test tests/unit/phase_test.cpp)
target_link_libraries(phase_test PRIVATE launcher_logic)
add_test(NAME play_rule COMMAND phase_test)
add_executable(relocation_test tests/unit/relocation_test.cpp)
target_link_libraries(relocation_test PRIVATE launcher_logic)
add_test(NAME game_folder_move COMMAND relocation_test)
add_executable(reach_test tests/unit/reach_test.cpp)
target_link_libraries(reach_test PRIVATE launcher_logic)
add_test(NAME connection_check COMMAND reach_test)
add_executable(reach_probe tests/unit/reach_probe.cpp)
target_link_libraries(reach_probe PRIVATE launcher_logic)
add_executable(log_test tests/unit/log_test.cpp runtime/core/log.cpp)
target_link_libraries(log_test PRIVATE resurvarium_core)
add_test(NAME runtime_log COMMAND log_test)
add_executable(settings_test tests/unit/settings_test.cpp runtime/core/settings.cpp runtime/core/text.cpp)
add_test(NAME runtime_settings COMMAND settings_test)
add_executable(feature_switch_test tests/unit/feature_switch_test.cpp runtime/feature.cpp runtime/core/settings.cpp
               runtime/core/text.cpp runtime/core/log.cpp runtime/core/deferred.cpp)
add_test(NAME runtime_feature_switch COMMAND feature_switch_test)
add_executable(cursor_clip_test tests/unit/cursor_clip_test.cpp)
add_test(NAME runtime_cursor_clip COMMAND cursor_clip_test)
add_executable(build_gate_test tests/unit/build_gate_test.cpp runtime/core/build.cpp)
add_test(NAME runtime_build_gate COMMAND build_gate_test)
# run by tests/replica/replica.py (build.bat --replica): the game-folder logic without a window
add_executable(replica_driver tests/replica/replica_driver.cpp)
target_link_libraries(replica_driver PRIVATE launcher_logic)
# run by tests/test_release_roundtrip.py
add_executable(release_check tests/unit/release_check.cpp)
target_link_libraries(release_check PRIVATE launcher_logic)
find_package(Python3 COMPONENTS Interpreter)
if(Python3_FOUND)
    add_test(NAME release COMMAND Python3::Interpreter -m unittest discover -s ${CMAKE_CURRENT_SOURCE_DIR}/tests -p "test_*.py")
    set_tests_properties(release PROPERTIES ENVIRONMENT "RESURVARIUM_BUILD=${CMAKE_BINARY_DIR}")
endif()
