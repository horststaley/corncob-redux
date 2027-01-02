#include "theatre_catalog.h"
#include <algorithm>
#include <array>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>
#include "resources/assets.h"
#include "resources/collection.h"
#include "resources/replacement_models.h"
#include "resources/world_scenery.h"

namespace corncob::world {

namespace {

resources::collection const &expansion() {
  /// Embedded resource spans remain valid for the lifetime of every campaign and flight.
  static resources::collection const assets{resources::other_worlds_asset()};
  return assets;
}

using embedded_asset = std::span<uint8_t const> (*)() noexcept;

// COBWORKS' own models: its caged aliens and roaming vacuums
std::array<embedded_asset, 2> constexpr cobworks_models{resources::cobworks_alien_model_asset, resources::cobworks_vacuum_model_asset};

#ifndef N64
// The mall's own: the presents to find, and the saucer that has landed
std::array<embedded_asset, 2> constexpr snowmall_models{resources::snowmall_present_model_asset, resources::snowmall_parked_saucer_model_asset};
#endif

// A world made for the fork: its objects, its briefing, its scenery and its own models of original objects, embedded
// beside the original's, and what takes its forcefields down.
struct fork_world {
  std::string_view dos_name;
  embedded_asset objects;
  embedded_asset briefing;
  embedded_asset scenery;
  std::span<embedded_asset const> models;
  forcefield_rule forcefields;
};
std::array<fork_world, 2> constexpr fork_worlds{
  fork_world{
    .dos_name{"cobworks"},
    .objects{resources::cobworks_world_asset},
    .briefing{resources::cobworks_briefing_asset},
    .scenery{resources::cobworks_scenery_asset},
    .models{cobworks_models},
    // each of its missions has an orb; only tool rental's, whose goal is its own destruction, holds up the roof
    .forcefields{forcefield_rule::target_orbs},
  },
  fork_world{
    .dos_name{"snowmall"},
    .objects{resources::snowmall_world_asset},
    .briefing{resources::snowmall_briefing_asset},
    .scenery{resources::snowmall_scenery_asset},
#ifdef N64
    .models{},
#else
    .models{snowmall_models},
#endif
    .forcefields{forcefield_rule::any_orb},
  },
};
static_assert(fork_worlds.size() == fork_worlds_catalog.size());

// The mall's, from tools/make_snowmall.py: round the tree in its plaza, as far as its outermost shops and car parks to the
// west, south and east, but in the north only to a line 1,600 short of the runway, which leaves out the shops beside that.
saucer_grounds constexpr mall_grounds{
  .middle{1'052'400, 960'000},
  .low{607'600, 392'000},
  .high{1'478'000, 1'492'800},
  .spacing{150'000},
};

#ifndef N64
// The mall's too: its tree is at (64, -200) m from its middle, a metre there being 1,600 here.
errand_places constexpr mall_errands{
  .set{true},
  .tree{1'052'400, 960'000},
  .tree_reach{20'000},
  .present_reach{2'400},
  .blast_reach{12'000},
};
#endif

fork_world const *made_for_fork(theatre_definition const &definition) noexcept {
  auto const found{std::ranges::find(fork_worlds, definition.dos_name, &fork_world::dos_name)};
  return found == fork_worlds.end() ? nullptr : &*found;
}

} // anonymous namespace

std::span<theatre_definition const> theatres(theatre_group const group) noexcept {
  /// Grouping affects selection only; every world retains its own edition and original definition stem.
  static auto constexpr other_worlds{[]{
    std::array<theatre_definition, other_worlds_catalog.size() + fork_worlds_catalog.size()> result{};
    std::ranges::copy(fork_worlds_catalog, std::ranges::copy(other_worlds_catalog, result.begin()).out);
    return result;
  }()};
  switch(group) {
  case theatre_group::earth:
    return theatre_catalog;
  case theatre_group::other_worlds:
    return other_worlds;
  case theatre_group::practice:
    return practice_catalog;
  }
  std::unreachable();
}
std::span<theatre_definition const> campaign_theatres(campaign_id const campaign) noexcept {
  static auto constexpr expansion{[]{
    std::array<theatre_definition, other_worlds_catalog.size() + practice_catalog.size() + fork_worlds_catalog.size()> result{};
    unsigned int index{0};
    for(auto const &definition : other_worlds_catalog) result[index++] = definition;
    for(auto const &definition : practice_catalog) result[index++] = definition;
    for(auto const &definition : fork_worlds_catalog) result[index++] = definition;
    return result;
  }()};
  return campaign == campaign_id::earth ? std::span<theatre_definition const>{theatre_catalog} : std::span<theatre_definition const>{expansion};
}
theatre_definition const &find_theatre(std::string_view const name) {
  /// Earth keeps its historical command-line names; expansion variants are explicitly namespaced.
  for(auto const group : {theatre_group::earth, theatre_group::other_worlds, theatre_group::practice}) {
    for(auto const &definition : theatres(group)) {
      if(definition.name == name) return definition;
    }
  }
  throw std::invalid_argument{"unknown theatre '" + std::string{name} + "'; use --list-theatres to list the available worlds"};
}
bool known_theatre(std::string_view const name) noexcept {
  return std::ranges::any_of(std::array{theatre_group::earth, theatre_group::other_worlds, theatre_group::practice}, [name](theatre_group const group){
    return std::ranges::contains(theatres(group), name, &theatre_definition::name);
  });
}
theatre_group group_for(std::string_view const name) {
  /// Practice definitions never become an additional campaign completion requirement.
  for(auto const group : {theatre_group::earth, theatre_group::other_worlds, theatre_group::practice}) {
    for(auto const &definition : theatres(group)) {
      if(definition.name == name) return group;
    }
  }
  find_theatre(name);
  std::unreachable();
}
std::span<uint8_t const> theatre_briefing(std::string_view const name) {
  /// Some editor and recorded-flight example universes have no individual tower file.
  auto const &definition{find_theatre(name)};
  if(auto const *const fork{made_for_fork(definition)}) return fork->briefing();
  if(definition.campaign == campaign_id::other_worlds) {
    std::string const stem{definition.dos_name};
    if(stem == "default" || stem == "demo1") return expansion().file("def/deftower.twr");
    return expansion().file("def/" + stem + ".twr");
  }
  if(name == "morning") return resources::morning_briefing_asset();
  if(name == "dusk") return resources::dusk_briefing_asset();
  if(name == "wasteland") return resources::wasteland_briefing_asset();
  return resources::white_sands_briefing_asset();
}
saucer_posts saucers_of(std::string_view const name) noexcept {
  /// The mall's doze over its car parks, so that it can be explored in peace; every other world keeps the original's
  return name == "other_worlds/snowmall" ? saucer_posts::asleep : saucer_posts::none;
}
theatre load_theatre(std::string_view const name) {
  /// The same checked decoder accepts both original CCT XOR records and the expansion's plain DEF records.
  auto const &definition{find_theatre(name)};
  auto const *const fork{made_for_fork(definition)};
  std::span<uint8_t const> bytes;
  if(fork) {
    bytes = fork->objects();
  } else if(definition.campaign == campaign_id::other_worlds) {
    bytes = expansion().file("def/" + std::string{definition.dos_name} + ".def");
  } else if(name == "morning") {
    bytes = resources::morning_asset();
  } else if(name == "dusk") {
    bytes = resources::dusk_asset();
  } else if(name == "wasteland") {
    bytes = resources::wasteland_asset();
  } else {
    bytes = resources::white_sands_asset();
  }
  auto result{decode_theatre(bytes)};
  result.expansion = definition.campaign == campaign_id::other_worlds;
  apply_briefing(result, theatre_briefing(name));
  if(fork) {
    // parsed once, and shared by every copy of the world, saved and reloaded ones included
    static std::array<std::shared_ptr<resources::world_scenery const>, fork_worlds.size()> parsed;
    auto &scenery{parsed[static_cast<size_t>(fork - fork_worlds.data())]};
    if(!scenery) {
      auto const text{fork->scenery()};
      scenery = std::make_shared<resources::world_scenery const>(
        resources::parse_world_scenery({reinterpret_cast<char const*>(text.data()), text.size()}));
    }
    result.scenery = scenery;
    static std::array<std::shared_ptr<resources::replacement_bank const>, fork_worlds.size()> banks;
    auto &models{banks[static_cast<size_t>(fork - fork_worlds.data())]};
    if(!models && !fork->models.empty()) {
      std::vector<resources::replacement_model> parsed_models;
      for(auto const asset : fork->models) {
        auto const text{asset()};
        parsed_models.push_back(resources::parse_replacement_model({reinterpret_cast<char const*>(text.data()), text.size()}));
      }
      models = std::make_shared<resources::replacement_bank const>(std::move(parsed_models));
    }
    result.models = models;
    result.forcefields = fork->forcefields;
    if(auto const posts{saucers_of(name)}; posts != saucer_posts::none) {
      result.set_saucers(posts, mall_grounds);
#ifndef N64
      result.set_errands(mall_errands);
#endif
    }
  }
  return result;
}

} // namespace corncob::world
