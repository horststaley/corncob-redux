#include "ports/ios/src/tilt.h"

/* tilt.c's functions given an orientation that is neither landscape, as a C caller may pass: C++ can't hold one in a
   tilt_orientation, whose values there are only its two enumerators'. */

tilt_axes tilt_to_axes_neither_landscape(tilt_vec3 const gravity, tilt_vec3 const reference, double const sensitivity) {
  return tilt_to_axes(gravity, (tilt_orientation)2, reference, sensitivity);
}

tilt_angles tilt_deflection_neither_landscape(tilt_vec3 const gravity, tilt_vec3 const reference) {
  return tilt_deflection(gravity, (tilt_orientation)2, reference);
}
