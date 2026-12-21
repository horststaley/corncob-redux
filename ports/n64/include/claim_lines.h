// Claiming lines of the VR4300's data cache for memory about to be written, without reading it from RDRAM first.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace corncob::n64 {

std::uintptr_t constexpr cache_line_size{16};

// Claims each line of the data cache wholly within [first, last), none of which holds bytes still to be read: each byte
// is about to be written, or, past a vector's end within its capacity, unused (see claim_ahead).
inline void claim_range(void *const first, void *const last) noexcept {
  std::uintptr_t const stop{reinterpret_cast<std::uintptr_t>(last) & ~(cache_line_size - 1)};
  for(std::uintptr_t line{(reinterpret_cast<std::uintptr_t>(first) + cache_line_size - 1) & ~(cache_line_size - 1)}; line < stop; line += cache_line_size) {
    asm volatile("cache 0x0d, 0(%0)" : : "r"(line) : "memory");
  }
}

// The VR4300 fetches a line of its data cache from RDRAM before a write to it, even one that will fill the line; a buffer
// only ever appended to needs none of its lines past its end fetched, as nothing there is read before it is written. So
// each 16-byte line wholly past the vector's end that its next `count` elements reach, within its capacity, is claimed
// with the CACHE instruction's Create Dirty Exclusive: valid, and to be written back, with whatever it held. Nothing when
// they don't fit, as the vector then moves.
template<typename element_type>
inline void claim_ahead(std::vector<element_type> &buffer, std::size_t const count) noexcept {
  std::size_t const size{buffer.size()};
  if(count == 0 || buffer.capacity() - size < count) return;
  auto const address{[&](std::size_t const index){return reinterpret_cast<std::uintptr_t>(buffer.data() + index);}};
  std::uintptr_t const end{std::min(address(size + count) + cache_line_size - 1, address(buffer.capacity()))};
  claim_range(reinterpret_cast<void *>(address(size)), reinterpret_cast<void *>(end));
}

} // namespace corncob::n64
