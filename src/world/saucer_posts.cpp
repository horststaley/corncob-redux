#include "saucer_posts.h"
#include <algorithm>
#include <cstddef>

namespace corncob::world {

void settle_saucers(theatre &saved, theatre const &original) {
  if(original.saucers == saucer_posts::none) return;
  auto const is_saucer{[](placed_object const &object){return object.type == object_type::objective_saucer;}};
  // The world's edition is in its first tile's storage byte, which nothing else reads and every save keeps.
  auto &edition{saved.tiles.front().storage_flags};
  bool const older{edition != original.tiles.front().storage_flags};
  auto left{std::ranges::count_if(older ? original.objects : saved.objects, [&](placed_object const &object){
    return is_saucer(object) && object.has(object_flag::present) && !object.has(object_flag::objective_complete);
  })};
  std::erase_if(saved.objects, is_saucer);
  for(auto const &object : original.objects) {
    if(left == 0) break;
    if(!is_saucer(object)) continue;
    saved.objects.push_back(object);
    --left;
  }
  saved.empty_slots.clear();
  edition = original.tiles.front().storage_flags;
  saved.set_saucers(original.saucers, original.grounds);
}

} // namespace corncob::world
