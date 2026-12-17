# Which build this is, drawn on the game's title screen
# (src/build_stamp.h) so a playtester can tell whose build a shared Pages
# URL is serving. The Pages deploy sets it to "<branch> <commit> <time>";
# empty -- every local build -- draws nothing.
set(COLONY_BUILD_STAMP "" CACHE STRING "Build identity drawn on the title screen")
if(COLONY_BUILD_STAMP)
    add_compile_definitions(COLONY_BUILD_STAMP="${COLONY_BUILD_STAMP}")
endif()

# Core game sources shared by the game executable and the offscreen preview tool
set(COLONY_CORE_SOURCES
    Colony/colony.cpp
    Engine/Engine.cpp
    Engine/inputmanager.cpp
    Engine/viewmanager.cpp
    Engine/gamemanager.cpp
    Engine/rendermanager.cpp
    Engine/rendermanager_survey.cpp
    Engine/survey_flow.cpp
    Planet/planet.cpp
    Sect/sect.cpp
    Unit/unit.cpp
    Unit/unit_ui.cpp
    ResourceManager/resource_manager.cpp
    TimeManager/time_manager.cpp
    GameTypes/game_types_loader.cpp
    TerrainGen/terrain_synthesis.cpp
    TerrainGen/relief.cpp
    TerrainGen/terrain_gpu.cpp
    TerrainGen/lunar_globe.cpp
    TerrainGen/lunar_regions.cpp
    TerrainGen/lola_dem.cpp
    TerrainGen/lunar_dem_shared.cpp
    TerrainGen/lunar_frame.cpp
    TerrainGen/survey_cursor.cpp
    SiteSelection/region_identity.cpp
    SiteSelection/site_verdict.cpp
    SiteSelection/site_selection_controller.cpp
    Prospecting/prospecting_types.cpp
    Prospecting/sample_tray.cpp
    Prospecting/prospecting_grid.cpp
    Prospecting/sweep_engine.cpp
    Prospecting/sampling_engine.cpp
    Prospecting/lab_engine.cpp
    Prospecting/survey_progress_engine.cpp
    Prospecting/prospecting_system.cpp
    transport_types.cpp
)

# The site-selection module: region identity, verdict, controller. Shared
# with lunar_map, which drives the same controller the game does.
set(SITE_SELECTION_SOURCES
    TerrainGen/lunar_dem_shared.cpp
    TerrainGen/lunar_frame.cpp
    SiteSelection/region_identity.cpp
    SiteSelection/site_verdict.cpp
    SiteSelection/site_selection_controller.cpp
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
    "${CMAKE_CURRENT_SOURCE_DIR}/TerrainGen"
    "${CMAKE_CURRENT_SOURCE_DIR}/UnlockRegistry"
    "${CMAKE_CURRENT_SOURCE_DIR}/Prospecting"
    "${CMAKE_CURRENT_SOURCE_DIR}/SiteSelection"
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
target_link_libraries(colony_game raylib tomlplusplus::tomlplusplus)

# Platform specific configurations
if(NOT WIN32 AND NOT "${PLATFORM}" STREQUAL "Web")
    target_link_libraries(colony_game m)
endif()

# Web Configurations
if ("${PLATFORM}" STREQUAL "Web")
    set_target_properties(colony_game PROPERTIES SUFFIX ".html")

    # MAX_WEBGL_VERSION=2: a WebGL2 context where the browser has one, WebGL1
    # where it does not (raylib's own shaders are ES 1.00 and run on
    # either). WebGL2's GLSL ES 3.00 can run the regolith on the GPU, so the
    # site level is built there, sharp, instead of small on the CPU --
    # terrain_gpu.cpp asks the context which it got (Dialect()).
    set(web_link_flags "-s USE_GLFW=3 -s FORCE_FILESYSTEM=1 -s WASM=1 -s ALLOW_MEMORY_GROWTH=1 -s GL_ENABLE_GET_PROC_ADDRESS=1 -s MAX_WEBGL_VERSION=2")
    if(CMAKE_BUILD_TYPE MATCHES Debug OR CMAKE_BUILD_TYPE MATCHES RelWithDebInfo)
        set(web_link_flags "${web_link_flags} -s ASSERTIONS=1")
    endif()
    # Preload assets into the virtual filesystem at the path the game expects (src/assets/...)
    set(web_link_flags "${web_link_flags} --preload-file ${CMAKE_CURRENT_SOURCE_DIR}/assets@src/assets --use-preload-plugins")
    set(web_link_flags "${web_link_flags} --shell-file ${CMAKE_CURRENT_SOURCE_DIR}/minshell.html")

    # The shell is read at link time, so a change to it must relink the
    # pages -- CMake does not know that from the flag alone.
    set_target_properties(colony_game PROPERTIES LINK_FLAGS "${web_link_flags}"
                          LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/minshell.html)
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
# colony_preview: offscreen preview tool
#
# Renders a single module panel (--module) or a whole game view (--view) to a
# PNG without running the game loop, so UI and terrain work can be reviewed
# headlessly (see tools/preview/README.md). Not built for the Web platform,
# which has no filesystem to export screenshots to.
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

    target_link_libraries(colony_preview raylib tomlplusplus::tomlplusplus)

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

target_link_libraries(colony_playtest raylib tomlplusplus::tomlplusplus)

if(NOT WIN32 AND NOT "${PLATFORM}" STREQUAL "Web")
    target_link_libraries(colony_playtest m)
endif()

if ("${PLATFORM}" STREQUAL "Web")
    # Same shell, preloaded assets, and link flags as the main game
    set_target_properties(colony_playtest PROPERTIES SUFFIX ".html")
    set_target_properties(colony_playtest PROPERTIES LINK_FLAGS "${web_link_flags}"
                          LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/minshell.html)
endif()

if(APPLE)
    target_link_libraries(colony_playtest
        "-framework IOKit"
        "-framework Cocoa"
        "-framework OpenGL"
    )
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

target_link_libraries(colony_sectwalk raylib tomlplusplus::tomlplusplus)

if(NOT WIN32 AND NOT "${PLATFORM}" STREQUAL "Web")
    target_link_libraries(colony_sectwalk m)
endif()

if ("${PLATFORM}" STREQUAL "Web")
    set_target_properties(colony_sectwalk PROPERTIES SUFFIX ".html")
    set_target_properties(colony_sectwalk PROPERTIES LINK_FLAGS "${web_link_flags}"
                          LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/minshell.html)
endif()

if(APPLE)
    target_link_libraries(colony_sectwalk
        "-framework IOKit"
        "-framework Cocoa"
        "-framework OpenGL"
    )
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
        # resource_manager now reads real elevation (LolaDem) and the
        # terrain anchor, so this tool needs them too. Added on the merge:
        # main wrote this target before that dependency existed.
        TerrainGen/lola_dem.cpp
        TerrainGen/lunar_dem_shared.cpp
        TerrainGen/lunar_frame.cpp
        TerrainGen/terrain_synthesis.cpp
        TerrainGen/relief.cpp
        TerrainGen/terrain_gpu.cpp
        TerrainGen/lunar_globe.cpp
        TerrainGen/lunar_regions.cpp
        SiteSelection/region_identity.cpp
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
# colony_viewtest: the game walk (Globe -> District -> Site, then Colony -> Sect)
#
# Playable build that walks the geographic views and overlays the known
# issues per view. Annotations are playtest-only commentary.
# ---------------------------------------------------------------------------
add_executable(colony_viewtest)

target_sources(colony_viewtest PRIVATE
    "${CMAKE_SOURCE_DIR}/tools/viewtest/viewtest_main.cpp"
    Colony/colony.cpp
    Engine/inputmanager.cpp
    Engine/viewmanager.cpp
    Engine/gamemanager.cpp
    Engine/rendermanager.cpp
    Engine/rendermanager_survey.cpp
    Engine/survey_flow.cpp
    Planet/planet.cpp
    Sect/sect.cpp
    Unit/unit.cpp
    Unit/unit_ui.cpp
    ResourceManager/resource_manager.cpp
    TimeManager/time_manager.cpp
    GameTypes/game_types_loader.cpp
    TerrainGen/terrain_synthesis.cpp
    TerrainGen/relief.cpp
    TerrainGen/terrain_gpu.cpp
    TerrainGen/lunar_globe.cpp
    TerrainGen/lunar_regions.cpp
    TerrainGen/lola_dem.cpp
    TerrainGen/survey_cursor.cpp
    ${SITE_SELECTION_SOURCES}
    Prospecting/prospecting_types.cpp
    Prospecting/sample_tray.cpp
    Prospecting/prospecting_grid.cpp
    Prospecting/sweep_engine.cpp
    Prospecting/sampling_engine.cpp
    Prospecting/lab_engine.cpp
    Prospecting/survey_progress_engine.cpp
    Prospecting/prospecting_system.cpp
    transport_types.cpp
)

set_target_properties(colony_viewtest PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)

target_include_directories(colony_viewtest PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/Colony"
    "${CMAKE_CURRENT_SOURCE_DIR}/Engine"
    "${CMAKE_CURRENT_SOURCE_DIR}/Planet"
    "${CMAKE_CURRENT_SOURCE_DIR}/Sect"
    "${CMAKE_CURRENT_SOURCE_DIR}/Unit"
    "${CMAKE_CURRENT_SOURCE_DIR}/ResourceManager"
    "${CMAKE_CURRENT_SOURCE_DIR}/TimeManager"
    "${CMAKE_CURRENT_SOURCE_DIR}/GameTypes"
    "${CMAKE_CURRENT_SOURCE_DIR}/TerrainGen"
    "${CMAKE_CURRENT_SOURCE_DIR}/Prospecting"
    "${CMAKE_CURRENT_SOURCE_DIR}/UnlockRegistry"
    "${CMAKE_CURRENT_SOURCE_DIR}/SiteSelection"
)

target_link_libraries(colony_viewtest raylib tomlplusplus::tomlplusplus)
if(NOT WIN32 AND NOT "${PLATFORM}" STREQUAL "Web")
    target_link_libraries(colony_viewtest m)
endif()

if("${PLATFORM}" STREQUAL "Web")
    set_target_properties(colony_viewtest PROPERTIES SUFFIX ".html")
    set(vt_link_flags "-s USE_GLFW=3 -s FORCE_FILESYSTEM=1 -s WASM=1 -s ALLOW_MEMORY_GROWTH=1 -s GL_ENABLE_GET_PROC_ADDRESS=1 -s MAX_WEBGL_VERSION=2")
    set(vt_link_flags "${vt_link_flags} --preload-file ${CMAKE_CURRENT_SOURCE_DIR}/assets@src/assets --use-preload-plugins")
    set(vt_link_flags "${vt_link_flags} --shell-file ${CMAKE_CURRENT_SOURCE_DIR}/minshell.html")
    set_target_properties(colony_viewtest PROPERTIES LINK_FLAGS "${vt_link_flags}"
                          LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/minshell.html)
endif()

# ---------------------------------------------------------------------------
# lunar_map: real-elevation lunar map tool (LOLA LDEM_16)
#
# Standalone instrument beside the game: renders the actual Moon (near
# side map, or any picked region) from the real LOLA elevation model
# with a lunar shading pipeline. See tools/lunarmap/README.md.
# ---------------------------------------------------------------------------
add_executable(lunar_map)

target_sources(lunar_map PRIVATE
    "${CMAKE_SOURCE_DIR}/tools/lunarmap/lunarmap_main.cpp"
    TerrainGen/lola_dem.cpp
    TerrainGen/survey_cursor.cpp
    # Level 1 is the orbital globe now: the shader and the shared orbital
    # camera the projection reads.
    TerrainGen/terrain_synthesis.cpp
    TerrainGen/relief.cpp
    TerrainGen/terrain_gpu.cpp
    TerrainGen/lunar_globe.cpp
    TerrainGen/lunar_regions.cpp
    # The descent's state machine, region identity and verdict are the
    # game's: the instrument drives the same controller colony_game does.
    ${SITE_SELECTION_SOURCES}
)

set_target_properties(lunar_map PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)

target_include_directories(lunar_map PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/TerrainGen"
    "${CMAKE_CURRENT_SOURCE_DIR}/SiteSelection"
)

target_link_libraries(lunar_map raylib)
if(NOT WIN32 AND NOT "${PLATFORM}" STREQUAL "Web")
    target_link_libraries(lunar_map m)
endif()

if("${PLATFORM}" STREQUAL "Web")
    set_target_properties(lunar_map PROPERTIES SUFFIX ".html")
    set(lm_link_flags "-s USE_GLFW=3 -s FORCE_FILESYSTEM=1 -s WASM=1 -s ALLOW_MEMORY_GROWTH=1 -s GL_ENABLE_GET_PROC_ADDRESS=1 -s MAX_WEBGL_VERSION=2")
    # Only the DEM and the WAC albedo are needed — not the game assets.
    set(lm_link_flags "${lm_link_flags} --preload-file ${CMAKE_CURRENT_SOURCE_DIR}/assets/planet/lola/ldem_16_uint.tif@src/assets/planet/lola/ldem_16_uint.tif")
    set(lm_link_flags "${lm_link_flags} --preload-file ${CMAKE_CURRENT_SOURCE_DIR}/assets/planet/wac_global.jpg@src/assets/planet/wac_global.jpg")
    # Level 1's named regions. Without it the web build silently falls
    # back to the built-in near-side table and the far side has nothing
    # to name.
    set(lm_link_flags "${lm_link_flags} --preload-file ${CMAKE_CURRENT_SOURCE_DIR}/assets/planet/zones.json@src/assets/planet/zones.json --use-preload-plugins")
    set(lm_link_flags "${lm_link_flags} --shell-file ${CMAKE_CURRENT_SOURCE_DIR}/minshell.html")
    set_target_properties(lunar_map PROPERTIES LINK_FLAGS "${lm_link_flags}"
                          LINK_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/minshell.html)
endif()

# ---------------------------------------------------------------------------
# terrain_probe: the terrain chain built both ways, side by side
#
# Times the GPU and CPU synthesizers for one location, writes every
# level of both as PNG and reports how far apart they are. The check to
# run after touching terrain_gpu.cpp or terrain_synthesis.cpp.
# ---------------------------------------------------------------------------
if(NOT "${PLATFORM}" STREQUAL "Web")
    add_executable(terrain_probe)

    target_sources(terrain_probe PRIVATE
        "${CMAKE_SOURCE_DIR}/tools/terrainprobe/terrainprobe_main.cpp"
        TerrainGen/terrain_synthesis.cpp
        TerrainGen/relief.cpp
        TerrainGen/lola_dem.cpp
        TerrainGen/lunar_dem_shared.cpp
        TerrainGen/terrain_gpu.cpp
        TerrainGen/lunar_globe.cpp
        TerrainGen/lunar_regions.cpp
    )

    set_target_properties(terrain_probe PROPERTIES
        CXX_STANDARD 17
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )

    target_include_directories(terrain_probe PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${CMAKE_CURRENT_SOURCE_DIR}/TerrainGen"
    )

    target_link_libraries(terrain_probe raylib)
    if(NOT WIN32)
        target_link_libraries(terrain_probe m)
    endif()
endif()

# ---------------------------------------------------------------------------
# one_surface: the ladder overhaul's phase 1 prototype -- the Moon as one
# surface (measured relief + synthetic detail below it, one sun), rendered
# as a continuous dive and beside today's. tools/onesurface/README.md.
# ---------------------------------------------------------------------------
if(NOT "${PLATFORM}" STREQUAL "Web")
    add_executable(one_surface)
    target_sources(one_surface PRIVATE
        "${CMAKE_SOURCE_DIR}/tools/onesurface/onesurface_main.cpp"
        TerrainGen/terrain_synthesis.cpp
        TerrainGen/relief.cpp
        TerrainGen/lola_dem.cpp
        TerrainGen/lunar_dem_shared.cpp
        TerrainGen/terrain_gpu.cpp
        TerrainGen/lunar_globe.cpp
        TerrainGen/lunar_regions.cpp
    )
    set_target_properties(one_surface PROPERTIES
        CXX_STANDARD 17
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
    target_include_directories(one_surface PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${CMAKE_CURRENT_SOURCE_DIR}/TerrainGen"
    )
    target_link_libraries(one_surface raylib)
    if(NOT WIN32)
        target_link_libraries(one_surface m)
    endif()
endif()

# ---------------------------------------------------------------------------
# survey_cursor_test: headless geometry self-test for the survey cursor
#
# No GL, no DEM, no window -- just the screen <-> km <-> lat/lon mapping,
# grid snapping and the descent stack. Cheap enough to run on every
# build that touches survey_cursor.cpp.
# ---------------------------------------------------------------------------
if(NOT "${PLATFORM}" STREQUAL "Web")
    add_executable(survey_cursor_test)

    target_sources(survey_cursor_test PRIVATE
        "${CMAKE_SOURCE_DIR}/tools/surveycursor/survey_cursor_test.cpp"
        TerrainGen/survey_cursor.cpp
    )

    set_target_properties(survey_cursor_test PROPERTIES
        CXX_STANDARD 17
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )

    target_include_directories(survey_cursor_test PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/TerrainGen"
    )

    target_link_libraries(survey_cursor_test raylib)
    if(NOT WIN32)
        target_link_libraries(survey_cursor_test m)
    endif()
endif()

# ---------------------------------------------------------------------------
# c1_test: behavioural test for the C1 materials split
#
# Runs the real Unit production loop against a real Sect's shared
# storage and asserts the economics: both branches produce, each starves
# on its own elements, and a tier upgrade needs both outputs. Headless.
# ---------------------------------------------------------------------------
if(NOT "${PLATFORM}" STREQUAL "Web")
    add_executable(c1_test)

    target_sources(c1_test PRIVATE
        "${CMAKE_SOURCE_DIR}/tools/c1test/c1_test.cpp"
        Sect/sect.cpp
        Unit/unit.cpp
        Unit/unit_ui.cpp
        Colony/colony.cpp
        Planet/planet.cpp
        ResourceManager/resource_manager.cpp
        TimeManager/time_manager.cpp
        GameTypes/game_types_loader.cpp
        TerrainGen/terrain_synthesis.cpp
        TerrainGen/relief.cpp
        TerrainGen/terrain_gpu.cpp
        TerrainGen/lunar_globe.cpp
        TerrainGen/lunar_regions.cpp
        TerrainGen/lola_dem.cpp
        TerrainGen/survey_cursor.cpp
        ${SITE_SELECTION_SOURCES}
        Prospecting/prospecting_types.cpp
        Prospecting/sample_tray.cpp
        Prospecting/prospecting_grid.cpp
        Prospecting/sweep_engine.cpp
        Prospecting/sampling_engine.cpp
        Prospecting/lab_engine.cpp
        Prospecting/survey_progress_engine.cpp
        Prospecting/prospecting_system.cpp
        transport_types.cpp
    )

    set_target_properties(c1_test PROPERTIES
        CXX_STANDARD 17
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )

    target_include_directories(c1_test PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}"
        "${CMAKE_CURRENT_SOURCE_DIR}/Colony"
        "${CMAKE_CURRENT_SOURCE_DIR}/Planet"
        "${CMAKE_CURRENT_SOURCE_DIR}/Sect"
        "${CMAKE_CURRENT_SOURCE_DIR}/Unit"
        "${CMAKE_CURRENT_SOURCE_DIR}/ResourceManager"
        "${CMAKE_CURRENT_SOURCE_DIR}/TimeManager"
        "${CMAKE_CURRENT_SOURCE_DIR}/GameTypes"
        "${CMAKE_CURRENT_SOURCE_DIR}/TerrainGen"
        "${CMAKE_CURRENT_SOURCE_DIR}/UnlockRegistry"
        "${CMAKE_CURRENT_SOURCE_DIR}/Prospecting"
        "${CMAKE_CURRENT_SOURCE_DIR}/SiteSelection"
    )

    target_link_libraries(c1_test raylib tomlplusplus::tomlplusplus)
    if(NOT WIN32)
        target_link_libraries(c1_test m)
    endif()
endif()
