#pragma once

#include <cstdint>
#include <span>

namespace corncob::resources {

std::span<uint8_t const> documentation_asset() noexcept;
std::span<uint8_t const> front_end_asset() noexcept;
std::span<uint8_t const> other_worlds_asset() noexcept;
std::span<uint8_t const> cockpit_asset() noexcept;
std::span<uint8_t const> title_music_asset() noexcept;
std::span<uint8_t const> riding_music_asset() noexcept;
std::span<uint8_t const> dreams_music_asset() noexcept;
std::span<uint8_t const> voyage_music_asset() noexcept;
std::span<uint8_t const> heavens_music_asset() noexcept;
std::span<uint8_t const> daybreak_music_asset() noexcept;
std::span<uint8_t const> engine_data_asset() noexcept;
std::span<uint8_t const> white_sands_asset() noexcept;
std::span<uint8_t const> morning_asset() noexcept;
std::span<uint8_t const> dusk_asset() noexcept;
std::span<uint8_t const> wasteland_asset() noexcept;

std::span<uint8_t const> white_sands_briefing_asset() noexcept;
std::span<uint8_t const> morning_briefing_asset() noexcept;
std::span<uint8_t const> dusk_briefing_asset() noexcept;
std::span<uint8_t const> wasteland_briefing_asset() noexcept;

// Replacement models made for the fork, as text: see docs/replacement-models.md.
std::span<uint8_t const> control_tower_model_asset() noexcept;
std::span<uint8_t const> aircraft_model_asset() noexcept;
std::span<uint8_t const> generator_orb_model_asset() noexcept;
std::span<uint8_t const> radar_dish_model_asset() noexcept;
std::span<uint8_t const> radar_base_model_asset() noexcept;
std::span<uint8_t const> platform_model_asset() noexcept;
std::span<uint8_t const> survey_marker_model_asset() noexcept;
std::span<uint8_t const> tower_doorway_model_asset() noexcept;
std::span<uint8_t const> experimental_aircraft_model_asset() noexcept;
std::span<uint8_t const> rescue_van_model_asset() noexcept;

// COBWORKS, GEN-94's store, the Other World other_worlds/cobworks: see docs/cobworks.
std::span<uint8_t const> cobworks_world_asset() noexcept;
std::span<uint8_t const> cobworks_briefing_asset() noexcept;
std::span<uint8_t const> cobworks_scenery_asset() noexcept;
// Its own models of the original's alien and ground vehicle, drawn in their place in this world alone.
std::span<uint8_t const> cobworks_alien_model_asset() noexcept;
std::span<uint8_t const> cobworks_vacuum_model_asset() noexcept;

// Stanfrost Shopping Center, GEN-245's mall at Christmas, the Other World other_worlds/snowmall: see docs/snowmall.
std::span<uint8_t const> snowmall_world_asset() noexcept;
std::span<uint8_t const> snowmall_briefing_asset() noexcept;
std::span<uint8_t const> snowmall_scenery_asset() noexcept;
// Its own models: the presents to find and the saucer that has landed
std::span<uint8_t const> snowmall_present_model_asset() noexcept;
std::span<uint8_t const> snowmall_parked_saucer_model_asset() noexcept;

} // namespace corncob::resources
