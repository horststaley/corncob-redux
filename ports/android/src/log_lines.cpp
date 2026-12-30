#include "log_lines.h"
#include <array>
#include <cstdio>
#include <iostream>
#include <string>
#include <thread>
#include <android/log.h>
#include <unistd.h>
#include "line_buffer.h"

namespace corncob::android {

namespace {

void log_line(std::string const &line) {
  __android_log_write(ANDROID_LOG_INFO, "Corncob", line.c_str());
}

} // anonymous namespace

void log_standard_output() {
  static bool done{false};
  if(done) return;
  done = true;
  // The game's own streams, which its threads write to at once. Never gone, as they may be written to until the process is.
  std::cout.rdbuf(new line_buffer{log_line});
  std::cerr.rdbuf(new line_buffer{log_line});
  // What is written past those, by C's own functions.
  std::array<int, 2> ends{};
  if(pipe(ends.data()) != 0) return;
  dup2(ends[1], STDOUT_FILENO);
  dup2(ends[1], STDERR_FILENO);
  close(ends[1]);
  // Each line as it is written, rather than once much has been.
  std::setvbuf(stdout, nullptr, _IOLBF, 0);
  std::thread{[from = ends[0]]{
    std::string line;
    std::array<char, 1024> read_now{};
    for(;;) {
      auto const count{read(from, read_now.data(), read_now.size())};
      if(count <= 0) return;
      for(char const each : std::string_view{read_now.data(), static_cast<std::size_t>(count)}) {
        if(each != '\n') {
          line += each;
          continue;
        }
        log_line(line);
        line.clear();
      }
    }
  }}.detach();
}

} // namespace corncob::android
