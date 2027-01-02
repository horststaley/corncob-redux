# Corncob Redux for iPhone and iPad, from the game's own sources: configured by the top-level CMakeLists.txt when
# CMAKE_SYSTEM_NAME is iOS, with the Xcode generator. See README.md here.

set(CORNCOB_IOS_BUNDLE_ID "com.corncobredux.game" CACHE STRING "The app's bundle identifier; with a free Apple ID, one of your own")
set(CORNCOB_IOS_TEAM "" CACHE STRING "The Apple development team that signs the app; empty builds it unsigned")
set(CORNCOB_IOS_BUILD_NUMBER "1" CACHE STRING "The build number, which each TestFlight upload must raise")

# Private: never in the repository, a public log or an artifact, and so not said even when it is wrong. A name in a
# tailnet alone, which receiver-address-search.sh would find there.
set(CORNCOB_IOS_RECEIVER "" CACHE STRING "The address play sessions are sent to, as tools/session-receiver has it; empty sends nothing")
string(STRIP "${CORNCOB_IOS_RECEIVER}" receiver)
if(NOT receiver STREQUAL "" AND (NOT receiver MATCHES "^https://[A-Za-z0-9-]+([.][A-Za-z0-9-]+)+[.]ts[.]net(:([1-9][0-9]*))?/?$" OR CMAKE_MATCH_3 GREATER 65535))
  message(FATAL_ERROR "CORNCOB_IOS_RECEIVER is not an address such as https://receiver.example.ts.net:8147")
endif()

add_executable(corncob_ios MACOSX_BUNDLE
  include/port_renderer.h
  src/app.mm
  src/controller.cpp
  src/controller.h
  src/flight_controls.cpp
  src/flight_controls.h
  src/flight_views.h
  src/flight_views.mm
  src/hid_keys.cpp
  src/hid_keys.h
  src/launch_options.cpp
  src/launch_options.h
  src/made_up_tilt.cpp
  src/made_up_tilt.h
  src/menu_settings.cpp
  src/menu_settings.h
  src/metal_presenter.h
  src/metal_presenter.mm
  src/outbox.cpp
  src/outbox.h
  src/pad.cpp
  src/pad.h
  src/pad_words.cpp
  src/pad_words.h
  src/phone_app.cpp
  src/phone_app.h
  src/round_buttons.h
  src/screen_turn.cpp
  src/screen_turn.h
  src/session_sender.h
  src/session_sender.mm
  src/telemetry.cpp
  src/telemetry.h
  src/tilt.c
  src/tilt.h
  src/tilt_centre.cpp
  src/tilt_centre.h
  src/touch_game.cpp
  src/touch_game.h
  src/touch_pad.h
  src/touch_pad.mm
  src/walking_steering.cpp
  src/walking_steering.h
  src/weapon_outline.cpp
  src/weapon_outline.h
  "${PROJECT_SOURCE_DIR}/src/platform/audio_output.cpp"
  "${PROJECT_SOURCE_DIR}/src/platform/audio_output.h"
)
configure_first_party(corncob_ios)
# The tilt's mapping and the flight controls round as their spec assumes: no fused multiply-adds.
set_source_files_properties(src/tilt.c src/flight_controls.cpp src/pad.cpp PROPERTIES COMPILE_OPTIONS -ffp-contract=off)
target_include_directories(corncob_ios PRIVATE include src)
target_compile_options(corncob_ios PRIVATE $<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>)
target_link_libraries(corncob_ios PRIVATE
  corncob_core
  corncob_audio
  corncob_metal
  corncob_pcm
  "-framework AVFoundation"
  "-framework CoreGraphics"
  "-framework CoreMotion"
  "-framework Foundation"
  "-framework GameController"
  "-framework ImageIO"
  "-framework Metal"
  "-framework QuartzCore"
  "-framework UIKit"
  "-framework UniformTypeIdentifiers"
)

# The icon: the desktop game's picture, as one opaque 1024-pixel square drawn by tools/make_icon.py, in an asset catalog
# made beside the build, from which Xcode makes every size.
set(icons "${CMAKE_CURRENT_BINARY_DIR}/Assets.xcassets")
file(MAKE_DIRECTORY "${icons}/AppIcon.appiconset")
configure_file("${PROJECT_SOURCE_DIR}/assets/icon/corncob-icon-ios-1024.png" "${icons}/AppIcon.appiconset/corncob-icon-ios-1024.png" COPYONLY)
file(WRITE "${icons}/Contents.json" "{\"info\":{\"author\":\"xcode\",\"version\":1}}\n")
file(WRITE "${icons}/AppIcon.appiconset/Contents.json"
  "{\"images\":[{\"filename\":\"corncob-icon-ios-1024.png\",\"idiom\":\"universal\",\"platform\":\"ios\",\"size\":\"1024x1024\"}],\"info\":{\"author\":\"xcode\",\"version\":1}}\n")
target_sources(corncob_ios PRIVATE "${icons}")
set_source_files_properties("${icons}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)

set_target_properties(corncob_ios PROPERTIES
  OUTPUT_NAME Corncob
  OBJCXX_STANDARD 26
  OBJCXX_STANDARD_REQUIRED ON
  OBJCXX_EXTENSIONS OFF
  MACOSX_BUNDLE_INFO_PLIST "${CMAKE_CURRENT_SOURCE_DIR}/Info.plist.in"
  MACOSX_BUNDLE_BUNDLE_VERSION "${CORNCOB_IOS_BUILD_NUMBER}"
  MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
  RESOURCE "${icons}"
  XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER "${CORNCOB_IOS_BUNDLE_ID}"
  XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY "1,2"
  XCODE_ATTRIBUTE_CLANG_ENABLE_OBJC_ARC YES
  XCODE_ATTRIBUTE_ASSETCATALOG_COMPILER_APPICON_NAME AppIcon
  XCODE_ATTRIBUTE_CURRENT_PROJECT_VERSION "${CORNCOB_IOS_BUILD_NUMBER}"
  XCODE_ATTRIBUTE_MARKETING_VERSION "${PROJECT_VERSION}"
  XCODE_ATTRIBUTE_ENABLE_BITCODE NO
  XCODE_ATTRIBUTE_SKIP_INSTALL NO
  XCODE_ATTRIBUTE_INSTALL_PATH "$(LOCAL_APPS_DIR)"
)
if(CORNCOB_IOS_TEAM)
  set_target_properties(corncob_ios PROPERTIES
    XCODE_ATTRIBUTE_DEVELOPMENT_TEAM "${CORNCOB_IOS_TEAM}"
    XCODE_ATTRIBUTE_CODE_SIGN_STYLE Automatic
  )
else()
  # Unsigned: the simulator runs it as it is, and a device build is signed later, by Xcode or for TestFlight.
  set_target_properties(corncob_ios PROPERTIES
    XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED NO
    XCODE_ATTRIBUTE_CODE_SIGNING_REQUIRED NO
    XCODE_ATTRIBUTE_CODE_SIGN_IDENTITY ""
  )
endif()
