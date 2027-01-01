#include "gl_dialect.h"
#include <algorithm>
#include <string_view>

namespace corncob::gpu {

namespace {

template<std::size_t channel_bytes>
void copy_first_channels(std::byte const *const pixels, pixel_rectangle const &part, std::byte *const frame, std::size_t const row_length) noexcept {
  for(std::size_t row{0}; row != part.height; ++row) {
    auto const *const from{pixels + row * part.width * 4 * channel_bytes};
    auto *const to{frame + ((part.top + row) * row_length + part.left) * channel_bytes};
    for(std::size_t column{0}; column != part.width; ++column) std::copy_n(from + column * 4 * channel_bytes, channel_bytes, to + column * channel_bytes);
  }
}

} // anonymous namespace

bool gl_dialect::least(int const wanted_major, int const wanted_minor) const noexcept {
  return major > wanted_major || (major == wanted_major && minor >= wanted_minor);
}

bool gl_dialect::fuses() const noexcept {
  return es ? least(3, 2) : least(4, 0);
}

std::string gl_dialect::version_line() const {
  if(es) return least(3, 2) ? "#version 320 es" : "#version 300 es";
  return least(4, 0) ? "#version 400 core" : "#version 330 core";
}

std::expected<gl_dialect, std::string> classify_context(context_facts const &said) {
  bool const es{said.version && std::string_view{said.version}.starts_with("OpenGL ES")};
  gl_dialect const found{.es{es}, .major{said.major}, .minor{said.minor}, .blends_floats{!es || said.blends_floats}};
  if(said.major < 0 || said.minor < 0 || !found.least(3, es ? 0 : 3)) return std::unexpected{std::string{es ? "is older than OpenGL ES 3.0" : "is older than OpenGL 3.3"}};
  if(said.targets < static_cast<int>(place_count)) return std::unexpected{std::string{"draws into fewer than four targets at once"}};
  if(es && !found.least(3, 2) && !said.draws_floats) return std::unexpected{std::string{"can't draw into floating-point targets"}};
  return found;
}

bool finishes_frames(gl_dialect const &dialect, bool const processor_fuses) noexcept {
  return !processor_fuses || dialect.fuses();
}

std::optional<std::array<unsigned int, output_count>> output_places(unsigned int const outputs) noexcept {
  unsigned int constexpr shared{1u << index_output | 1u << order_output};
  if(outputs >> output_count != 0 || (outputs & shared) == shared) return std::nullopt;
  return std::array<unsigned int, output_count>{0, 1, 2, 3, 3};
}

bool take_first_channel(std::span<std::byte const> const pixels, std::size_t const channel_bytes, pixel_rectangle const &part, std::span<std::byte> const frame,
                        std::size_t const row_length) noexcept {
  if(channel_bytes != 1 && channel_bytes != 4) return false;
  if(part.width == 0 || part.height == 0) return true;
  // Each size is compared by dividing what there is, since multiplying what is asked for could wrap round.
  if(part.width > row_length || part.left > row_length - part.width) return false;
  if(pixels.size() / (4 * channel_bytes) / part.width < part.height) return false;
  std::size_t const last_end{part.left + part.width};
  std::size_t const held{frame.size() / channel_bytes};
  if(held < last_end) return false;
  std::size_t const last_row{(held - last_end) / row_length};
  if(part.height - 1 > last_row || part.top > last_row - (part.height - 1)) return false;
  if(channel_bytes == 1) {
    copy_first_channels<1>(pixels.data(), part, frame.data(), row_length);
  } else {
    copy_first_channels<4>(pixels.data(), part, frame.data(), row_length);
  }
  return true;
}

int linear_level(float const share) noexcept {
  float const level{share * 65535.0f + 0.5f};
  // Compared so that what is no number is none, and brought within the range before it is made a whole number.
  if(!(level > 0.0f)) return 0;
  return level < 65535.0f ? static_cast<int>(level) : 65535;
}

} // namespace corncob::gpu
