#pragma once

#include <deque>
#include <optional>
#include <string>

namespace corncob::android {

// How far the GPU is behind the game. The game gives it a frame at a time and never waits for one: while two are still to be
// drawn, no other is begun, as the driver would then make the game wait itself, for as long as it liked. Times are seconds
// of one steady clock.
class frame_queue {
private:
  std::deque<double> given;                                                    // When each frame still to be drawn was given, oldest first.
  bool told{false};
  std::optional<double> took;

public:
  static unsigned int constexpr most{2};
  static double constexpr limit{0.25};                                         // Longer than this for a frame is told of.

  void give(double now) {given.push_back(now);}
  // The oldest is drawn.
  void drawn(double now);
  // Whether another frame may be begun.
  bool takes() const {return given.size() < most;}
  std::size_t waiting() const {return given.size();}
  // For the session's record, once each: that the GPU is late, and how long the frame took in the end.
  std::optional<std::string> note(double now);
};

} // namespace corncob::android
