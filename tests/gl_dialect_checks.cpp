#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <iostream>
#include <limits>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>
#include "gpu/gl_dialect.h"

// What the GPU renderer decides about an OpenGL context, checked against src/gpu/aristotle-spec.md: the number in each
// comment is the property's there.

namespace {

namespace gpu = corncob::gpu;

unsigned int failures{0};

void check(bool const passed, std::string_view const what) {
  if(passed) return;
  if(++failures <= 20) std::cerr << "FAILED: " << what << '\n';
}

void check_contexts() {
  int constexpr least{std::numeric_limits<int>::min()};
  int constexpr most{std::numeric_limits<int>::max()};
  std::array<char const *, 10> constexpr versions{"OpenGL ES 3.0", "OpenGL ES", "OpenGL ES-CM 1.1", "opengl es 3.2", "OpenGL E", " OpenGL ES 3.2", "4.6.0 NVIDIA", "unknown", "", nullptr};
  for(char const *const version : versions) {
    bool const es{version && std::string_view{version}.substr(0, 9) == "OpenGL ES"};
    for(int const major : {least, -1, 0, 2, 3, 4, 5, most}) {
      for(int const minor : {least, -1, 0, 1, 2, 3, 6, most}) {
        for(int const targets : {least, -1, 0, 3, 4, 8, most}) {
          for(unsigned int const lists : {0u, 1u, 2u, 3u}) {
            bool const draws{(lists & 1u) != 0};
            bool const blends{(lists & 2u) != 0};
            auto const on{std::format("{} {}.{}, {} targets, {} {}", version ? version : "none", major, minor, targets, draws, blends)};
            auto const seen{gpu::classify_context({version, major, minor, targets, draws, blends})};
            auto const said{std::tuple{major, minor}};
            // 1
            bool const usable{major >= 0 && minor >= 0 && said >= (es ? std::tuple{3, 0} : std::tuple{3, 3}) && targets >= 4 && (!es || said >= std::tuple{3, 2} || draws)};
            check(seen.has_value() == usable, "it is used just when it can be: " + on);
            if(!seen) {
              check(!seen.error().empty(), "a refusal says why: " + on);
              continue;
            }
            check(seen->es == es && seen->major == major && seen->minor == minor, "it is told as it said: " + on);
            // 2 and 3
            bool const newer{said >= (es ? std::tuple{3, 2} : std::tuple{4, 0})};
            check(seen->fuses() == newer, "its shaders fuse from 4.0 and ES 3.2 on: " + on);
            check(seen->blends_floats == (!es || blends), "it blends floats on the desktop, or where it says so: " + on);
            // 4 and 5
            std::string_view const line{es ? newer ? "#version 320 es" : "#version 300 es" : newer ? "#version 400 core" : "#version 330 core"};
            check(seen->version_line() == line, "its shaders' version: " + on);
            // 6
            check(gpu::finishes_frames(*seen, false) && gpu::finishes_frames(*seen, true) == newer, "a frame is finished on it only as the processor would: " + on);
          }
        }
      }
    }
  }
}

void check_places() {
  // 7 and 8
  auto one{[](unsigned int const outputs){
    std::array<unsigned int, 5> constexpr fixed{0, 1, 2, 3, 3};
    auto const places{gpu::output_places(outputs)};
    check(places.has_value() == (outputs < 32 && (outputs & 24u) != 24u), std::format("outputs {:#x} have places just when they may be together", outputs));
    if(!places) return;
    for(unsigned int kind{0}; kind != 5; ++kind) {
      check((outputs >> kind & 1u) == 0 || (*places)[kind] == fixed[kind], std::format("output {} of {:#x} has its place", kind, outputs));
    }
  }};
  for(unsigned int outputs{0}; outputs != 4096; ++outputs) one(outputs);
  for(unsigned int bit{0}; bit != 32; ++bit) {
    for(unsigned int low{0}; low != 32; ++low) one(1u << bit | low);
  }
}

void check_channels() {
  // 9 and 10: each buffer is its own allocation of just its size, for the sanitizers to see a step outside it.
  std::mt19937 random{266};
  auto below{[&](std::size_t const limit){return static_cast<std::size_t>(random() % limit);}};
  unsigned int taken{0};
  for(int count{0}; count < 200000; ++count) {
    std::size_t const bytes{below(2) == 0 ? std::size_t{1} : std::size_t{4}};
    gpu::pixel_rectangle const part{below(5), below(5), below(6), below(6)};
    // Three times in four big enough, by a little or not at all, and otherwise too small by a little.
    auto const near{[&](std::size_t const size){return below(4) != 0 ? size + below(4) : size - std::min<std::size_t>(below(6), size);}};
    std::size_t const row{near(part.left + part.width)};
    std::vector<std::byte> pixels(near(part.width * part.height * 4 * bytes));
    std::size_t const end{part.height == 0 ? 0 : ((part.top + part.height - 1) * row + part.left + part.width) * bytes};
    std::vector<std::byte> frame(near(end));
    for(auto &each : pixels) each = static_cast<std::byte>(random());
    for(auto &each : frame) each = static_cast<std::byte>(random());
    auto wanted{frame};
    bool const empty{part.width == 0 || part.height == 0};
    bool const fits{empty || (part.left + part.width <= row && pixels.size() >= part.width * part.height * 4 * bytes && frame.size() >= end)};
    if(fits && !empty) {
      ++taken;
      for(std::size_t y{0}; y != part.height; ++y) {
        for(std::size_t x{0}; x != part.width; ++x) {
          for(std::size_t byte{0}; byte != bytes; ++byte) wanted[((part.top + y) * row + part.left + x) * bytes + byte] = pixels[(y * part.width + x) * 4 * bytes + byte];
        }
      }
    }
    check(gpu::take_first_channel(pixels, bytes, part, frame, row) == fits, "a channel is taken just when it fits");
    check(frame == wanted, "its pixels are written, and nothing else is");
  }
  check(taken > 50000, "enough of them fit");
  // Sizes whose products wrap round to small ones, and channels of other sizes.
  std::size_t constexpr most{std::numeric_limits<std::size_t>::max()};
  std::size_t constexpr half{most / 2 + 1};
  std::array<std::byte, 64> pixels{};
  std::array<std::byte, 64> frame{};
  std::array<std::size_t, 11> const sizes{0, 1, 2, 3, most, most - 1, half, half / 2, half / 4, std::size_t{1} << (std::numeric_limits<std::size_t>::digits / 2), most / 3};
  std::ranges::fill(pixels, std::byte{7});
  for(auto const width : sizes) {
    for(auto const height : sizes) {
      for(auto const left : sizes) {
        for(auto const top : sizes) {
          for(auto const row : sizes) {
            for(std::size_t const bytes : {std::size_t{0}, std::size_t{1}, std::size_t{2}, std::size_t{4}, std::size_t{16}, half, most}) {
              frame.fill(std::byte{0});
              bool const done{gpu::take_first_channel(pixels, bytes, {left, top, width, height}, frame, row)};
              bool const empty{width == 0 || height == 0};
              bool const small{width <= 3 && height <= 3 && left <= 3 && top <= 3};
              // Where only the first row is asked for, its length may be anything.
              bool const held{small && left + width <= row && width * height * 4 * bytes <= 64 && (top + height == 1 || row <= 64) &&
                              (top + height == 1 ? left + width : (top + height - 1) * row + left + width) * bytes <= 64};
              check(done == ((bytes == 1 || bytes == 4) && (empty || held)), std::format("{}x{} at {}, {} in rows of {}, {} bytes a channel", width, height, left, top, row, bytes));
              if(!done || empty) check(std::ranges::all_of(frame, [](std::byte const each){return each == std::byte{0};}), "what is refused, or empty, writes nothing");
            }
          }
        }
      }
    }
  }
  check(!gpu::take_first_channel({}, 1, {0, 0, 1, 1}, {}, 1) && gpu::take_first_channel({}, 4, {most, most, 0, most}, {}, 0), "no buffers at all hold nothing but nothing");
}

// The 16-bit floating-point number nearest a number from 0 to 1, ties to even, widened.
float halved(double const value) {
  if(value == 0) return 0;
  int const exponent{std::max(std::ilogb(value), -14)};
  double const step{std::ldexp(1.0, exponent - 10)};
  double const steps{value / step};
  double whole{std::floor(steps)};
  if(steps - whole > 0.5 || (steps - whole == 0.5 && std::fmod(whole, 2.0) != 0)) ++whole;
  return static_cast<float>(whole * step);
}

void check_levels() {
  float constexpr infinity{std::numeric_limits<float>::infinity()};
  // 11 and 14
  check(gpu::linear_level(-infinity) == 0 && gpu::linear_level(infinity) == 65535, "nothing is darker than none or brighter than whole");
  for(uint32_t const sign : {0u, 0x80000000u}) {
    for(uint32_t bits{0x7f800001u}; bits < 0x80000000u; bits += 99991) {
      int const level{gpu::linear_level(std::bit_cast<float>(bits | sign))};
      check(level >= 0 && level <= 65535, "what is no number is still a level");
    }
  }
  // 12: every number from none to a little over whole, in order, and some of the rest.
  int last{0};
  for(uint32_t bits{0}; bits <= std::bit_cast<uint32_t>(1.01f); ++bits) {
    int const level{gpu::linear_level(std::bit_cast<float>(bits))};
    if(level < last || level > 65535) check(false, "a greater share is no lower a level");
    last = level;
  }
  auto every{[](float const from, float const to, int const level){
    for(auto bits{std::bit_cast<uint32_t>(from)}; bits <= std::bit_cast<uint32_t>(to) - 997; bits += 997) {
      check(gpu::linear_level(std::bit_cast<float>(bits)) == level, "over whole is whole, and under none is none");
    }
  }};
  every(1.01f, infinity, 65535);
  every(-0.0f, -infinity, 0);
  // 13
  for(int level{0}; level <= 65535; ++level) {
    int const back{gpu::linear_level(halved(level / 65535.0))};
    check(std::abs(back - level) <= (level + 2047) / 2048 + 1, std::format("level {} comes back as {}", level, back));
  }
}

} // anonymous namespace

int main() {
  check_contexts();
  check_places();
  check_channels();
  check_levels();
  if(failures == 0) std::cout << "What the GPU renderer decides of a context passed\n";
  return failures == 0 ? 0 : 1;
}
