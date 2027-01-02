cmake_minimum_required(VERSION 3.30)
if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
  # The game's C++26 library needs iOS 17's libc++.
  set(CMAKE_OSX_DEPLOYMENT_TARGET 17.0 CACHE STRING "Minimum iOS version")
  # Release builds keep debug information, for the dSYM that an archive gives App Store Connect.
  foreach(language C CXX OBJC OBJCXX)
    set(CMAKE_${language}_FLAGS_RELEASE_INIT "-g")
  endforeach()
elseif(NOT DEFINED ENV{MACOSX_DEPLOYMENT_TARGET})
  # Corncob.app's Info.plist names the same minimum macOS.
  set(CMAKE_OSX_DEPLOYMENT_TARGET 15.0 CACHE STRING "Minimum macOS version")
endif()
project(corncob VERSION 0.1.0 LANGUAGES C CXX)
if(APPLE)
  enable_language(OBJC)
elseif(WIN32)
  enable_language(RC)
endif()

# The iOS app, built with Apple's Clang for UIKit and Metal in place of GLFW and OpenGL: see ports/ios.
if(CMAKE_SYSTEM_NAME STREQUAL "iOS")
  set(CORNCOB_IOS ON)
  # Schemes, for running the app from Xcode and archiving it, and an archive that holds the app alone.
  set(CMAKE_XCODE_GENERATE_SCHEME ON)
  set(CMAKE_XCODE_ATTRIBUTE_SKIP_INSTALL YES)
  set(CMAKE_XCODE_ATTRIBUTE_DEBUG_INFORMATION_FORMAT[variant=Release] "dwarf-with-dsym")
else()
  set(CORNCOB_IOS OFF)
endif()
# The Android app, built with the NDK's Clang: see ports/android.
if(CMAKE_SYSTEM_NAME STREQUAL "Android")
  set(CORNCOB_ANDROID ON)
  set(CMAKE_POSITION_INDEPENDENT_CODE ON)
  # The same arithmetic on every processor, and as on a PC: no fused multiply-adds.
  add_compile_options(-ffp-contract=off)
else()
  set(CORNCOB_ANDROID OFF)
endif()
# The Metal renderer, which the iOS app draws its modern looks with; on macOS, for the capture tool alone, which must
# then be built with Apple's Clang throughout.
option(CORNCOB_METAL "Build the Metal renderer" ${CORNCOB_IOS})
if(CORNCOB_METAL)
  if(NOT APPLE OR NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    message(FATAL_ERROR "CORNCOB_METAL needs Apple's Clang, building for iOS or macOS")
  endif()
  enable_language(OBJCXX)
endif()
# Apple's Clang and the NDK's build against libc++, which lacks a little of the C++26 library that the game uses.
if((APPLE OR CORNCOB_ANDROID) AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  add_compile_options("$<$<COMPILE_LANGUAGE:CXX,OBJCXX>:SHELL:-include \"${PROJECT_SOURCE_DIR}/ports/ios/include/libcxx_compat.h\">")
endif()

# No source here is a C++ module. Scanning for them adds a step to every C++ compile, and the flags it compiles with
# (-fmodules-ts, -fdeps-format) are ones ccache will not cache.
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

option(BUILD_TESTING "Build automated tests" OFF)
include(CTest)
include(FetchContent)

option(CORNCOB_STATIC_RUNTIME "Link compiler runtimes statically" ${MINGW})
if(CORNCOB_STATIC_RUNTIME)
  if(MINGW)
    add_link_options(-static)
    set(Boost_USE_STATIC_LIBS ON)
  else()
    add_link_options("$<$<LINK_LANG_AND_ID:CXX,GNU>:-static-libgcc;-static-libstdc++>")
  endif()
endif()

if(NOT CORNCOB_IOS AND NOT CORNCOB_ANDROID)
find_package(Boost 1.85 CONFIG REQUIRED COMPONENTS program_options)
find_package(OpenGL REQUIRED)
# EGL, for headless GPU captures and tests, is looked for on its own: asking FindOpenGL for it would make the GLVND
# libOpenGL a requirement of every Linux build.
if(NOT APPLE AND NOT WIN32)
  find_path(CORNCOB_EGL_INCLUDE_DIR EGL/egl.h)
  find_library(CORNCOB_EGL_LIBRARY EGL)
endif()

set(GLFW_BUILD_DOCS OFF CACHE BOOL "Build GLFW documentation")
set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "Build GLFW examples")
set(GLFW_BUILD_TESTS OFF CACHE BOOL "Build GLFW tests")
set(GLFW_INSTALL OFF CACHE BOOL "Install GLFW")
FetchContent_Declare(glfw
  GIT_REPOSITORY https://github.com/glfw/glfw.git
  GIT_TAG master
  GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(glfw)
if(APPLE)
  # GLFW's C files also include Cocoa headers requiring Apple's blocks extension.
  get_target_property(glfw_sources glfw SOURCES)
  foreach(source IN LISTS glfw_sources)
    if(source MATCHES "\\.c$")
      get_filename_component(source_path "${source}" ABSOLUTE BASE_DIR "${glfw_SOURCE_DIR}/src")
      set_source_files_properties("${source_path}" DIRECTORY "${glfw_SOURCE_DIR}/src" PROPERTIES LANGUAGE OBJC)
    endif()
  endforeach()
endif()
endif() # NOT CORNCOB_IOS AND NOT CORNCOB_ANDROID

FetchContent_Declare(miniaudio
  URL https://codeload.github.com/mackron/miniaudio/tar.gz/f40cf03f80cdb7e741d43e53b7e706e8c1394bcf
  URL_HASH SHA256=412326cf55133404cbfb81ec8974b10149dc68732ce5bdeee8ba9cfc2695d646
  SOURCE_SUBDIR unused_upstream_build
)
FetchContent_Declare(nuked_opl3
  URL https://codeload.github.com/nukeykt/Nuked-OPL3/tar.gz/765ec962e473aeb767e4cba74ffdc8f588ffbfe8
  URL_HASH SHA256=2fad908c3904d3ef51b55e0d6a8980c7142942e2d0baa7e99bf038cf0a41199d
  SOURCE_SUBDIR unused_upstream_build
)
FetchContent_MakeAvailable(miniaudio nuked_opl3)
add_library(nuked_opl3 STATIC "${nuked_opl3_SOURCE_DIR}/opl3.c")
target_include_directories(nuked_opl3 SYSTEM PUBLIC "${nuked_opl3_SOURCE_DIR}")
target_compile_options(nuked_opl3 PRIVATE $<$<C_COMPILER_ID:GNU,Clang,AppleClang>:-O2>)
if(APPLE)
  # CoreAudio headers use Apple's blocks extension; compile this implementation with Clang.
  set_source_files_properties(src/platform/miniaudio_implementation.c PROPERTIES LANGUAGE OBJC)
endif()
add_library(corncob_pcm STATIC src/platform/miniaudio_implementation.c)
target_include_directories(corncob_pcm SYSTEM PUBLIC "${miniaudio_SOURCE_DIR}")
target_compile_definitions(corncob_pcm PRIVATE MA_NO_DECODING MA_NO_ENCODING MA_NO_RESOURCE_MANAGER MA_NO_NODE_GRAPH MA_NO_ENGINE)
target_compile_options(corncob_pcm PRIVATE $<$<C_COMPILER_ID:GNU,Clang,AppleClang>:-O2>)
find_package(Threads REQUIRED)
target_link_libraries(corncob_pcm PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
if(CORNCOB_IOS)
  # On iOS, miniaudio plays through an audio session.
  target_link_libraries(corncob_pcm PRIVATE "-framework CoreAudio" "-framework AudioToolbox" "-framework CoreFoundation" "-framework AVFoundation")
elseif(APPLE)
  target_link_libraries(corncob_pcm PRIVATE "-framework CoreAudio" "-framework AudioToolbox" "-framework CoreFoundation")
elseif(WIN32)
  target_link_libraries(corncob_pcm PRIVATE ole32)
endif()

function(configure_first_party target)
  target_compile_features(${target} PUBLIC cxx_std_26)
  target_include_directories(${target} PUBLIC "${PROJECT_SOURCE_DIR}/src")
  set_target_properties(${target} PROPERTIES CXX_EXTENSIONS OFF)
  target_compile_options(${target} PRIVATE
    $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wall;-Wextra;-Wpedantic;-Wconversion>
    $<$<AND:$<CONFIG:RelWithDebInfo>,$<CXX_COMPILER_ID:GNU,Clang,AppleClang>>:-UNDEBUG>
    $<$<AND:$<CONFIG:RelWithDebInfo>,$<CXX_COMPILER_ID:MSVC>>:/UNDEBUG>
  )
  if(MINGW AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU"
      AND CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 16
      AND CMAKE_CXX_COMPILER_VERSION VERSION_LESS 17)
    # GCC PR125151: C++26 Debug emits strong stdexcept copy constructors on MinGW.
    # Use the runtime exception definitions until that compiler bug is fixed.
    target_compile_definitions(${target} PRIVATE $<$<CONFIG:Debug>:__cpp_lib_constexpr_exceptions=0>)
  endif()
endfunction()

# Embed original resources with CMake alone; the application performs no asset file I/O
function(embed_resource resource_name asset_file)
  set(resource_path "${PROJECT_SOURCE_DIR}/assets/${asset_file}")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${resource_path}")
  file(READ "${resource_path}" resource_hex HEX)
  file(SIZE "${resource_path}" resource_size)
  string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1, " resource_bytes "${resource_hex}")
  configure_file(cmake/embedded_assets.cpp.in "generated/${resource_name}.cpp" @ONLY)
  target_sources(corncob_core PRIVATE "${PROJECT_BINARY_DIR}/generated/${resource_name}.cpp")
endfunction()

add_library(corncob_core STATIC
  src/graphics/band_workers.cpp
  src/graphics/band_workers.h
  src/graphics/chase_hud.cpp
  src/graphics/chase_hud.h
  src/graphics/depth_raster.cpp
  src/resources/documentation.cpp
  src/game/preferences.cpp
  src/game/actors.cpp
  src/game/actors.h
  src/game/vehicle.cpp
  src/game/vehicle.h
  src/game/joystick.cpp
  src/game/joystick.h
  src/game/key_input.cpp
  src/game/key_input.h
  src/game/menu_pointer.cpp
  src/game/menu_pointer.h
  src/game/menu_touch.cpp
  src/game/menu_touch.h
  src/game/vision.cpp
  src/game/vision.h
  src/game/combat.cpp
  src/game/combat.h
  src/game/tower_briefing.cpp
  src/game/tower_briefing.h
  src/game/front_end.cpp
  src/game/front_end_menus.cpp
  src/game/front_end_home.cpp
  src/game/front_end_flight.cpp
  src/game/front_end_ground.cpp
  src/game/front_end_missions.cpp
  src/resources/airfield_survey.cpp
  src/resources/airfield_survey.h
  src/resources/survey_types.h
  src/game/report_format.h
  src/game/front_end.h
  src/game/campaign.cpp
  src/game/campaign.h
  src/platform/storage.cpp
  src/platform/storage.h
  src/game/high_scores.cpp
  src/game/high_scores.h
  src/game/pilots.cpp
  src/game/pilots.h
  src/game/statistics.cpp
  src/game/statistics.h
  src/game/frame_clock.h
  src/game/sortie_clock.cpp
  src/game/portal.cpp
  src/game/rocket.cpp
  src/game/parked_aircraft.cpp
  src/game/parked_aircraft.h
  src/game/scenery.cpp
  src/game/scenery.h
  src/game/slalom.cpp
  src/game/slalom.h
  src/game/session.cpp
  src/game/session_duel.cpp
  src/game/dogfight.cpp
  src/game/session_elapsed.cpp
  src/game/session_errands.cpp
  src/game/split_screen.cpp
  src/game/two_players.cpp
  src/game/session.h
  src/game/flight_scene.cpp
  src/game/flight_scene.h
  src/game/recorded_flight.cpp
  src/game/mission_builder.cpp
  src/game/map_view.cpp
  src/game/map_view.h
  src/game/pilot_motion.cpp
  src/game/pilot_motion.h
  src/flight/aircraft.cpp
  src/flight/continuous.cpp
  src/flight/aircraft.h
  src/flight/damage.cpp
  src/flight/damage.h
  src/flight/controls.cpp
  src/flight/controls.h
  src/flight/landing.cpp
  src/flight/landing.h
  src/graphics/instruments.cpp
  src/graphics/instruments.h
  src/graphics/homing.cpp
  src/graphics/homing.h
  src/graphics/raster.cpp
  src/graphics/raster.h
  src/graphics/radar.cpp
  src/graphics/radar.h
  src/graphics/runway_detail.cpp
  src/graphics/runway_detail.h
  src/graphics/map_projection.cpp
  src/graphics/map_projection.h
  src/graphics/clouds.cpp
  src/graphics/clouds.h
  src/graphics/screens.cpp
  src/graphics/screens.h
  src/graphics/snowfall.cpp
  src/graphics/snowfall.h
  src/graphics/strollers.cpp
  src/graphics/strollers.h
  src/graphics/time_of_day.cpp
  src/graphics/time_of_day.h
  src/graphics/control_surfaces.cpp
  src/graphics/control_surfaces.h
  src/graphics/prop_vapour.cpp
  src/graphics/prop_vapour.h
  src/graphics/dust_smoke.cpp
  src/graphics/dust_smoke.h
  src/graphics/full_colour.cpp
  src/graphics/full_colour.h
  src/graphics/ground_detail.cpp
  src/graphics/ground_texture.cpp
  src/graphics/ground_texture.h
  src/graphics/ground_detail.h
  src/graphics/living_people.cpp
  src/graphics/living_people.h
  src/graphics/ground_shadow.cpp
  src/graphics/ground_shadow.h
  src/graphics/scene.cpp
  src/graphics/scene.h
  src/graphics/sharp_instruments.cpp
  src/graphics/sharp_instruments.h
  src/graphics/stroke_lettering.cpp
  src/graphics/stroke_lettering.h
  src/graphics/view_drawing.cpp
  src/graphics/view_drawing.h
  src/graphics/world_backend.h
  src/graphics/title_sequence.cpp
  src/graphics/title_sequence.h
  src/graphics/space_sequence.cpp
  src/graphics/space_sequence.h
  src/maths/fixed.cpp
  src/maths/fixed.h
  src/render/framebuffer.cpp
  src/render/framebuffer.h
  src/render/frame_timing.cpp
  src/render/frame_timing.h
  src/render/video_mode.h
  src/render/palette.cpp
  src/render/palette.h
  src/resources/assets.h
  src/resources/collection.cpp
  src/resources/collection.h
  src/resources/radio_messages.cpp
  src/resources/radio_messages.h
  src/graphics/menu_canvas.cpp
  src/graphics/menu_canvas.h
  src/graphics/page_canvas.cpp
  src/graphics/page_canvas.h
  src/graphics/interface.cpp
  src/graphics/interface.h
  src/graphics/frame_time_overlay.cpp
  src/graphics/frame_time_overlay.h
  src/resources/geometry_bank.cpp
  src/resources/geometry_bank.h
  src/resources/model_text.cpp
  src/resources/model_text.h
  src/resources/replacement_models.cpp
  src/resources/replacement_models.h
  src/resources/world_scenery.cpp
  src/resources/world_scenery.h
  src/resources/source_models.h
  src/resources/particle_animation.cpp
  src/resources/particle_animation.h
  src/resources/model_animation.cpp
  src/resources/model_animation.h
  src/world/motion.cpp
  src/world/motion.h
  src/world/training.cpp
  src/world/training.h
  src/world/airfields.cpp
  src/world/errands.cpp
  src/world/saucer_posts.cpp
  src/world/theatre_catalog.cpp
  src/world/world.cpp
  src/world/world.h
  src/resources/cockpit_mask.cpp
  src/resources/cockpit_mask.h
)
configure_first_party(corncob_core)
# The 3D view draws bands of rows on several threads.
target_link_libraries(corncob_core PUBLIC Threads::Threads)
target_include_directories(corncob_core SYSTEM PUBLIC "${PROJECT_SOURCE_DIR}")
target_compile_definitions(corncob_core PUBLIC VECTORSTORM_NO_BOOST)
embed_resource(documentation "documentation.dat")
embed_resource(front_end front_end.dat)
embed_resource(other_worlds other_worlds.dat)
embed_resource(cockpit cockpit.img)
embed_resource(title_music music/destiny3.ogg)
embed_resource(riding_music music/ridingt.ogg)
embed_resource(dreams_music music/dreamso2.ogg)
embed_resource(voyage_music music/other_worlds/voyage3.ogg)
embed_resource(heavens_music music/other_worlds/heavens.ogg)
embed_resource(daybreak_music music/other_worlds/daybreak.ogg)
embed_resource(engine_data engine.dat)
embed_resource(white_sands white_sands.cct)
embed_resource(morning morning.cct)
embed_resource(dusk dusk.cct)
embed_resource(wasteland wasteland.cct)
embed_resource(white_sands_briefing white_sands.twr)
embed_resource(morning_briefing morning.twr)
embed_resource(dusk_briefing dusk.twr)
embed_resource(wasteland_briefing wasteland.twr)
# Replacement models made for the fork, drawn by the GPU renderer: see docs/replacement-models.md.
embed_resource(control_tower_model models/control_tower.model)
embed_resource(aircraft_model models/aircraft.model)
embed_resource(generator_orb_model models/generator_orb.model)
embed_resource(radar_dish_model models/radar_dish.model)
embed_resource(radar_base_model models/radar_base.model)
embed_resource(platform_model models/platform.model)
embed_resource(survey_marker_model models/survey_marker.model)
embed_resource(tower_doorway_model models/tower_doorway.model)
embed_resource(experimental_aircraft_model models/experimental_aircraft.model)
embed_resource(rescue_van_model models/rescue_van.model)
# COBWORKS, GEN-94's store, made for the fork by tools/make_cobworks.py: see docs/cobworks.
embed_resource(cobworks_world worlds/cobworks/cobworks.cct)
embed_resource(cobworks_briefing worlds/cobworks/cobworks.twr)
embed_resource(cobworks_scenery worlds/cobworks/cobworks.scenery)
embed_resource(cobworks_alien_model worlds/cobworks/alien.model)
embed_resource(cobworks_vacuum_model worlds/cobworks/vacuum.model)
# Stanfrost Shopping Center, GEN-245's mall at Christmas, made for the fork by tools/make_snowmall.py: see docs/snowmall.
embed_resource(snowmall_world worlds/snowmall/snowmall.cct)
embed_resource(snowmall_briefing worlds/snowmall/snowmall.twr)
embed_resource(snowmall_scenery worlds/snowmall/snowmall.scenery)
embed_resource(snowmall_present_model worlds/snowmall/present.model)
embed_resource(snowmall_parked_saucer_model worlds/snowmall/parked_saucer.model)


# The optional GPU world renderer loads OpenGL from whichever context it is given, so it links no GL library.
add_library(corncob_gpu STATIC
  src/gpu/covered_tiles.cpp
  src/gpu/covered_tiles.h
  src/gpu/gl_api.cpp
  src/gpu/gl_api.h
  src/gpu/gl_dialect.cpp
  src/gpu/gl_dialect.h
  src/gpu/view_geometry.cpp
  src/gpu/view_geometry.h
  src/gpu/frame_finisher.cpp
  src/gpu/frame_finisher.h
  src/gpu/world_renderer.cpp
  src/gpu/world_renderer.h
)
configure_first_party(corncob_gpu)
target_link_libraries(corncob_gpu PUBLIC corncob_core)
# The Metal renderer: the same geometry as the OpenGL renderer's, through the same shaders in Metal's language, which
# are embedded as text and compiled when the renderer is made.
if(CORNCOB_METAL)
  add_library(corncob_metal STATIC
    src/metal/chip_watch.cpp
    src/metal/chip_watch.h
    src/metal/metal_support.h
    src/metal/metal_support.mm
    src/metal/frame_finisher.mm
    src/metal/world_renderer.h
    src/metal/world_renderer.mm
    src/metal/world_shaders.metal
    src/metal/finisher_shaders.metal
  )
  # Compiled at run time from the embedded text, not by Xcode.
  set_source_files_properties(src/metal/world_shaders.metal src/metal/finisher_shaders.metal PROPERTIES HEADER_FILE_ONLY ON)
  foreach(shaders IN ITEMS world finisher)
    set(text_path "${PROJECT_SOURCE_DIR}/src/metal/${shaders}_shaders.metal")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${text_path}")
    file(READ "${text_path}" text_hex HEX)
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1, " text_bytes "${text_hex}")
    set(text_name "corncob_metal_${shaders}_shaders")
    configure_file(cmake/embedded_text.cpp.in "generated/${text_name}.cpp" @ONLY)
    target_sources(corncob_metal PRIVATE "${PROJECT_BINARY_DIR}/generated/${text_name}.cpp")
  endforeach()
  configure_first_party(corncob_metal)
  set_target_properties(corncob_metal PROPERTIES OBJCXX_STANDARD 26 OBJCXX_STANDARD_REQUIRED ON OBJCXX_EXTENSIONS OFF)
  # Automatic reference counting: Xcode takes it as a setting, other generators as the flag.
  target_compile_options(corncob_metal PRIVATE $<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>)
  set_target_properties(corncob_metal PROPERTIES XCODE_ATTRIBUTE_CLANG_ENABLE_OBJC_ARC YES)
  target_link_libraries(corncob_metal PUBLIC corncob_gpu "-framework Metal" "-framework Foundation")
endif()

# Headless contexts for captures and tests, where EGL is available.
if(CORNCOB_EGL_INCLUDE_DIR AND CORNCOB_EGL_LIBRARY)
  add_library(corncob_gpu_headless STATIC src/gpu/egl_context.cpp src/gpu/egl_context.h)
  configure_first_party(corncob_gpu_headless)
  target_include_directories(corncob_gpu_headless SYSTEM PRIVATE "${CORNCOB_EGL_INCLUDE_DIR}")
  target_link_libraries(corncob_gpu_headless PUBLIC corncob_gpu PRIVATE "${CORNCOB_EGL_LIBRARY}")
endif()

add_library(corncob_vorbis STATIC src/audio/vorbis.c)
target_include_directories(corncob_vorbis SYSTEM PUBLIC "${miniaudio_SOURCE_DIR}")
target_compile_options(corncob_vorbis PRIVATE $<$<C_COMPILER_ID:GNU,Clang,AppleClang>:-O2>)
add_library(corncob_audio STATIC src/audio/effects.cpp src/audio/effects.h src/audio/music.cpp src/audio/music.h src/audio/music_cue.h)
configure_first_party(corncob_audio)
target_link_libraries(corncob_audio PUBLIC corncob_core PRIVATE nuked_opl3 corncob_vorbis)

if(CORNCOB_IOS)
  add_subdirectory(ports/ios)
elseif(CORNCOB_ANDROID)
  add_subdirectory(ports/android)
else()
add_library(corncob_platform STATIC
  src/platform/window_mode.cpp
  src/platform/window_mode.h
  src/platform/joystick.cpp
  src/platform/joystick.h
  src/platform/physical_keys.cpp
  src/platform/physical_keys.h
  src/platform/audio_output.cpp
  src/platform/audio_output.h
  src/platform/framebuffer_presenter.cpp
  src/platform/framebuffer_presenter.h
  src/platform/gpu_context.cpp
  src/platform/gpu_context.h
)
target_link_libraries(corncob_platform
  PUBLIC corncob_core
  PUBLIC corncob_gpu
  PRIVATE glfw
  PRIVATE OpenGL::GL
  PRIVATE corncob_pcm
)
configure_first_party(corncob_platform)

add_executable(corncob src/main.cpp)
target_link_libraries(corncob
  PRIVATE corncob_platform
  PRIVATE corncob_audio
  PRIVATE glfw
  PRIVATE Boost::headers
  PRIVATE Boost::program_options
)
configure_first_party(corncob)

# The app icon, an original drawing made for the fork: see assets/README.md.
if(APPLE)
  # Corncob.app, which Finder and the Dock show with the icon.
  set(CORNCOB_BUNDLE_EXECUTABLE Corncob)
  configure_file(cmake/Info.plist.in "${PROJECT_BINARY_DIR}/generated/Info.plist" @ONLY)
  set(corncob_icon "${PROJECT_SOURCE_DIR}/assets/icon/Corncob.icns")
  set_source_files_properties("${corncob_icon}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
  target_sources(corncob PRIVATE "${corncob_icon}")
  set_target_properties(corncob PROPERTIES
    OUTPUT_NAME "${CORNCOB_BUNDLE_EXECUTABLE}"
    MACOSX_BUNDLE TRUE
    MACOSX_BUNDLE_INFO_PLIST "${PROJECT_BINARY_DIR}/generated/Info.plist"
  )
elseif(WIN32)
  # Explorer shows corncob.exe's first icon, and GLFW gives its windows the one named GLFW_ICON.
  set(corncob_icon "${PROJECT_SOURCE_DIR}/assets/icon/corncob.ico")
  file(CONFIGURE OUTPUT "${PROJECT_BINARY_DIR}/generated/corncob.rc" CONTENT "GLFW_ICON ICON \"${corncob_icon}\"\n")
  set_source_files_properties("${PROJECT_BINARY_DIR}/generated/corncob.rc" PROPERTIES OBJECT_DEPENDS "${corncob_icon}")
  target_sources(corncob PRIVATE "${PROJECT_BINARY_DIR}/generated/corncob.rc")
else()
  # A desktop entry and the hicolor theme's icons, under share/ beside the game.
  foreach(size IN ITEMS 16 32 48 64 128 256 512)
    install(FILES "assets/icon/corncob-icon-${size}.png" DESTINATION "share/icons/hicolor/${size}x${size}/apps"
      RENAME corncob.png COMPONENT Runtime)
  endforeach()
  install(FILES cmake/corncob.desktop DESTINATION share/applications COMPONENT Runtime)
endif()

install(TARGETS corncob RUNTIME DESTINATION . COMPONENT Runtime BUNDLE DESTINATION . COMPONENT Runtime)
endif() # CORNCOB_IOS, CORNCOB_ANDROID

if(BUILD_TESTING)
  function(corncob_check target test_name)
    add_executable(${target} "tests/${target}.cpp")
    configure_first_party(${target})
    target_include_directories(${target} PRIVATE "${PROJECT_SOURCE_DIR}")
    target_link_libraries(${target} PRIVATE corncob_core)
    add_test(NAME ${test_name} COMMAND ${target} ${ARGN})
  endfunction()

  corncob_check(resource_checks embedded_resources "${PROJECT_SOURCE_DIR}/tests/reference/legacy_world.bin")
  corncob_check(fixed_math_checks native_fixed_math "${PROJECT_SOURCE_DIR}/tests/reference/fixed_math.bin")
  corncob_check(raster_checks native_raster "${PROJECT_SOURCE_DIR}/tests/reference/lines.bin" "${PROJECT_SOURCE_DIR}/tests/reference/line_clipping.bin")
  corncob_check(timing_checks elapsed_timing elapsed)
  foreach(frame_time IN ITEMS 60fps jittered 144fps)
    add_test(NAME elapsed_timing_stall_edge_${frame_time} COMMAND timing_checks stall-edge ${frame_time})
  endforeach()
  corncob_check(frame_time_checks frame_time_log log)
  add_test(NAME frame_time_scene COMMAND frame_time_checks scene)
  corncob_check(chase_checks third_person_views)
  corncob_check(redux_checks redux_features "${PROJECT_BINARY_DIR}/redux-checks")
  corncob_check(scene_checks redux_theatre_rendering "${PROJECT_SOURCE_DIR}/tests/reference/scene_order.bin")
  corncob_check(frame_checks simulation_frame_order "${PROJECT_SOURCE_DIR}/tests/reference/frame_clock.bin")
  corncob_check(ground_checks native_ground_detail "${PROJECT_SOURCE_DIR}/tests/reference/ground.bin")
  corncob_check(flight_checks native_flight "${PROJECT_SOURCE_DIR}/tests/reference/flight.bin")
  corncob_check(control_checks native_controls "${PROJECT_SOURCE_DIR}/tests/reference/controls.bin")
  corncob_check(landing_checks native_landing "${PROJECT_SOURCE_DIR}/tests/reference/landing.bin" "${PROJECT_SOURCE_DIR}/tests/reference/landing_recovery.bin")
  corncob_check(recording_checks original_recorded_flights "${PROJECT_SOURCE_DIR}/tests/reference/recordings.txt")
  corncob_check(expansion_checks combined_campaigns "${PROJECT_BINARY_DIR}/expansion-checks")
  corncob_check(session_checks scripted_session)
  corncob_check(one_player_checks one_player_unchanged)
  corncob_check(left_aircraft_checks left_aircraft)
  corncob_check(two_player_checks two_players)
  corncob_check(player_weapons_checks player_weapons)
  corncob_check(player_hits_checks player_hits)
  corncob_check(dogfight_checks dogfight)
  corncob_check(split_screen_checks split_screen "${PROJECT_BINARY_DIR}/split-screen-checks")
  corncob_check(runway_detail_checks runway_detail "${PROJECT_BINARY_DIR}/runway-detail-checks")
  corncob_check(haze_checks haze "${PROJECT_BINARY_DIR}/haze-checks")
  corncob_check(sun_lighting_checks sun_lighting "${PROJECT_BINARY_DIR}/sun-lighting-checks")
  corncob_check(smooth_edges_checks smooth_edges "${PROJECT_BINARY_DIR}/smooth-edges-checks")
  corncob_check(polygon_fringe_checks polygon_fringe)
  corncob_check(hidden_fringe_checks hidden_fringes)
  target_link_libraries(hidden_fringe_checks PRIVATE corncob_gpu)
  corncob_check(glow_checks glow settings "${PROJECT_BINARY_DIR}/glow-checks")
  add_test(NAME glow_rendering COMMAND glow_checks rendering)
  add_test(NAME glow_simulation_even COMMAND glow_checks simulation even)
  add_test(NAME glow_simulation_odd COMMAND glow_checks simulation odd)
  corncob_check(render_thread_checks render_threads)
  corncob_check(backend_cockpit_checks backend_cockpit)
  corncob_check(living_people_checks living_people "${PROJECT_BINARY_DIR}/living-people-checks")
  corncob_check(replacement_model_checks replacement_models)
  corncob_check(world_scenery_checks world_scenery)
  corncob_check(screens_checks screens)
  corncob_check(snowmall_checks snowmall)
  corncob_check(strollers_checks strollers)
  corncob_check(forcefield_rule_checks forcefield_rules)
  corncob_check(saucer_posts_checks saucer_posts "${PROJECT_BINARY_DIR}/saucer-posts-checks" rules)
  foreach(part IN ITEMS visits stays stays_on fights)
    add_test(NAME saucer_posts_${part} COMMAND saucer_posts_checks "${PROJECT_BINARY_DIR}/saucer-posts-checks" ${part})
  endforeach()
  corncob_check(errands_checks errands "${PROJECT_BINARY_DIR}/errands-checks" rules)
  foreach(part IN ITEMS starts overlaps_away overlaps_beside presents fast saucer together)
    add_test(NAME errands_${part} COMMAND errands_checks "${PROJECT_BINARY_DIR}/errands-checks" ${part})
  endforeach()
  corncob_check(gl_dialect_checks gl_dialect)
  target_link_libraries(gl_dialect_checks PRIVATE corncob_gpu)
  corncob_check(gpu_checks gpu_renderer_settings settings "${PROJECT_BINARY_DIR}/gpu-checks")
  target_link_libraries(gpu_checks PRIVATE corncob_gpu)
  if(TARGET corncob_gpu_headless)
    target_link_libraries(gpu_checks PRIVATE corncob_gpu_headless)
    target_compile_definitions(gpu_checks PRIVATE CORNCOB_HEADLESS_GPU)
    add_executable(gpu_pictures tests/gpu_pictures.cpp)
    configure_first_party(gpu_pictures)
    target_link_libraries(gpu_pictures PRIVATE corncob_core corncob_gpu_headless)
  endif()
  # Skipped where no headless OpenGL 3.3 context can be made.
  add_test(NAME gpu_renderer COMMAND gpu_checks rendering "${PROJECT_BINARY_DIR}/gpu-checks")
  set_tests_properties(gpu_renderer PROPERTIES SKIP_RETURN_CODE 77)
  # The same on a phone's OpenGL: the newest ES there is, and, where the driver is Mesa's, as little as ES 3.0 must give.
  add_test(NAME gpu_renderer_es COMMAND gpu_checks rendering "${PROJECT_BINARY_DIR}/gpu-checks-es")
  add_test(NAME gpu_renderer_es_least COMMAND gpu_checks rendering "${PROJECT_BINARY_DIR}/gpu-checks-es-least")
  set_tests_properties(gpu_renderer_es gpu_renderer_es_least PROPERTIES SKIP_RETURN_CODE 77 ENVIRONMENT "CORNCOB_HEADLESS_GL=es")
  set_property(TEST gpu_renderer_es_least APPEND PROPERTY ENVIRONMENT "MESA_GLES_VERSION_OVERRIDE=3.0" "MESA_EXTENSION_OVERRIDE=-GL_EXT_float_blend")
  corncob_check(ground_shadow_checks aircraft_shadows "${PROJECT_BINARY_DIR}/aircraft-shadow-checks")
  corncob_check(chase_hud_checks chase_hud_settings settings "${PROJECT_BINARY_DIR}/chase-hud-checks")
  add_test(NAME chase_hud_rendering COMMAND chase_hud_checks rendering)
  add_test(NAME chase_hud_flight COMMAND chase_hud_checks flight)
  corncob_check(sharp_instruments_checks sharp_instrument_settings settings "${PROJECT_BINARY_DIR}/sharp-instrument-checks")
  add_test(NAME sharp_instrument_rendering COMMAND sharp_instruments_checks rendering)
  add_test(NAME sharp_instrument_flight COMMAND sharp_instruments_checks flight)
  corncob_check(clouds_checks cloud_settings settings "${PROJECT_BINARY_DIR}/cloud-checks")
  add_test(NAME cloud_field COMMAND clouds_checks field)
  add_test(NAME cloud_cpu_renderer COMMAND clouds_checks cpu)
  target_link_libraries(clouds_checks PRIVATE corncob_gpu)
  if(TARGET corncob_gpu_headless)
    target_link_libraries(clouds_checks PRIVATE corncob_gpu_headless)
    target_compile_definitions(clouds_checks PRIVATE CORNCOB_HEADLESS_GPU)
  endif()
  # Skipped where no headless OpenGL 3.3 context can be made.
  add_test(NAME cloud_gpu_renderer COMMAND clouds_checks gpu)
  set_tests_properties(cloud_gpu_renderer PROPERTIES SKIP_RETURN_CODE 77)
  corncob_check(time_of_day_checks time_of_day_settings settings "${PROJECT_BINARY_DIR}/time-of-day-checks")
  add_test(NAME time_of_day_tones COMMAND time_of_day_checks tones)
  add_test(NAME time_of_day_cpu_renderer COMMAND time_of_day_checks cpu)
  target_link_libraries(time_of_day_checks PRIVATE corncob_gpu)
  if(TARGET corncob_gpu_headless)
    target_link_libraries(time_of_day_checks PRIVATE corncob_gpu_headless)
    target_compile_definitions(time_of_day_checks PRIVATE CORNCOB_HEADLESS_GPU)
  endif()
  # Skipped where no headless OpenGL 3.3 context can be made.
  add_test(NAME time_of_day_gpu_renderer COMMAND time_of_day_checks gpu)
  set_tests_properties(time_of_day_gpu_renderer PROPERTIES SKIP_RETURN_CODE 77)
  corncob_check(prop_vapour_checks prop_vapour_settings settings "${PROJECT_BINARY_DIR}/prop-vapour-checks")
  add_test(NAME prop_vapour_flight COMMAND prop_vapour_checks flight)
  add_test(NAME prop_vapour_cpu_renderer COMMAND prop_vapour_checks cpu)
  target_link_libraries(prop_vapour_checks PRIVATE corncob_gpu)
  if(TARGET corncob_gpu_headless)
    target_link_libraries(prop_vapour_checks PRIVATE corncob_gpu_headless)
    target_compile_definitions(prop_vapour_checks PRIVATE CORNCOB_HEADLESS_GPU)
  endif()
  # Skipped where no headless OpenGL 3.3 context can be made.
  add_test(NAME prop_vapour_gpu_renderer COMMAND prop_vapour_checks gpu)
  set_tests_properties(prop_vapour_gpu_renderer PROPERTIES SKIP_RETURN_CODE 77)
  corncob_check(dust_smoke_checks dust_smoke_settings settings "${PROJECT_BINARY_DIR}/dust-smoke-checks")
  add_test(NAME dust_smoke_field COMMAND dust_smoke_checks field)
  add_test(NAME dust_smoke_cpu_renderer COMMAND dust_smoke_checks cpu)
  target_link_libraries(dust_smoke_checks PRIVATE corncob_gpu)
  if(TARGET corncob_gpu_headless)
    target_link_libraries(dust_smoke_checks PRIVATE corncob_gpu_headless)
    target_compile_definitions(dust_smoke_checks PRIVATE CORNCOB_HEADLESS_GPU)
  endif()
  # Skipped where no headless OpenGL 3.3 context can be made.
  add_test(NAME dust_smoke_gpu_renderer COMMAND dust_smoke_checks gpu)
  set_tests_properties(dust_smoke_gpu_renderer PROPERTIES SKIP_RETURN_CODE 77)
  corncob_check(ground_texture_checks ground_texture_settings settings "${PROJECT_BINARY_DIR}/ground-texture-checks")
  add_test(NAME ground_texture_kinds COMMAND ground_texture_checks kinds)
  add_test(NAME ground_texture_cpu_renderer COMMAND ground_texture_checks cpu)
  target_link_libraries(ground_texture_checks PRIVATE corncob_gpu)
  if(TARGET corncob_gpu_headless)
    target_link_libraries(ground_texture_checks PRIVATE corncob_gpu_headless)
    target_compile_definitions(ground_texture_checks PRIVATE CORNCOB_HEADLESS_GPU)
  endif()
  # Skipped where no headless OpenGL 3.3 context can be made.
  add_test(NAME ground_texture_gpu_renderer COMMAND ground_texture_checks gpu)
  set_tests_properties(ground_texture_gpu_renderer PROPERTIES SKIP_RETURN_CODE 77)
  corncob_check(motion_checks native_motion "${PROJECT_SOURCE_DIR}/tests/reference/motion.bin")
  corncob_check(collision_checks native_collisions "${PROJECT_SOURCE_DIR}/tests/reference/collision.bin")
  corncob_check(combat_checks scripted_combat)
  corncob_check(sustained_fire_checks sustained_fire "${PROJECT_BINARY_DIR}/sustained-fire-checks")
  corncob_check(damage_checks native_damage "${PROJECT_SOURCE_DIR}/tests/reference/damage.bin")
  corncob_check(actor_checks native_actors "${PROJECT_SOURCE_DIR}/tests/reference/actors.bin")
  corncob_check(scenario_checks scripted_scenarios)
  corncob_check(interface_checks native_interface "${PROJECT_BINARY_DIR}/interface-checks")
  corncob_check(campaign_interface_checks campaign_interface "${PROJECT_SOURCE_DIR}/tests/reference/campaign_menus.txt" "${PROJECT_BINARY_DIR}/campaign-interface-checks")
  corncob_check(airfield_checks native_airfield_survey "${PROJECT_SOURCE_DIR}/tests/reference/airfield.bin")
  corncob_check(tower_checks native_tower_briefings "${PROJECT_BINARY_DIR}/tower-checks")
  corncob_check(menu_checks native_menu_pixels "${PROJECT_SOURCE_DIR}/tests/reference/menus.txt" "${PROJECT_BINARY_DIR}/menu-checks")
  # In parts beside each other, as a Debug build on a slow computer takes long to draw every page for every tap.
  corncob_check(menu_touch_checks menu_taps "${PROJECT_BINARY_DIR}/menu-taps/menu-touch-checks" pages)
  foreach(part IN ITEMS originals moves)
    add_test(NAME menu_taps_${part} COMMAND menu_touch_checks "${PROJECT_BINARY_DIR}/menu-taps-${part}/menu-touch-checks" ${part})
  endforeach()
  corncob_check(mission_checks missions "${PROJECT_BINARY_DIR}/mission-checks")
  corncob_check(score_checks native_score "${PROJECT_SOURCE_DIR}/tests/reference/score.bin")
  corncob_check(pilot_checks native_pilots "${PROJECT_SOURCE_DIR}/tests/reference/pilots.bin")
  corncob_check(career_review_checks native_career_review "${PROJECT_SOURCE_DIR}/tests/reference/career_review.bin")
  add_test(NAME native_other_worlds_career_review COMMAND career_review_checks "${PROJECT_SOURCE_DIR}/tests/reference/other_worlds_career_review.bin" other_worlds)
  corncob_check(campaign_checks persistent_campaign "${PROJECT_BINARY_DIR}/campaign-checks" "${PROJECT_SOURCE_DIR}/tests/reference")
  corncob_check(slalom_checks source_slalom_and_graphics)
  corncob_check(training_checks native_training "${PROJECT_SOURCE_DIR}/tests/reference/training.bin")
  corncob_check(debris_checks native_debris "${PROJECT_SOURCE_DIR}/tests/reference/debris.bin")
  corncob_check(autopilot_checks native_autopilot "${PROJECT_SOURCE_DIR}/tests/reference/autopilot.bin")
  corncob_check(volume_checks audio_volumes)
  target_link_libraries(volume_checks PRIVATE corncob_audio)
  corncob_check(music_checks embedded_music)
  target_link_libraries(music_checks PRIVATE corncob_audio corncob_vorbis)
  corncob_check(audio_checks native_sound "${PROJECT_SOURCE_DIR}/tests/reference/audio.bin")
  corncob_check(high_score_checks native_high_scores "${PROJECT_SOURCE_DIR}/tests/reference")
  corncob_check(space_checks native_ending "${PROJECT_SOURCE_DIR}/tests/reference/space.bin")
  corncob_check(particle_checks native_particles "${PROJECT_SOURCE_DIR}/tests/reference/particles.bin")
  corncob_check(model_animation_checks native_model_animation "${PROJECT_SOURCE_DIR}/tests/reference/model_animation.bin")
  corncob_check(radar_checks native_radar "${PROJECT_SOURCE_DIR}/tests/reference/radar.bin")
  corncob_check(map_checks native_map "${PROJECT_SOURCE_DIR}/tests/reference/map.bin")
  corncob_check(person_checks native_person "${PROJECT_SOURCE_DIR}/tests/reference/person.bin" "${PROJECT_SOURCE_DIR}/tests/reference/walking.bin")
  corncob_check(saucer_checks native_saucers "${PROJECT_SOURCE_DIR}/tests/reference/saucers.bin")
  corncob_check(threat_checks native_threats "${PROJECT_SOURCE_DIR}/tests/reference/threats.bin")
  corncob_check(endurance_checks sustained_gameplay)
  add_test(NAME elapsed_sustained_gameplay COMMAND endurance_checks --elapsed)
  corncob_check(joystick_checks native_joystick "${PROJECT_SOURCE_DIR}/tests/reference/joystick.bin")
  # The iOS game's tilt to fly, in plain C, and the turn of the screen it is measured on, built and checked on every platform.
  corncob_check(tilt_checks ios_tilt)
  target_sources(tilt_checks PRIVATE ports/ios/src/made_up_tilt.cpp ports/ios/src/made_up_tilt.h ports/ios/src/screen_turn.cpp ports/ios/src/screen_turn.h
    ports/ios/src/tilt.c ports/ios/src/tilt.h ports/ios/src/tilt_centre.cpp ports/ios/src/tilt_centre.h ports/ios/src/walking_steering.cpp ports/ios/src/walking_steering.h tests/tilt_neither_landscape.c)
  # As the app builds it: no fused multiply-adds, which its spec assumes.
  set_source_files_properties(ports/ios/src/tilt.c PROPERTIES COMPILE_OPTIONS -ffp-contract=off)
  # The iOS menus' buttons that change a setting: where they are, and which touches count.
  corncob_check(menu_settings_checks ios_menu_settings "${PROJECT_BINARY_DIR}/menu-settings-checks" buttons)
  # Their pages on every screen, in parts beside it for the same reason as the menus' taps.
  foreach(part IN ITEMS ground flight)
    add_test(NAME ios_menu_pages_${part} COMMAND menu_settings_checks "${PROJECT_BINARY_DIR}/menu-pages-${part}" ${part})
  endforeach()
  target_sources(menu_settings_checks PRIVATE ports/ios/src/flight_controls.cpp ports/ios/src/menu_settings.cpp ports/ios/src/menu_settings.h ports/ios/src/pad.cpp ports/ios/src/pad_words.cpp
    ports/ios/src/pad_words.h)
  # The iOS game's controls at the thumbs in flight: how they are dragged, and where they are on each screen.
  corncob_check(flight_controls_checks ios_flight_controls)
  target_sources(flight_controls_checks PRIVATE ports/ios/src/flight_controls.cpp ports/ios/src/flight_controls.h)
  set_source_files_properties(ports/ios/src/flight_controls.cpp PROPERTIES COMPILE_OPTIONS -ffp-contract=off)
  # The buttons over the iOS game and a game controller: where each is, and what a finger or a press on it does.
  corncob_check(pad_checks ios_pad)
  target_sources(pad_checks PRIVATE ports/ios/src/controller.cpp ports/ios/src/controller.h ports/ios/src/flight_controls.cpp ports/ios/src/flight_controls.h
    ports/ios/src/menu_settings.cpp ports/ios/src/menu_settings.h ports/ios/src/pad.cpp ports/ios/src/pad.h ports/ios/src/touch_game.h ports/ios/src/launch_options.h
    ports/ios/src/tilt.h ports/ios/src/walking_steering.h ports/ios/src/weapon_outline.cpp ports/ios/src/weapon_outline.h)
  set_source_files_properties(ports/ios/src/pad.cpp PROPERTIES COMPILE_OPTIONS -ffp-contract=off)
  # The Android app's own parts that are plain C++: its keys, its controllers, its threads, and how the buttons are drawn.
  corncob_check(android_checks android_parts)
  target_sources(android_checks PRIVATE ports/android/src/android_keys.cpp ports/android/src/android_keys.h ports/android/src/gamepad.cpp ports/android/src/gamepad.h
    ports/android/src/line_buffer.h ports/android/src/pad_drawing.cpp ports/android/src/pad_drawing.h ports/ios/src/controller.h ports/ios/src/flight_controls.cpp ports/ios/src/menu_settings.cpp
    ports/ios/src/pad.cpp ports/ios/src/round_buttons.h ports/ios/src/weapon_outline.cpp ports/android/src/frame_queue.cpp ports/android/src/frame_queue.h
    ports/android/src/scene_gate.cpp ports/android/src/scene_gate.h
    ports/android/src/game_thread.cpp ports/android/src/game_thread.h ports/android/src/pad_record.cpp ports/android/src/pad_record.h
    ports/android/src/side_thread.cpp ports/android/src/side_thread.h)
  target_include_directories(android_checks PRIVATE ports/ios/src)
  target_link_libraries(android_checks PRIVATE Threads::Threads)
  # And what its sensors and its display tell the shared app: Aristotle's spec for ports/android/src, tried.
  corncob_check(android_facts_checks android_facts)
  set(android_facts ports/android/src/device_motion.cpp ports/android/src/frame_pacer.cpp ports/android/src/screen_area.cpp)
  target_sources(android_facts_checks PRIVATE ${android_facts} ports/android/src/device_motion.h ports/android/src/exact_sums.h ports/android/src/frame_pacer.h
    ports/android/src/screen_area.h ports/ios/src/screen_turn.cpp ports/ios/src/tilt.c ports/ios/src/tilt_centre.cpp)
  target_include_directories(android_facts_checks PRIVATE ports/ios/src)
  set_source_files_properties(${android_facts} ports/ios/src/tilt.c PROPERTIES COMPILE_OPTIONS -ffp-contract=off)
  # The phones' whole app, with the real game drawn by the processor, on a phone that is made up, with
  # tests/no_renderer/port_renderer.h in place of ports/ios/include/port_renderer.h and its Metal, or of Android's, which is
  # ports/android/include/port_renderer.h . Where there is POSIX, as
  # its sessions' record needs.
  if(NOT WIN32)
    corncob_check(phone_app_checks ios_phone_app "${PROJECT_BINARY_DIR}/phone-app-checks" app "${PROJECT_SOURCE_DIR}/ports/ios")
    target_sources(phone_app_checks PRIVATE ports/ios/src/controller.cpp ports/ios/src/flight_controls.cpp ports/ios/src/launch_options.cpp ports/ios/src/made_up_tilt.cpp
      ports/ios/src/menu_settings.cpp ports/ios/src/pad.cpp ports/ios/src/pad_words.cpp ports/ios/src/phone_app.cpp ports/ios/src/phone_app.h ports/ios/src/screen_turn.cpp ports/ios/src/telemetry.cpp
      ports/ios/src/tilt.c ports/ios/src/tilt_centre.cpp ports/ios/src/touch_game.cpp ports/ios/src/walking_steering.cpp src/metal/chip_watch.cpp
      ports/android/src/fingers.cpp ports/android/src/fingers.h tests/no_renderer/port_renderer.h)
    set_source_files_properties(ports/ios/src/tilt.c PROPERTIES COMPILE_OPTIONS -ffp-contract=off)
    target_include_directories(phone_app_checks PRIVATE ports/ios/src tests/no_renderer)
    # What a mission on foot says, with the touch buttons and without: apart, as the app's own checks take long enough in Debug.
    add_test(NAME ios_phone_app_mission COMMAND phone_app_checks "${PROJECT_BINARY_DIR}/phone-app-checks" mission "${PROJECT_SOURCE_DIR}/ports/ios")
    # Fingers as Android tells of them, on the pages that the simulator's finger walks through as well.
    add_test(NAME android_fingers COMMAND phone_app_checks "${PROJECT_BINARY_DIR}/phone-app-checks" fingers "${PROJECT_SOURCE_DIR}/ports/ios")
    # The walking hand, whose tilt does nothing on foot, on a screen each way up and each way mounted.
    foreach(mounted IN ITEMS right left turned turned-over)
      add_test(NAME ios_phone_app_walk_${mounted} COMMAND phone_app_checks "${PROJECT_BINARY_DIR}/phone-app-checks" ${mounted})
    endforeach()
    target_link_libraries(phone_app_checks PRIVATE corncob_audio corncob_pcm Threads::Threads ${CMAKE_DL_LIBS})
  endif()
  # The iOS game's record of a play session, in C++ and POSIX, checked where there is POSIX; and its reader, on a session
  # the check leaves, where there is Python.
  if(NOT WIN32)
    corncob_check(telemetry_checks ios_telemetry "${PROJECT_BINARY_DIR}/telemetry-checks")
    target_sources(telemetry_checks PRIVATE ports/ios/src/outbox.cpp ports/ios/src/outbox.h ports/ios/src/telemetry.cpp ports/ios/src/telemetry.h)
    target_link_libraries(telemetry_checks PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
    set_tests_properties(ios_telemetry PROPERTIES FIXTURES_SETUP telemetry_session)
    find_package(Python3 COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
      add_test(NAME ios_telemetry_reader COMMAND Python3::Interpreter "${PROJECT_SOURCE_DIR}/ports/ios/read-telemetry.py" --strict
               "${PROJECT_BINARY_DIR}/telemetry-checks/recorder/session-20261223-042640.log" --csv "${PROJECT_BINARY_DIR}/telemetry-checks/csv")
      # The parts of one play, given in the wrong order.
      add_test(NAME ios_telemetry_reader_parts COMMAND Python3::Interpreter "${PROJECT_SOURCE_DIR}/ports/ios/read-telemetry.py" --strict
               "${PROJECT_BINARY_DIR}/telemetry-checks/parts/session-20261223-042840.log" "${PROJECT_BINARY_DIR}/telemetry-checks/parts/session-20261223-042740.log")
      set_tests_properties(ios_telemetry_reader ios_telemetry_reader_parts PROPERTIES FIXTURES_REQUIRED telemetry_session)
      # With no exit status to go by then, a failure is told by what it says. A semicolon would part the expression in
      # two, of which one would do, so a dot is in place of each.
      set_tests_properties(ios_telemetry_reader PROPERTIES PASS_REGULAR_EXPRESSION
                           "throttle slid 2 times, 0 up and 2 down, by 39% of its travel at a time. touched 3 times, 2.8 s in all\n  brakes pulled 1 times, 1.2 s in all, the longest 1.2 s. steering with them 1 times\n  rudder slid 1 times, 50% of the way over at a time, at full 0 times. touched 2 times, 0.9 s in all\n  stick held 2 times, 2.5 s in all: forward 2.0 s, back 0.0 s, left 0.2 s, right 0.0 s\n  the picture dragged 1 times, 1.5 s in all, by 20 degrees left, 68 degrees right, 0 degrees up, 10 degrees down\n  never used: gun\n.*a finger's drags turned the pilot 88 degrees and the view 10 up and down\n.*the tilt began to turn the pilot 2 times to the left and 2 to the right, 2 of them within a second of a turn to the other side\n"
                           FAIL_REGULAR_EXPRESSION "FAILED:")
      set_tests_properties(ios_telemetry_reader_parts PROPERTIES PASS_REGULAR_EXPRESSION "long, ended\n  parts 1, 2 of the play that began as session-20261223-042740\n.*the tilt began to turn the pilot 1 times to the left and 1 to the right, 0 of them within a second of a turn to the other side\n.*counted in the context it left in, but for the time between parts\n"
                           FAIL_REGULAR_EXPRESSION "FAILED:")
    endif()
    # What takes the sessions the app sends, which runs on Linux.
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND Python3_VERSION VERSION_GREATER_EQUAL 3.11)
      add_test(NAME ios_session_receiver COMMAND Python3::Interpreter "${PROJECT_SOURCE_DIR}/tests/session_receiver_checks.py")
    endif()
  endif()
  # How long the iOS game waits for the graphics chip, and what it does when that isn't enough.
  corncob_check(chip_watch_checks ios_chip_watch)
  target_sources(chip_watch_checks PRIVATE src/metal/chip_watch.cpp src/metal/chip_watch.h)
  corncob_check(vehicle_checks native_vehicles "${PROJECT_SOURCE_DIR}/tests/reference/vehicles.bin")
  corncob_check(sortie_clock_checks native_sortie_clock "${PROJECT_SOURCE_DIR}/tests/reference/sortie_clock.bin")
  corncob_check(portal_checks native_portals "${PROJECT_SOURCE_DIR}/tests/reference/portals.bin")
  corncob_check(rocket_checks native_rocket "${PROJECT_SOURCE_DIR}/tests/reference/rocket.bin")
  corncob_check(button_checks native_cockpit_buttons "${PROJECT_SOURCE_DIR}/tests/reference/buttons.bin" "${PROJECT_SOURCE_DIR}/tests/reference/gunsight.bin")
  corncob_check(mortar_checks native_mortars "${PROJECT_SOURCE_DIR}/tests/reference/mortars.bin")
  corncob_check(orb_checks local_orb_objectives "${PROJECT_SOURCE_DIR}/tests/reference/orbs.bin")
  corncob_check(launcher_checks continuous_launchers "${PROJECT_SOURCE_DIR}/tests/reference/launchers.bin")
  corncob_check(title_checks native_title "${PROJECT_SOURCE_DIR}/tests/reference/title.bin")
  corncob_check(vision_checks native_visual_feedback "${PROJECT_SOURCE_DIR}/tests/reference/vision.bin")
  corncob_check(parking_checks native_parked_aircraft "${PROJECT_SOURCE_DIR}/tests/reference/parking.bin")
  corncob_check(shard_checks native_shards "${PROJECT_SOURCE_DIR}/tests/reference/shards.bin")
  corncob_check(impact_checks native_impacts "${PROJECT_SOURCE_DIR}/tests/reference/impacts.bin")
  corncob_check(scenery_checks native_scenery "${PROJECT_SOURCE_DIR}/tests/reference/scenery.bin")
  corncob_check(proximity_checks nearest_actor_proximity "${PROJECT_SOURCE_DIR}/tests/reference/proximity.bin")
  corncob_check(soundscape_checks native_soundscape "${PROJECT_SOURCE_DIR}/tests/reference/soundscape.bin")
  target_link_libraries(audio_checks PRIVATE corncob_audio)
  target_link_libraries(soundscape_checks PRIVATE corncob_audio)
endif()

# The Metal renderer's and the iOS screen's waits, on a Mac's graphics chip kept from finishing its work: run by hand, or by CI.
if(CORNCOB_METAL AND NOT CMAKE_SYSTEM_NAME STREQUAL "iOS")
  add_executable(metal_wait_checks EXCLUDE_FROM_ALL tests/metal_wait_checks.mm ports/ios/src/metal_presenter.h ports/ios/src/metal_presenter.mm)
  configure_first_party(metal_wait_checks)
  set_target_properties(metal_wait_checks PROPERTIES OBJCXX_STANDARD 26 OBJCXX_STANDARD_REQUIRED ON OBJCXX_EXTENSIONS OFF)
  target_compile_options(metal_wait_checks PRIVATE $<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>)
  target_include_directories(metal_wait_checks PRIVATE "${PROJECT_SOURCE_DIR}" ports/ios/src)
  target_link_libraries(metal_wait_checks PRIVATE corncob_core corncob_metal "-framework CoreGraphics" "-framework Foundation" "-framework QuartzCore")
endif()

# Opt-in screenshot director using the real simulation and renderer; never installed.
option(CORNCOB_BUILD_CAPTURE "Build the debug-only headless scene capture tool" OFF)
if(CORNCOB_BUILD_CAPTURE)
  if(NOT CMAKE_CONFIGURATION_TYPES AND NOT CMAKE_BUILD_TYPE MATCHES "^(Debug|RelWithDebInfo)$")
    message(FATAL_ERROR "CORNCOB_BUILD_CAPTURE requires Debug or RelWithDebInfo")
  endif()
  find_package(PNG REQUIRED)
  add_executable(corncob_capture EXCLUDE_FROM_ALL tools/capture_scene.cpp)
  configure_first_party(corncob_capture)
  target_link_libraries(corncob_capture PRIVATE corncob_core Boost::program_options PNG::PNG)
  if(TARGET corncob_gpu_headless)
    target_link_libraries(corncob_capture PRIVATE corncob_gpu_headless)
    target_compile_definitions(corncob_capture PRIVATE CORNCOB_HEADLESS_GPU)
  elseif(TARGET corncob_metal)
    target_link_libraries(corncob_capture PRIVATE corncob_metal)
    target_compile_definitions(corncob_capture PRIVATE CORNCOB_METAL_CAPTURE)
  endif()
endif()
