#include "resources/assets.h"
#include <cstdlib>
#include <memory>
#include <libdragon.h>

// The PC build embeds the assets in the program. Here they stay on the cartridge, in its DragonFS, and each is read into
// memory the first time the game asks for it, then kept: nothing is read that the flight never uses.
namespace corncob::resources {

namespace {

struct loaded_asset {
  std::unique_ptr<uint8_t[]> bytes;
  std::size_t size{0};
  bool loaded{false};
};

std::span<uint8_t const> load(char const *const path, loaded_asset &asset) noexcept {
  if(!asset.loaded) {
    int const handle{dfs_open(path)};
    assertf(handle >= 0, "Asset %s is missing from the cartridge (%d)", path, handle);
    int const size{dfs_size(static_cast<uint32_t>(handle))};
    asset.bytes = std::make_unique_for_overwrite<uint8_t[]>(static_cast<std::size_t>(size));
    int const read{dfs_read(asset.bytes.get(), 1, size, static_cast<uint32_t>(handle))};
    assertf(read == size, "Asset %s read %d of %d bytes", path, read, size);
    dfs_close(static_cast<uint32_t>(handle));
    asset.size = static_cast<std::size_t>(size);
    asset.loaded = true;
    debugf("Read %s from the cartridge, %d bytes\n", path, size);
  }
  return {asset.bytes.get(), asset.size};
}

} // anonymous namespace

#define CORNCOB_N64_ASSET(name, path) \
  std::span<uint8_t const> name##_asset() noexcept { \
    static loaded_asset asset; \
    return load(path, asset); \
  }

CORNCOB_N64_ASSET(documentation, "documentation.dat")
CORNCOB_N64_ASSET(front_end, "front_end.dat")
CORNCOB_N64_ASSET(other_worlds, "other_worlds.dat")
CORNCOB_N64_ASSET(cockpit, "cockpit.img")
CORNCOB_N64_ASSET(engine_data, "engine.dat")
CORNCOB_N64_ASSET(white_sands, "white_sands.cct")
CORNCOB_N64_ASSET(morning, "morning.cct")
CORNCOB_N64_ASSET(dusk, "dusk.cct")
CORNCOB_N64_ASSET(wasteland, "wasteland.cct")
CORNCOB_N64_ASSET(white_sands_briefing, "white_sands.twr")
CORNCOB_N64_ASSET(morning_briefing, "morning.twr")
CORNCOB_N64_ASSET(dusk_briefing, "dusk.twr")
CORNCOB_N64_ASSET(wasteland_briefing, "wasteland.twr")
CORNCOB_N64_ASSET(control_tower_model, "models/control_tower.model")
CORNCOB_N64_ASSET(aircraft_model, "models/aircraft.model")
CORNCOB_N64_ASSET(generator_orb_model, "models/generator_orb.model")
CORNCOB_N64_ASSET(radar_dish_model, "models/radar_dish.model")
CORNCOB_N64_ASSET(radar_base_model, "models/radar_base.model")
CORNCOB_N64_ASSET(platform_model, "models/platform.model")
CORNCOB_N64_ASSET(survey_marker_model, "models/survey_marker.model")
CORNCOB_N64_ASSET(tower_doorway_model, "models/tower_doorway.model")
CORNCOB_N64_ASSET(experimental_aircraft_model, "models/experimental_aircraft.model")
CORNCOB_N64_ASSET(rescue_van_model, "models/rescue_van.model")
CORNCOB_N64_ASSET(cobworks_world, "worlds/cobworks/cobworks.cct")
CORNCOB_N64_ASSET(cobworks_briefing, "worlds/cobworks/cobworks.twr")
CORNCOB_N64_ASSET(cobworks_scenery, "worlds/cobworks/cobworks.scenery")
CORNCOB_N64_ASSET(cobworks_alien_model, "worlds/cobworks/alien.model")
CORNCOB_N64_ASSET(cobworks_vacuum_model, "worlds/cobworks/vacuum.model")
CORNCOB_N64_ASSET(snowmall_world, "worlds/snowmall/snowmall.cct")
CORNCOB_N64_ASSET(snowmall_briefing, "worlds/snowmall/snowmall.twr")
CORNCOB_N64_ASSET(snowmall_scenery, "worlds/snowmall/snowmall.scenery")

#undef CORNCOB_N64_ASSET

} // namespace corncob::resources
