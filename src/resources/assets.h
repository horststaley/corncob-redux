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
std::span<uint8_t const> runway_end_model_asset() noexcept;
std::span<uint8_t const> runway_end_1_model_asset() noexcept;
std::span<uint8_t const> generator_orb_model_asset() noexcept;
std::span<uint8_t const> radar_dish_model_asset() noexcept;
std::span<uint8_t const> radar_base_model_asset() noexcept;
std::span<uint8_t const> platform_model_asset() noexcept;
std::span<uint8_t const> survey_marker_model_asset() noexcept;
std::span<uint8_t const> tower_doorway_model_asset() noexcept;
std::span<uint8_t const> experimental_aircraft_model_asset() noexcept;
std::span<uint8_t const> rescue_van_model_asset() noexcept;
// GEN-74 prototype: direction A's faithful models, kept only until the owner chooses a direction.
std::span<uint8_t const> faithful_control_tower_model_asset() noexcept;
std::span<uint8_t const> faithful_platform_model_asset() noexcept;
std::span<uint8_t const> faithful_survey_marker_model_asset() noexcept;
std::span<uint8_t const> faithful_tower_doorway_model_asset() noexcept;
std::span<uint8_t const> faithful_rescue_van_model_asset() noexcept;

} // namespace corncob::resources
