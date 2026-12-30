#include "sound_output.h"
#include <iostream>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <miniaudio.h>
#include "platform/audio_output.h"
#include "side_thread.h"

// platform::audio_output for the Android app, in place of src/platform/audio_output.cpp: the same sound, but opened and
// closed on a thread of its own, as Android may take any time over either, and the thread that makes one also draws the game
// and acts on its touches. Sound that can't be opened is said in the log, and the game goes on without.

namespace corncob::platform {

namespace {

double constexpr late{2};                                                      // Seconds to open or close it.

// Never gone, as sound may be closed as late as the app's end.
android::side_thread &sound_thread() {
  static android::side_thread &thread{*new android::side_thread{"sound"}};
  return thread;
}

// What plays, which may outlast the audio_output that it is for.
struct player {
  std::mutex mixing;                                                           // Held while the game mixes a buffer, which waits for nothing,
  pcm_callback callback;                                                       // and to let go of what it mixes from: null then.
  void *userdata;
  // The sound thread's.
  ma_device device{};
  bool opened{false};

  player(pcm_callback const callback, void *const userdata) : callback{callback}, userdata{userdata} {}

  void open() {
    auto config{ma_device_config_init(ma_device_type_playback)};
    config.playback.format = ma_format_f32;
    config.playback.channels = audio_output::channels;
    config.sampleRate = audio_output::sample_rate;
    config.pUserData = this;
    config.dataCallback = [](ma_device *const device, void *const output, void const *, ma_uint32 const frames){
      auto &self{*static_cast<player *>(device->pUserData)};
      std::lock_guard const lock{self.mixing};
      // The buffer is silent until mixed into.
      if(self.callback) self.callback(self.userdata, {static_cast<float *>(output), static_cast<std::size_t>(frames) * audio_output::channels});
    };
    auto result{ma_device_init(nullptr, &config, &device)};
    opened = result == MA_SUCCESS;
    if(opened) result = ma_device_start(&device);
    if(result == MA_SUCCESS) std::cout << std::string{"PCM output: "} + device.playback.name + " (48 kHz, stereo float)\n" << std::flush;
    else std::cerr << std::string{"WARNING: audio unavailable: "} + ma_result_description(result) + '\n' << std::flush;
  }
  void close() {
    if(opened) ma_device_uninit(&device);
    opened = false;
  }
};

} // anonymous namespace

struct audio_output::implementation {
  std::shared_ptr<player> playing;
};

audio_output::audio_output(pcm_callback const callback, void *const userdata) {
  if(callback == nullptr) throw std::invalid_argument{"audio PCM callback must not be null"};
  state = std::make_unique<implementation>(std::make_shared<player>(callback, userdata));
  sound_thread().give(late, [playing = state->playing]{playing->open();});
}

audio_output::~audio_output() {
  {
    std::lock_guard const lock{state->playing->mixing};
    state->playing->callback = nullptr;
  }
  sound_thread().give(late, [playing = std::move(state->playing)]{playing->close();});
}

} // namespace corncob::platform

namespace corncob::android {

std::optional<std::string> sound_note() {
  return platform::sound_thread().note();
}

} // namespace corncob::android
