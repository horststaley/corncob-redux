#include "band_workers.h"

namespace corncob::graphics {

band_workers::band_workers(unsigned int const threads) {
  pool.reserve(threads);
  try {
    for(unsigned int i{0}; i != threads; ++i) pool.emplace_back([this]{serve();});
  } catch(...) {
    // The threads already started must be joined before the pool is destroyed.
    stop();
    throw;
  }
}

band_workers::~band_workers() {
  stop();
}

void band_workers::stop() noexcept {
  {
    std::lock_guard const lock{mutex};
    stopping = true;
  }
  wake.notify_all();
  for(auto &thread : pool) thread.join();
}

void band_workers::serve() noexcept {
  uint64_t seen{0};
  for(;;) {
    std::function_ref<void(unsigned int)> const *work;
    unsigned int jobs;
    {
      std::unique_lock lock{mutex};
      wake.wait(lock, [&]{return stopping || round != seen;});
      if(stopping) return;
      seen = round;
      work = job;
      jobs = count;
    }
    for(unsigned int index{next.fetch_add(1)}; index < jobs; index = next.fetch_add(1)) (*work)(index);
    std::lock_guard const lock{mutex};
    if(--busy == 0) finished.notify_one();
  }
}

void band_workers::run(unsigned int const jobs, std::function_ref<void(unsigned int)> const work, std::function_ref<void()> const alongside) noexcept {
  {
    std::lock_guard const lock{mutex};
    job = &work;
    count = jobs;
    next = 0;
    busy = static_cast<unsigned int>(pool.size());
    ++round;
  }
  wake.notify_all();
  alongside();
  // Every thread joins each round, even one that finds no job left, so none still holds `work` after this returns.
  std::unique_lock lock{mutex};
  finished.wait(lock, [&]{return busy == 0;});
}

void band_workers::run(unsigned int const jobs, std::function_ref<void(unsigned int)> const work) noexcept {
  run(jobs, work, []{});
}

} // namespace corncob::graphics
