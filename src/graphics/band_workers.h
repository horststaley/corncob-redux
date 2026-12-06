#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace corncob::graphics {

// Threads that share out numbered jobs, such as the bands of rows of a frame.
class band_workers {
private:
  std::mutex mutex;
  std::condition_variable wake;
  std::condition_variable finished;
  std::vector<std::thread> pool;
  std::function_ref<void(unsigned int)> const *job{nullptr};
  unsigned int count{0};
  std::atomic<unsigned int> next{0};
  unsigned int busy{0};                                                        // Threads still working on this round.
  uint64_t round{0};
  bool stopping{false};

  void serve() noexcept;
  void stop() noexcept;

public:
  explicit band_workers(unsigned int threads);
  band_workers(band_workers const &) = delete;
  band_workers &operator=(band_workers const &) = delete;
  ~band_workers();
  unsigned int threads() const noexcept {return static_cast<unsigned int>(pool.size());}
  // Calls work(0) .. work(jobs - 1), each once, on these threads, while the calling thread runs `alongside`, and returns
  // when all have returned. A job may wait for `alongside`, or for another job, only while there are no more jobs than
  // threads, so that every job has a thread of its own. An exception from either ends the program, since threads still
  // working, or waiting on each other, could not be stopped safely.
  void run(unsigned int jobs, std::function_ref<void(unsigned int)> work, std::function_ref<void()> alongside) noexcept;
  void run(unsigned int jobs, std::function_ref<void(unsigned int)> work) noexcept;
};

} // namespace corncob::graphics
