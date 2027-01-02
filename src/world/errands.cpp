#include "errands.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdlib>
#include <iterator>
#include <limits>

namespace corncob::world {

namespace {

std::array constexpr every_errand{errand::lost_presents, errand::parked_saucer};
size_t constexpr done_tile{1};                                                 // The first tile's storage byte is the world's edition.

uint8_t done_bit(errand const which) noexcept {
  return which == errand::lost_presents ? uint8_t{1} : which == errand::parked_saucer ? uint8_t{2} : uint8_t{0};
}
int64_t gap(int32_t const a, int32_t const b) noexcept {
  /// How far apart two coordinates are, and no more than lets two gaps' squares be added; the whole world is far smaller
  return std::min<int64_t>(std::abs(static_cast<int64_t>(a) - b), std::numeric_limits<int32_t>::max());
}
int64_t squared(int64_t const value) noexcept {
  return value * value;
}
int64_t distance_squared_along_ground(maths::world_position const &a, maths::world_position const &b) noexcept {
  return squared(gap(a.x, b.x)) + squared(gap(a.y, b.y));
}
bool stands_for(theatre const &theatre, placed_object const &object, errand const which) noexcept {
  return object.has(object_flag::present) && errand_of(theatre, object) == which;
}

} // anonymous namespace

errand errand_of(theatre const &theatre, placed_object const &object) noexcept {
  if(!theatre.errands.set) return errand::none;
  if(object.type == object_type::survey_marker) return errand::lost_presents;
  return object.type == object_type::saucer ? errand::parked_saucer : errand::none;
}
bool errand_done(theatre const &theatre, errand const which) noexcept {
  return theatre.errands.set && (theatre.tiles[done_tile].storage_flags & done_bit(which)) != 0;
}
unsigned int errands_left(theatre const &theatre) noexcept {
  if(!theatre.errands.set) return 0;
  unsigned int left{0};
  for(auto const which : every_errand) {
    if(!errand_done(theatre, which)) ++left;
  }
  return left;
}
void finish_errand(theatre &theatre, errand const which) noexcept {
  if(!theatre.errands.set || done_bit(which) == 0) return;
  theatre.tiles[done_tile].storage_flags |= done_bit(which);
  for(auto &object : theatre.objects) {
    if(stands_for(theatre, object, which)) object.flags = 0;
  }
}

unsigned int presents_left(theatre const &theatre) noexcept {
  return static_cast<unsigned int>(std::ranges::count_if(theatre.objects, [&](placed_object const &object){
    return stands_for(theatre, object, errand::lost_presents);
  }));
}
std::optional<unsigned int> nearest_present(theatre const &theatre, maths::world_position const &position) noexcept {
  std::optional<unsigned int> nearest;
  int64_t least{0};
  for(unsigned int i{0}; i != theatre.objects.size(); ++i) {
    auto const &object{theatre.objects[i]};
    if(!stands_for(theatre, object, errand::lost_presents)) continue;
    int64_t const distance{distance_squared_along_ground(object.position, position)};
    if(nearest && distance >= least) continue;
    nearest = i;
    least = distance;
  }
  return nearest;
}
bool take_present(theatre &theatre, maths::world_position const &position) noexcept {
  auto const nearest{nearest_present(theatre, position)};
  if(!nearest) return false;
  auto &present{theatre.objects[*nearest]};
  // from a roof, one on the ground below is out of reach
  int64_t const reach{theatre.errands.present_reach};
  if(distance_squared_along_ground(present.position, position) > squared(reach)
    || gap(present.position.z, position.z) > reach) return false;
  present.flags = 0;
  return true;
}
bool at_tree(theatre const &theatre, maths::world_position const &position) noexcept {
  auto const &places{theatre.errands};
  return places.set && distance_squared_along_ground({places.tree.x, places.tree.y, 0}, position) <= squared(places.tree_reach);
}

std::optional<unsigned int> parked_saucer(theatre const &theatre) noexcept {
  auto const found{std::ranges::find_if(theatre.objects, [&](placed_object const &object){
    return stands_for(theatre, object, errand::parked_saucer);
  })};
  if(found == theatre.objects.end()) return std::nullopt;
  return static_cast<unsigned int>(found - theatre.objects.begin());
}
bool blast_reaches(theatre const &theatre, maths::world_position const &position) noexcept {
  auto const saucer{parked_saucer(theatre)};
  return saucer && distance_squared_along_ground(theatre.objects[*saucer].position, position) <= squared(theatre.errands.blast_reach);
}

void settle_errands(theatre &saved, theatre const &original) {
  if(!original.errands.set) return;
  saved.set_errands(original.errands);
  std::erase_if(saved.objects, [&](placed_object const &object){return errand_of(saved, object) != errand::none;});
  for(auto const which : every_errand) {
    if(errand_done(saved, which)) continue;
    std::ranges::copy_if(original.objects, std::back_inserter(saved.objects), [&](placed_object const &object){return errand_of(original, object) == which;});
  }
  saved.empty_slots.clear();
}

} // namespace corncob::world
