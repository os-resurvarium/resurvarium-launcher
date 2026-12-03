# The runtime's sources; a build of your own may add features to runtime_objects with target_sources().
set(RUNTIME_DIR ${CMAKE_CURRENT_LIST_DIR})
set(RUNTIME_SOURCES
    ${RUNTIME_DIR}/runtime.cpp
    ${RUNTIME_DIR}/feature.cpp
    ${RUNTIME_DIR}/self_test.cpp
    ${RUNTIME_DIR}/core/build.cpp
    ${RUNTIME_DIR}/core/deferred.cpp
    ${RUNTIME_DIR}/core/diagnostics.cpp
    ${RUNTIME_DIR}/core/imports.cpp
    ${RUNTIME_DIR}/core/log.cpp
    ${RUNTIME_DIR}/core/memory.cpp
    ${RUNTIME_DIR}/core/settings.cpp
    ${RUNTIME_DIR}/core/text.cpp
    ${RUNTIME_DIR}/vfs/mounts.cpp
    ${RUNTIME_DIR}/flash/bridge.cpp
    ${RUNTIME_DIR}/flash/hooks.cpp
    ${RUNTIME_DIR}/features/package_patches.cpp
    ${RUNTIME_DIR}/features/command_line.cpp
    ${RUNTIME_DIR}/features/cursor_fix.cpp
    ${RUNTIME_DIR}/features/cursor_clip.cpp
    ${RUNTIME_DIR}/features/loading_focus.cpp
    ${RUNTIME_DIR}/features/victory_banner.cpp
    ${RUNTIME_DIR}/features/mod_hud.cpp
    ${RUNTIME_DIR}/features/match_cost.cpp
    ${RUNTIME_DIR}/features/match_cost_table.cpp
    ${RUNTIME_DIR}/features/steam.cpp)
