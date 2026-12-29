# Core game sources shared by the game executable and the offscreen preview tool
# ---------------------------------------------------------------------------
# The Canvas 2D shim, and its phase-1 acceptance tests.
#
# UI modules ported from the JS reference draw through src/ui/c2d.h and never
# call raylib directly -- see docs/CANVAS2D_PORT_SPEC.md. The shim is C; the
# header carries extern "C" guards so the C++ game can call it.
# ---------------------------------------------------------------------------
add_library(colony_c2d STATIC ui/c2d.c ui/holo3d.c ui/toolrack.c ui/drill_sim.c ui/dash_knowledge.c ui/dash_chrome.c ui/survey_dash.c ui/dash_overlay.c ui/dash_stage.c ui/dash_column.c ui/exc_dash.c ui/exc_column.c)
target_include_directories(colony_c2d PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/ui")
target_link_libraries(colony_c2d PUBLIC raylib)
set_target_properties(colony_c2d PROPERTIES C_STANDARD 99 C_STANDARD_REQUIRED ON)

set(COLONY_CORE_SOURCES
    Colony/colony.cpp
    Engine/Engine.cpp
    Engine/inputmanager.cpp
    Engine/viewmanager.cpp
    Engine/gamemanager.cpp
    Engine/rendermanager.cpp
    Planet/planet.cpp
    Sect/sect.cpp
    Unit/unit.cpp
    Unit/unit_ui.cpp
    ResourceManager/resource_manager.cpp
    TimeManager/time_manager.cpp
    GameTypes/game_types_loader.cpp
    Prospecting/prospecting_types.cpp
    Prospecting/sample_tray.cpp
    Prospecting/prospecting_grid.cpp
    Prospecting/sweep_engine.cpp
    Prospecting/sampling_engine.cpp
    Prospecting/lab_engine.cpp
    Prospecting/survey_progress_engine.cpp
    Prospecting/prospecting_system.cpp
    Prospecting/rock_texture.cpp
    Survey/survey_ground.cpp
    Survey/survey_block.cpp
    Survey/survey_console.cpp
    Survey/survey_layout.cpp
    Survey/survey_chrome.cpp
    Survey/survey_rig.cpp
    Survey/survey_sprites.cpp
    Survey/survey_rack.cpp
    TerrainGen/terrain_synthesis.cpp
    Excavation/site_view.cpp
    Excavation/estimate_engine.cpp
    Excavation/dig_engine.cpp
    Excavation/auto_pilot.cpp
    Excavation/excavation_system.cpp
    Excavation/pit_plan.cpp
    transport_types.cpp
    web_mouse.cpp
    display_scale.cpp
)

set(COLONY_INCLUDE_DIRS
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/Colony"
    "${CMAKE_CURRENT_SOURCE_DIR}/Engine"
    "${CMAKE_CURRENT_SOURCE_DIR}/Planet"
    "${CMAKE_CURRENT_SOURCE_DIR}/Sect"
    "${CMAKE_CURRENT_SOURCE_DIR}/Unit"
    "${CMAKE_CURRENT_SOURCE_DIR}/ResourceManager"
    "${CMAKE_CURRENT_SOURCE_DIR}/TimeManager"
    "${CMAKE_CURRENT_SOURCE_DIR}/GameTypes"
    "${CMAKE_CURRENT_SOURCE_DIR}/UnlockRegistry"
    "${CMAKE_CURRENT_SOURCE_DIR}/Prospecting"
    "${CMAKE_CURRENT_SOURCE_DIR}/Survey"
    "${CMAKE_CURRENT_SOURCE_DIR}/ui"
    "${CMAKE_CURRENT_SOURCE_DIR}/TerrainGen"
    "${CMAKE_CURRENT_SOURCE_DIR}/Excavation"
)

add_executable(colony_game)

# Add all source files
target_sources(colony_game PRIVATE
    main.cpp
    ${COLONY_CORE_SOURCES}
)

# Set C++ standard
set_target_properties(colony_game PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)

# Include directories
target_include_directories(colony_game PRIVATE ${COLONY_INCLUDE_DIRS})

# Link libraries
target_link_libraries(colony_game raylib tomlplusplus::tomlplusplus colony_c2d)

# Platform specific configurations
if(NOT WIN32 AND NOT "${PLATFORM}" STREQUAL "Web")
    target_link_libraries(colony_game m)
endif()

# Build stamp: the short SHA the binary was configured from, drawn in the
# playtest corner. "Did my change deploy?" was costing a round trip every
# time -- a browser can serve a stale wasm while every CI step is green,
# and nothing on screen said which build you were looking at. Configure
# time, not build time: CI configures fresh every run, which is the case
# that matters. A dirty local tree reads as the SHA it was configured at.
execute_process(
    COMMAND git rev-parse --short HEAD
    WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
    OUTPUT_VARIABLE COLONY_BUILD_SHA
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET)
if(NOT COLONY_BUILD_SHA)
    set(COLONY_BUILD_SHA "nogit")
endif()
message(STATUS "Colony build stamp: ${COLONY_BUILD_SHA}")

# Web Configurations
if ("${PLATFORM}" STREQUAL "Web")
    set_target_properties(colony_game PROPERTIES SUFFIX ".html")

    set(web_link_flags "-s USE_GLFW=3 -s FORCE_FILESYSTEM=1 -s WASM=1 -s ALLOW_MEMORY_GROWTH=1 -s GL_ENABLE_GET_PROC_ADDRESS=1")
    if(CMAKE_BUILD_TYPE MATCHES Debug OR CMAKE_BUILD_TYPE MATCHES RelWithDebInfo)
        set(web_link_flags "${web_link_flags} -s ASSERTIONS=1")
    endif()
    # Preload assets into the virtual filesystem at the path the game expects (src/assets/...)
    set(web_link_flags "${web_link_flags} --preload-file ${CMAKE_CURRENT_SOURCE_DIR}/assets@src/assets --use-preload-plugins")
    set(web_link_flags "${web_link_flags} --shell-file ${CMAKE_CURRENT_SOURCE_DIR}/minshell.html")

    set_target_properties(colony_game PROPERTIES LINK_FLAGS "${web_link_flags}")
endif()

# MacOS specific configurations
if(APPLE)
    target_link_libraries(colony_game
        "-framework IOKit"
        "-framework Cocoa"
        "-framework OpenGL"
    )
endif()

# Set working directory for Visual Studio
set_target_properties(colony_game PROPERTIES
    VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
)

# Set as startup project for Visual Studio
set_property(DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
    PROPERTY VS_STARTUP_PROJECT colony_game
)

# ---------------------------------------------------------------------------
# colony_preview: offscreen UI preview tool
#
# Renders a single module panel to a PNG without running the game loop, so UI
# work can be reviewed headlessly (see tools/preview/README.md). Not built for
# the Web platform, which has no filesystem to export screenshots to.
# ---------------------------------------------------------------------------
if(NOT "${PLATFORM}" STREQUAL "Web")
    add_executable(colony_preview)

    target_sources(colony_preview PRIVATE
        "${CMAKE_SOURCE_DIR}/tools/preview/preview_main.cpp"
        ${COLONY_CORE_SOURCES}
    )

    set_target_properties(colony_preview PROPERTIES
        CXX_STANDARD 17
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )

    target_include_directories(colony_preview PRIVATE ${COLONY_INCLUDE_DIRS})

    target_link_libraries(colony_preview raylib tomlplusplus::tomlplusplus colony_c2d)

    if(NOT WIN32)
        target_link_libraries(colony_preview m)
    endif()

    if(APPLE)
        target_link_libraries(colony_preview
            "-framework IOKit"
            "-framework Cocoa"
            "-framework OpenGL"
        )
    endif()

endif()

# ---------------------------------------------------------------------------
# colony_playtest: interactive prospecting sandbox
#
# Boots straight into the prospecting module with a live game loop, for
# gameplay testing without navigating the full game (see
# tools/playtest/playtest_main.cpp for controls). Builds for Web too, so it
# can be played on phone/tablet via GitHub Pages.
# ---------------------------------------------------------------------------
add_executable(colony_playtest)

target_sources(colony_playtest PRIVATE
    "${CMAKE_SOURCE_DIR}/tools/playtest/playtest_main.cpp"
    ${COLONY_CORE_SOURCES}
)

set_target_properties(colony_playtest PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)

target_include_directories(colony_playtest PRIVATE ${COLONY_INCLUDE_DIRS})

target_link_libraries(colony_playtest raylib tomlplusplus::tomlplusplus colony_c2d)

if(NOT WIN32 AND NOT "${PLATFORM}" STREQUAL "Web")
    target_link_libraries(colony_playtest m)
endif()

if ("${PLATFORM}" STREQUAL "Web")
    # Same shell, preloaded assets, and link flags as the main game
    set_target_properties(colony_playtest PROPERTIES SUFFIX ".html")
    set_target_properties(colony_playtest PROPERTIES LINK_FLAGS "${web_link_flags}")
endif()

target_compile_definitions(colony_playtest PRIVATE COLONY_BUILD_ID="${COLONY_BUILD_SHA}")

if(APPLE)
    target_link_libraries(colony_playtest
        "-framework IOKit"
        "-framework Cocoa"
        "-framework OpenGL"
    )
endif()

# ---------------------------------------------------------------------------
# colony_extraction: interactive sandbox for the WHOLE extraction unit
#
# The prospecting playtest boots into one module; this boots into the unit with
# prospecting, excavation and beneficiation all running, so the chain a player
# experiences -- survey, choose where to dig, watch what arrives -- is testable
# end to end. Adds time acceleration, because a face takes game days to work
# out and a survey needs a day to repay itself. Builds for Web like the others.
# ---------------------------------------------------------------------------
add_executable(colony_extraction)

target_sources(colony_extraction PRIVATE
    "${CMAKE_SOURCE_DIR}/tools/playtest/extraction_playtest_main.cpp"
    ${COLONY_CORE_SOURCES}
)

set_target_properties(colony_extraction PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)

target_include_directories(colony_extraction PRIVATE ${COLONY_INCLUDE_DIRS})
target_link_libraries(colony_extraction raylib tomlplusplus::tomlplusplus colony_c2d)

if(NOT WIN32 AND NOT "${PLATFORM}" STREQUAL "Web")
    target_link_libraries(colony_extraction m)
endif()

if ("${PLATFORM}" STREQUAL "Web")
    # Same shell, preloaded assets, and link flags as the game and playtest
    set_target_properties(colony_extraction PROPERTIES SUFFIX ".html")
    set_target_properties(colony_extraction PROPERTIES LINK_FLAGS "${web_link_flags}")
endif()

if(APPLE)
    target_link_libraries(colony_extraction
        "-framework IOKit"
        "-framework Cocoa"
        "-framework OpenGL"
    )
endif()

# ---------------------------------------------------------------------------
# colony_test: invariant checks for the excavation module
#
# No test framework in this repo -- a plain executable with a Check() helper
# that exits non-zero on failure. Covers the design rules that are easy to
# break silently: stable estimates, confidence closing the range, and yield
# being quantity x composition rather than either alone.
# Not built for Web.
# ---------------------------------------------------------------------------
if(NOT "${PLATFORM}" STREQUAL "Web")
    add_executable(colony_test)

    target_sources(colony_test PRIVATE
        "${CMAKE_SOURCE_DIR}/tools/test/excavation_test.cpp"
        ResourceManager/resource_manager.cpp
        Prospecting/prospecting_grid.cpp
        Prospecting/prospecting_types.cpp
        Prospecting/sample_tray.cpp
        Excavation/site_view.cpp
        Excavation/estimate_engine.cpp
        Excavation/dig_engine.cpp
        Excavation/auto_pilot.cpp
        Prospecting/survey_progress_engine.cpp
    )

    set_target_properties(colony_test PROPERTIES
        CXX_STANDARD 17
        CXX_STANDARD_REQUIRED ON
    )

    target_include_directories(colony_test PRIVATE ${COLONY_INCLUDE_DIRS})
    target_link_libraries(colony_test raylib tomlplusplus::tomlplusplus colony_c2d)

    if(UNIX AND NOT APPLE)
        target_link_libraries(colony_test m)
    endif()
endif()

# ---------------------------------------------------------------------------
# colony_playthrough: the whole extraction unit, day by day
#
# colony_sim drives the excavation engines directly and skips everything
# downstream. This drives a real Unit through its real Update(), so sweep ->
# sample -> lab -> survey -> excavation -> beneficiation -> storage all run.
# Prints a session log rather than pass/fail. Not built for Web.
# ---------------------------------------------------------------------------
if(NOT "${PLATFORM}" STREQUAL "Web")
    add_executable(colony_playthrough)

    target_sources(colony_playthrough PRIVATE
        "${CMAKE_SOURCE_DIR}/tools/sim/extraction_playthrough.cpp"
        ${COLONY_CORE_SOURCES}
    )

    set_target_properties(colony_playthrough PROPERTIES
        CXX_STANDARD 17
        CXX_STANDARD_REQUIRED ON
    )

    target_include_directories(colony_playthrough PRIVATE ${COLONY_INCLUDE_DIRS})
    target_link_libraries(colony_playthrough raylib tomlplusplus::tomlplusplus colony_c2d)

    if(UNIX AND NOT APPLE)
        target_link_libraries(colony_playthrough m)
    endif()
endif()

# ---------------------------------------------------------------------------
# colony_pit_timing: how long a typical pit takes at each tier, through a real
# Unit's Update() -- the ground per spot against every multiplier on the dig
# rate. Prints a table. Not built for Web.
# ---------------------------------------------------------------------------
if(NOT "${PLATFORM}" STREQUAL "Web")
    add_executable(colony_pit_timing)

    target_sources(colony_pit_timing PRIVATE
        "${CMAKE_SOURCE_DIR}/tools/sim/pit_timing.cpp"
        ${COLONY_CORE_SOURCES}
    )

    set_target_properties(colony_pit_timing PROPERTIES
        CXX_STANDARD 17
        CXX_STANDARD_REQUIRED ON
    )

    target_include_directories(colony_pit_timing PRIVATE ${COLONY_INCLUDE_DIRS})
    target_link_libraries(colony_pit_timing raylib tomlplusplus::tomlplusplus colony_c2d)

    if(UNIX AND NOT APPLE)
        target_link_libraries(colony_pit_timing m)
    endif()
endif()

# ---------------------------------------------------------------------------
# colony_sim: a playtest that runs in CI
#
# Runs the real excavation and prospecting engines for a fixed number of game
# days under several different players, prints what each one got, and asserts
# the ORDERINGS the design claims -- surveying beats digging blind, attention
# beats automation, tier is worth buying, nobody stalls. Absolute numbers move
# with every balance pass; the orderings are the design. Not built for Web.
# ---------------------------------------------------------------------------
if(NOT "${PLATFORM}" STREQUAL "Web")
    add_executable(colony_sim)

    target_sources(colony_sim PRIVATE
        "${CMAKE_SOURCE_DIR}/tools/sim/excavation_sim.cpp"
        ResourceManager/resource_manager.cpp
        Prospecting/prospecting_types.cpp
        Prospecting/prospecting_grid.cpp
        Prospecting/sample_tray.cpp
        Prospecting/sweep_engine.cpp
        Prospecting/sampling_engine.cpp
        Prospecting/lab_engine.cpp
        Prospecting/survey_progress_engine.cpp
        Prospecting/prospecting_system.cpp
        Survey/survey_ground.cpp
        Survey/survey_block.cpp
        Survey/survey_console.cpp
        Survey/survey_rig.cpp
        display_scale.cpp
        Excavation/site_view.cpp
        Excavation/estimate_engine.cpp
        Excavation/dig_engine.cpp
        Excavation/auto_pilot.cpp
        Excavation/excavation_system.cpp
        Excavation/pit_plan.cpp
    )

    set_target_properties(colony_sim PROPERTIES
        CXX_STANDARD 17
        CXX_STANDARD_REQUIRED ON
    )

    target_include_directories(colony_sim PRIVATE ${COLONY_INCLUDE_DIRS})
    # colony_c2d for the knowledge model only: SurveyKnowledge is a C++ face
    # on dash_knowledge.c, which is pure logic with no raylib in it. Static
    # linking pulls that one object and leaves the drawing behind.
    target_link_libraries(colony_sim raylib tomlplusplus::tomlplusplus colony_c2d)

    if(UNIX AND NOT APPLE)
        target_link_libraries(colony_sim m)
    endif()
endif()

# ---------------------------------------------------------------------------
# colony_inspect: terminal dump of generated game data
#
# Prints real ResourceManager / ProspectingGrid numbers so value bugs can be
# diagnosed from data instead of from reading generation code. Not built for
# Web. See tools/inspect/README.md.
# ---------------------------------------------------------------------------
if(NOT "${PLATFORM}" STREQUAL "Web")
    add_executable(colony_inspect)

    target_sources(colony_inspect PRIVATE
        "${CMAKE_SOURCE_DIR}/tools/inspect/inspect_resources.cpp"
        ResourceManager/resource_manager.cpp
        Prospecting/prospecting_grid.cpp
        Prospecting/prospecting_types.cpp
        Prospecting/sample_tray.cpp
        Excavation/site_view.cpp
        Excavation/estimate_engine.cpp
        Excavation/dig_engine.cpp
        Excavation/pit_plan.cpp
    )

    set_target_properties(colony_inspect PROPERTIES
        CXX_STANDARD 17
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )

    target_include_directories(colony_inspect PRIVATE ${COLONY_INCLUDE_DIRS})
    target_link_libraries(colony_inspect raylib tomlplusplus::tomlplusplus)

    if(NOT WIN32)
        target_link_libraries(colony_inspect m)
    endif()
endif()

# ---------------------------------------------------------------------------
# colony_measure_clusters: how big is an ore body on the 8x8 lattice?
#
# Answers excavation-design.md Phase 9b's footprint question from the real
# generator rather than a model of it. Not built for Web.
# ---------------------------------------------------------------------------
if(NOT "${PLATFORM}" STREQUAL "Web")
    add_executable(colony_measure_clusters)

    target_sources(colony_measure_clusters PRIVATE
        "${CMAKE_SOURCE_DIR}/tools/inspect/measure_clusters.cpp"
        ResourceManager/resource_manager.cpp
        Prospecting/prospecting_grid.cpp
        Prospecting/prospecting_types.cpp
        Prospecting/sample_tray.cpp
    )

    set_target_properties(colony_measure_clusters PROPERTIES
        CXX_STANDARD 17
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )

    target_include_directories(colony_measure_clusters PRIVATE ${COLONY_INCLUDE_DIRS})
    target_link_libraries(colony_measure_clusters raylib tomlplusplus::tomlplusplus)

    if(NOT WIN32)
        target_link_libraries(colony_measure_clusters m)
    endif()
endif()

# ---------------------------------------------------------------------------
# colony_sectwalk: sect-view walkthrough
#
# Boots into the Sect view so every unit and every module can be inspected by
# hand -- the only harness that covers the whole tree (tools/preview renders
# one panel at a time). See tools/sectwalk/README.md. Builds for Web too.
# ---------------------------------------------------------------------------
add_executable(colony_sectwalk)

target_sources(colony_sectwalk PRIVATE
    "${CMAKE_SOURCE_DIR}/tools/sectwalk/sectwalk_main.cpp"
    ${COLONY_CORE_SOURCES}
)

set_target_properties(colony_sectwalk PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)

target_include_directories(colony_sectwalk PRIVATE ${COLONY_INCLUDE_DIRS})

target_link_libraries(colony_sectwalk raylib tomlplusplus::tomlplusplus colony_c2d)

if(NOT WIN32 AND NOT "${PLATFORM}" STREQUAL "Web")
    target_link_libraries(colony_sectwalk m)
endif()

if ("${PLATFORM}" STREQUAL "Web")
    set_target_properties(colony_sectwalk PROPERTIES SUFFIX ".html")
    set_target_properties(colony_sectwalk PROPERTIES LINK_FLAGS "${web_link_flags}")
endif()

if(APPLE)
    target_link_libraries(colony_sectwalk
        "-framework IOKit"
        "-framework Cocoa"
        "-framework OpenGL"
    )
endif()

# ---------------------------------------------------------------------------
# colony_viewtest: view-ladder playtest (Orbital -> Planet -> Colony -> Sect)
#
# Playable build that walks the geographic views and overlays the known
# issues per view. Annotations are playtest-only commentary.
# ---------------------------------------------------------------------------
add_executable(colony_viewtest)

target_sources(colony_viewtest PRIVATE
    "${CMAKE_SOURCE_DIR}/tools/viewtest/viewtest_main.cpp"
    ${COLONY_CORE_SOURCES}
)

set_target_properties(colony_viewtest PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)

target_include_directories(colony_viewtest PRIVATE ${COLONY_INCLUDE_DIRS})

target_link_libraries(colony_viewtest raylib tomlplusplus::tomlplusplus colony_c2d)
if(NOT WIN32 AND NOT "${PLATFORM}" STREQUAL "Web")
    target_link_libraries(colony_viewtest m)
endif()

if("${PLATFORM}" STREQUAL "Web")
    set_target_properties(colony_viewtest PROPERTIES SUFFIX ".html")
    set(vt_link_flags "-s USE_GLFW=3 -s FORCE_FILESYSTEM=1 -s WASM=1 -s ALLOW_MEMORY_GROWTH=1 -s GL_ENABLE_GET_PROC_ADDRESS=1")
    set(vt_link_flags "${vt_link_flags} --preload-file ${CMAKE_CURRENT_SOURCE_DIR}/assets@src/assets --use-preload-plugins")
    set(vt_link_flags "${vt_link_flags} --shell-file ${CMAKE_CURRENT_SOURCE_DIR}/minshell.html")
    set_target_properties(colony_viewtest PROPERTIES LINK_FLAGS "${vt_link_flags}")
endif()


add_executable(c2dtest "${CMAKE_CURRENT_SOURCE_DIR}/../tools/c2dtest/c2dtest.c")
target_link_libraries(c2dtest PRIVATE colony_c2d raylib)
set_target_properties(c2dtest PROPERTIES
    C_STANDARD 99 C_STANDARD_REQUIRED ON
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tools")
if(NOT WIN32 AND NOT "${PLATFORM}" STREQUAL "Web")
    target_link_libraries(c2dtest PRIVATE m)
endif()

add_executable(holo3d_visdiff "${CMAKE_CURRENT_SOURCE_DIR}/../tools/visdiff/port_main.c")
target_link_libraries(holo3d_visdiff PRIVATE colony_c2d raylib)
set_target_properties(holo3d_visdiff PROPERTIES
    C_STANDARD 99 C_STANDARD_REQUIRED ON
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tools")
if(NOT WIN32 AND NOT "${PLATFORM}" STREQUAL "Web")
    target_link_libraries(holo3d_visdiff PRIVATE m)
endif()

add_executable(toolrack_visdiff "${CMAKE_CURRENT_SOURCE_DIR}/../tools/visdiff/toolrack_main.c")
target_link_libraries(toolrack_visdiff PRIVATE colony_c2d raylib)
set_target_properties(toolrack_visdiff PROPERTIES
    C_STANDARD 99 C_STANDARD_REQUIRED ON
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tools")
if(NOT WIN32 AND NOT "${PLATFORM}" STREQUAL "Web")
    target_link_libraries(toolrack_visdiff PRIVATE m)
endif()
