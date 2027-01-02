# Corncob Redux for Android phones and tablets, from the game's own sources: configured by the top-level CMakeLists.txt when
# CMAKE_SYSTEM_NAME is Android, by build-apk.sh, once for each kind of processor. See README.md here.

set(shared "${PROJECT_SOURCE_DIR}/ports/ios/src")
add_library(corncob_android SHARED
  include/execinfo.h
  include/port_renderer.h
  src/android_keys.cpp
  src/android_keys.h
  src/app.cpp
  src/device_motion.cpp
  src/device_motion.h
  src/exact_sums.h
  src/fingers.cpp
  src/fingers.h
  src/frame_pacer.cpp
  src/frame_pacer.h
  src/frame_queue.cpp
  src/frame_queue.h
  src/game_thread.cpp
  src/game_thread.h
  src/gamepad.cpp
  src/gamepad.h
  src/gpu_frames.cpp
  src/gpu_frames.h
  src/line_buffer.h
  src/log_lines.cpp
  src/log_lines.h
  src/pad_drawing.cpp
  src/pad_drawing.h
  src/pad_record.cpp
  src/pad_record.h
  src/port_renderer.cpp
  src/scene_gate.cpp
  src/scene_gate.h
  src/screen_area.cpp
  src/screen_area.h
  src/screen_presenter.cpp
  src/screen_presenter.h
  src/side_thread.cpp
  src/side_thread.h
  src/sound_output.cpp
  src/sound_output.h
  # The phones' app, which the iPhone's is too.
  "${shared}/controller.cpp"
  "${shared}/controller.h"
  "${shared}/flight_controls.cpp"
  "${shared}/flight_controls.h"
  "${shared}/launch_options.cpp"
  "${shared}/launch_options.h"
  "${shared}/made_up_tilt.cpp"
  "${shared}/made_up_tilt.h"
  "${shared}/menu_settings.cpp"
  "${shared}/menu_settings.h"
  "${shared}/pad.cpp"
  "${shared}/pad.h"
  "${shared}/pad_words.cpp"
  "${shared}/pad_words.h"
  "${shared}/phone_app.cpp"
  "${shared}/phone_app.h"
  "${shared}/screen_turn.cpp"
  "${shared}/screen_turn.h"
  "${shared}/telemetry.cpp"
  "${shared}/telemetry.h"
  "${shared}/tilt.c"
  "${shared}/tilt.h"
  "${shared}/tilt_centre.cpp"
  "${shared}/tilt_centre.h"
  "${shared}/touch_game.cpp"
  "${shared}/touch_game.h"
  "${shared}/walking_steering.cpp"
  "${shared}/walking_steering.h"
  "${shared}/weapon_outline.cpp"
  "${shared}/round_buttons.h"
  "${shared}/weapon_outline.h"
  "${PROJECT_SOURCE_DIR}/src/metal/chip_watch.cpp"
  "${PROJECT_SOURCE_DIR}/src/metal/chip_watch.h"
  "${PROJECT_SOURCE_DIR}/src/platform/audio_output.h"
)
configure_first_party(corncob_android)
target_include_directories(corncob_android PRIVATE include src "${shared}")
target_link_libraries(corncob_android PRIVATE corncob_core corncob_gpu corncob_audio corncob_pcm android log EGL GLESv3)
# The app loads it by name, and finds JNI_OnLoad in it and nothing else. Memory pages are 16 KB on newer phones.
target_link_options(corncob_android PRIVATE -Wl,--exclude-libs,ALL -Wl,-z,max-page-size=16384 -Wl,--build-id=sha1)
set_target_properties(corncob_android PROPERTIES OUTPUT_NAME corncob CXX_VISIBILITY_PRESET hidden C_VISIBILITY_PRESET hidden)

# Fixed scenes drawn by the GPU renderer, saved as pictures: a program for an emulator, run from adb's shell, whose
# pictures are held to those of the same program on the desktop. Built when asked for by name.
add_executable(corncob_gpu_pictures EXCLUDE_FROM_ALL
  "${PROJECT_SOURCE_DIR}/src/gpu/egl_context.cpp"
  "${PROJECT_SOURCE_DIR}/src/gpu/egl_context.h"
  "${PROJECT_SOURCE_DIR}/tests/gpu_pictures.cpp"
)
configure_first_party(corncob_gpu_pictures)
target_link_libraries(corncob_gpu_pictures PRIVATE corncob_core corncob_gpu EGL)
