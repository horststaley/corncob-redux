#pragma once

namespace corncob::android {

// Gives Android's log what the game writes to its standard output and errors, a line at a time, under the tag Corncob: an
// app's go nowhere otherwise, and the test reads them there. For as long as the process runs; done once.
void log_standard_output();

} // namespace corncob::android
