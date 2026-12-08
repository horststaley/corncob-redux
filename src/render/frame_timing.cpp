#include "frame_timing.h"
#include <algorithm>
#include <format>
#include <functional>
#include <numeric>
#include <ostream>
#include <vector>

namespace corncob::render {

namespace {

double milliseconds(frame_timer::clock::duration const duration) noexcept {
  return std::chrono::duration<double, std::milli>{duration}.count();
}

} // anonymous namespace

void frame_timer::begin(clock::time_point const now) noexcept {
  timing = true;
  began = last = now;
  parts.fill({});
}

void frame_timer::mark(frame_part const part, clock::time_point const now) noexcept {
  if(!timing || part == frame_part::count) return;
  parts[static_cast<std::size_t>(part)] += now - last;
  last = now;
}

frame_record frame_timer::end(clock::time_point const now) noexcept {
  mark(frame_part::wait, now);
  timing = false;
  // Starts count from the first frame ended, not from a menu's frame begun and cancelled before it.
  if(!started) first = began;
  started = true;
  frame_record record{
    .start{std::chrono::duration<double>{began - first}.count()},
    .total{milliseconds(now - began)},
  };
  for(std::size_t part{0}; part != frame_part_count; ++part) record.parts[part] = milliseconds(parts[part]);
  return record;
}

frame_summary summarise(std::span<frame_record const> const records, double const warm_up_seconds) {
  /// The frames that began after the warm-up; the lows are the mean of the slowest frames' times
  frame_summary summary;
  std::vector<double> totals;
  for(auto const &record : records) {
    if(record.start < warm_up_seconds) continue;
    totals.push_back(record.total);
    summary.over_33 += record.total > frame_summary::stutter ? 1u : 0u;
    for(std::size_t part{0}; part != frame_part_count; ++part) summary.parts[part] += record.parts[part];
  }
  summary.frames = totals.size();
  if(totals.empty()) return summary;
  auto const count{static_cast<double>(totals.size())};
  summary.mean = std::accumulate(totals.begin(), totals.end(), 0.0) / count;
  for(auto &part : summary.parts) part /= count;
  std::ranges::sort(totals, std::ranges::greater{});
  summary.worst = totals.front();
  auto slowest{[&](std::size_t const per){
    std::size_t const taken{std::max<std::size_t>(1, (totals.size() + per - 1) / per)};
    return std::accumulate(totals.begin(), totals.begin() + static_cast<std::ptrdiff_t>(taken), 0.0) / static_cast<double>(taken);
  }};
  summary.low_1 = slowest(100);
  summary.low_01 = slowest(1000);
  return summary;
}

void write_log_header(std::ostream &out, std::string_view const description) {
  out << "# " << frame_log_version << '\n';
  if(!description.empty()) out << "# " << description << '\n';
  out << "frame,start_s,width,height,renderer,total_ms";
  for(auto const name : frame_part_names) out << ',' << name << "_ms";
  out << '\n';
}

void write_log_record(std::ostream &out, std::size_t const index, frame_record const &record) {
  out << std::format("{},{:.6f},{},{},{},{:.3f}", index, record.start, record.width, record.height, record.gpu ? "gpu" : "cpu", record.total);
  for(auto const part : record.parts) out << std::format(",{:.3f}", part);
  out << '\n';
}

std::string summary_text(frame_summary const &summary, double const warm_up_seconds) {
  auto fps{[](double const ms){return ms > 0 ? 1000.0 / ms : 0.0;}};
  std::string text{std::format("# summary: {} frames after the first {:g} s\n", summary.frames, warm_up_seconds)};
  if(summary.frames == 0) return text;
  text += std::format("# mean: {:.2f} ms ({:.1f} fps)\n", summary.mean, fps(summary.mean));
  text += std::format("# 1% low: {:.2f} ms ({:.1f} fps)\n", summary.low_1, fps(summary.low_1));
  text += std::format("# 0.1% low: {:.2f} ms ({:.1f} fps)\n", summary.low_01, fps(summary.low_01));
  text += std::format("# worst: {:.2f} ms\n", summary.worst);
  text += std::format("# over 33 ms: {} ({:.2f}%)\n", summary.over_33, 100.0 * static_cast<double>(summary.over_33) / static_cast<double>(summary.frames));
  text += "# mean parts (ms):";
  for(std::size_t part{0}; part != frame_part_count; ++part) text += std::format(" {} {:.3f}", frame_part_names[part], summary.parts[part]);
  text += '\n';
  return text;
}

} // namespace corncob::render
