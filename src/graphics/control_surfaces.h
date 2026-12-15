#pragma once

#include "resources/replacement_models.h"

namespace corncob::graphics {

// Where the controls of the aircraft the player flies, or has left, are held, as its model's control surfaces show them.
struct surface_demand {
  resources::control_positions controls{};                                     // By resources::model_control: -1 to 1 of each control's full travel, and the flaps 0 or 1.
  unsigned int object{0};                                                      // Which of the theatre's objects the aircraft is.
};

// The stick and pedals as the session reads them, +-512 at full deflection, and the flaps, as controls: a stick to the
// right, a pull and left rudder are positive.
resources::control_positions held_controls(int roll, int pitch, int rudder, bool flaps) noexcept;

// The control surfaces as the frames drawn saw them move, by the session's game clock: each follows its control at a
// steady rate, so that a key's full deflection swings it over rather than jumping it there. It holds nothing but what
// those frames were given, so the same frames draw the same surfaces.
class surface_motion {
public:
  static double constexpr stick_rate{6};                                       // Full travels a second that the ailerons, elevators and rudder move at.
  static double constexpr flap_rate{1};                                        // And the flaps.
  static double constexpr longest_gap{0.5};                                    // Seconds between frames past which the surfaces are simply where their controls are.

private:
  resources::control_positions shown{};
  double time{0};
  unsigned int object{0};
  bool following{false};

public:
  // The surfaces at a frame `seconds` into the session: moved towards the controls for the time since the last frame,
  // or at them on the first frame, on another aircraft's first, after a long gap or when the clock has gone back.
  resources::control_positions const &follow(surface_demand const &demand, double seconds) noexcept;
  // Forgets the last frame, so that the next starts at its controls.
  void reset() noexcept;
};

} // namespace corncob::graphics
