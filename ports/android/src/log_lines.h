#pragma once

namespace corncob::android {

// Gives Android's log what the game writes to its standard output and errors, a line at a time, under the tag Corncob: an
// app's go nowhere otherwise, and the test reads them there. No thread's line is broken by another's. For as long as the
// process runs; done once, before the game has any other thread.
void log_standard_output();

} // namespace corncob::android
