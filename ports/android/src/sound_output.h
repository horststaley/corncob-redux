#pragma once

#include <optional>
#include <string>

namespace corncob::android {

// The sound's side_thread's notes: that opening or closing Android's sound is late, and how long it took.
std::optional<std::string> sound_note();

} // namespace corncob::android
