#pragma once

#include <array>
#include <functional>
#include <optional>
#include <string>
#include <type_traits>
#include <vector>
#include "flight/continuous.h"
#include "flight/damage.h"
#include "flight/landing.h"
#include "game/actors.h"
#include "game/combat.h"
#include "game/dogfight.h"
#include "game/map_view.h"
#include "game/mission_builder.h"
#include "game/pilot_motion.h"
#include "game/portal.h"
#include "game/recorded_flight.h"
#include "game/rocket.h"
#include "game/slalom.h"
#include "game/sortie_clock.h"
#include "game/timing.h"
#include "game/vision.h"
#include "graphics/scene.h"
#include "resources/geometry_bank.h"
#include "resources/radio_messages.h"
#include "resources/world_scenery.h"
#include "world/world.h"

namespace corncob::game {

enum class player_mode {
  on_foot,
  in_aircraft,
  dead,
  captured,
  returned,
  rescued,
  earth_saved,
};

enum class action {
  throttle_up,
  throttle_down,
  toggle_flaps,
  toggle_autopilot,
  rocket,
  eject,
  parachute,
  toggle_remote,
  toggle_rear,
  toggle_cockpit,
  toggle_ground,
  toggle_look,
  toggle_map,
  call_rescue,
  toggle_messages,
  pause,
  drop_bomb,
  plant_charge,
  arm_charges,
  toggle_invulnerability,
  first_person,
  third_person,
};

struct view_input {
  bool left{false};
  bool right{false};
  bool up{false};
  bool down{false};
  bool below{false};
  bool modifier{false};
};

struct input_state {
  flight::control_input stick{};
  bool joystick_controlled{false};
  bool throttle_up{false};
  bool throttle_down{false};
  bool walk_forward{false};
  bool walk_backward{false};
  bool accelerated_walking{false};
  bool jump{false};
  bool drop_through{false};
  int16_t strafe{0};
  int16_t look_yaw{0};
  int16_t look_pitch{0};
  weapon_controls weapons{};
  view_input view{};
  map_input map{};
};

// One player: their person, aircraft, damage and view. What can be copied as plain memory is kept together, as the player
// selected changes several times a step, which costs the N64 far more a member at a time.
struct player_values {
  flight::aircraft_state aircraft;
  flight::damage_state damage;
  uint32_t last_wall_damage{0};
  std::optional<uint32_t> last_solid_damage;
  uint16_t sortie_flags{0};
  uint16_t aircraft_losses{0};
  world::object_type fatal_contact{world::object_type::count};
  bool airframe_destroyed{false};
  bool left_ground{false};
  flight::angular_response angular;
  flight::landing_state landing;
  person_state person;
  flight::continuous_state continuous;
  maths::motion_fraction person_fraction;
  vec2<double> tumble_fraction{0, 0};
  vec2<double> head_fraction{0, 0};
  double capture_fraction{0};
  vision_state vision;
  std::optional<unsigned int> controlled_aircraft;
  player_mode mode{player_mode::on_foot};
  bool reentry_allowed{false};
  bool remote{false};
  flight::control_input surface_stick{};                                       // Presentation only: the stick and pedals as the aircraft last took them.
  bool rear{true};
  bool cockpit{true};
  bool chase_view{false};
  bool ground_detail{true};
  bool look_mode{false};
  bool looking{false};
  bool walking{false};
  maths::angles head_angles;
  uint16_t orb_distortion{0};
  vec3<uint16_t> palette_phase{0, 0, 0};
  rocket_charge rocket_timer;
  portal_transfer pending_portal{portal_transfer::none};
  bool rocket_requested{false};
  bool low_altitude{false};
};
static_assert(std::is_trivially_copyable_v<player_values>);
struct player_state : player_values {
  alignas(player_values) std::vector<unsigned int> aircraft_contacts;          // So that none of it lies in the padding the values end with, which select swaps too.
  std::string notice;
};

// Where a player's aircraft starts.
struct start_place {
  maths::world_position position{0, 0, 0};
  maths::angles attitude{};
};

// The world and its player, whose own state it inherits, so that the two stay apart. With two players it holds the state of
// the selected one, and the other's beside it.
class session : private player_state {
#ifndef NDEBUG
  friend struct capture_access;                                                // Optional developer capture tool; absent from release builds.
#endif // NDEBUG
private:
  resources::geometry_bank const &geometry;
  world::theatre theatre;
  combat weapons;
  actors enemies;
  proximity_sound audible_proximity;
  maths::random_source &random;
  resources::particle_animation particles;
  std::vector<resources::solid_box> solids;                                    // the world's scenery boxes, where they stand
  aircraft_parking parking;
  flight::atmosphere atmosphere;
  double elapsed_phase{0};
  double pit_fraction{0};
  timing::frame_clock host_clock;
  bool paused{false};
  std::optional<map_view> map;
  std::optional<mission_builder> builder;
  std::optional<slalom_course> course;
  std::optional<recorded_flight> recording;
  unsigned int recorded_index{0};
  unsigned int recorded_ticks{0};
  bool recording_complete{false};
  bool experimental_clearance{false};
  bool beginner_flight{false};
  bool invincible{false};
  uint32_t fast_ticks{0};
  sortie_clock clock;
  uint16_t frame{0};
  bool messages{true};
  bool exit_warned{false};
  bool tower_request{false};
  bool visiting_tower{false};
  bool steering_warned{false};
  std::optional<resources::radio_notice> radio;
  bool free_on_foot{false};                                                    // Whether a pilot has walked in a step of this frame, not captured.
  std::optional<player_state> other;                                           // With two players, the one not selected; the selected one's is this.
  unsigned int selected{0};
  input_state second_input;
  std::optional<dogfight> match;
  std::array<start_place, 2> places;                                           // Where the match's players start.

  static bool out(player_state const &state) noexcept;
  player_state const &state_of(unsigned int player) const noexcept;
  player_state const *flown_by(unsigned int index) const noexcept;
  void each_state(std::function_ref<void(player_state &)> change);               // What holds for the whole game, for both players.
  bool on_foot_view(player_state const &state) const;
  void keep_or_lose_aircraft(player_state &state);
  bool remotely_flyable(player_state const &state) const;
  std::optional<unsigned int> place_aircraft(maths::world_position const &position);
  maths::world_position observer_of(player_state const &state) const;
  unsigned int nearer_player(maths::world_position const &position) const;
  void feel_enemies(actor_effects const &effects, flight::time_step step);
  void meet_world();
  void move_player(input_state const &input, actor_effects const &effects, flight::time_step step);
  void fire_weapons(input_state const &input, flight::time_step step);
  void report(input_state const &input, unsigned int previous_objectives, flight::time_step step);
  void advance_step(input_state const &input, flight::time_step step, std::optional<std::function_ref<void()>> draw_frame);
  void update_person_elapsed(input_state const &input, flight::time_step step);
  void update_aircraft(input_state const &input, flight::time_step step);
  void update_scenery();
  void update_person(input_state const &input, flight::time_step step);
  void find_surfaces();
  void check_aircraft_entry();
  void check_aircraft_collisions(flight::time_step step);
  bool touches_aircraft(player_state const &state, unsigned int index) const;
  void meet_object(unsigned int index, world::placed_object const &attacker, std::vector<unsigned int> &contacts, flight::time_step step);
  // What hits one of two players in a step: objects their aircraft touches and the other's rounds, each as it was when
  // found, and the other's aircraft (session_duel.cpp).
  struct blow {
    unsigned int index;
    world::placed_object object;
  };
  struct blows {
    std::vector<blow> contacts;
    std::vector<blow> rounds;
    std::optional<world::placed_object> target;                                // What of the player the rounds hit.
    bool rammed{false};
  };
  std::optional<uint32_t> last_ram;                                            // When the two aircraft last met.
  std::optional<world::placed_object> target(player_state const &state) const;
  std::array<blows, 2> find_blows();
  void suffer(blows const &found, flight::time_step step);
  static bool lost(player_state const &state) noexcept;
  bool may_fire(unsigned int player) const noexcept;
  void judge(flight::time_step step);
  void start_again(unsigned int player, start_place const &place);
  void keep_aircraft_out_of_solids(maths::world_position const &before, flight::time_step step);
  void keep_person_out_of_solids(maths::world_position const &before);
  void enter_portal(world::placed_object &portal, flight::time_step step);
  bool at_home(uint16_t maximum_distance = 4200) const;
  void enter_aircraft(unsigned int index);
  bool walks() const noexcept;
  static void drop_stick(input_state &input);
  void leave_aircraft();
  void retain_aircraft();
  void refresh_enemies();
  std::optional<world::placed_object> body(player_state const &state, bool on_foot) const;
  graphics::player_presence presence(player_state const &state, bool on_foot) const;
  std::optional<graphics::flown_aircraft> flown(bool on_foot) const;
  std::optional<graphics::aircraft_wake> wake() const;
  std::optional<graphics::surface_demand> surfaces() const;
  maths::world_position gun_aim() const;
  maths::world_position observer() const;                                      // camera().position, without the rest.

public:
  bool viewing_on_foot() const;                                                // The camera follows the pilot rather than the aircraft.
  session(resources::geometry_bank const &geometry, world::theatre theatre, bool reserve_aircraft = false);
  void press(action command);
  // A second player, aboard a standard aircraft standing at this place. Commands, readings and views are the selected
  // player's: the first's, 0, unless select says otherwise. Pausing pauses both. There is no map, radio or tower visit.
  void add_second_player(maths::world_position const &position, maths::angles attitude);
  bool two_players() const noexcept {
    return other.has_value();
  }
  void select(unsigned int player) noexcept;
  unsigned int selected_player() const noexcept {
    return selected;
  }
  // The selected player starts again, unhurt, aboard a new standard aircraft standing at this place with its engine off.
  // Throws if no aircraft can be placed.
  void start_in_aircraft(maths::world_position const &position, maths::angles attitude);
  // Has the two players fight, each in a new aircraft at their own place. Whoever loses theirs starts again, at the place
  // farther from the other. Once it is over the game is paused, and going on begins another.
  void begin_dogfight(std::array<start_place, 2> const &starts);
  dogfight const *contest() const noexcept;                                    // None unless they fight.
  bool lost_aircraft() const noexcept;                                         // Whether the selected player has lost theirs in it, and not started again.
  // The second player's controls for the steps that follow; those given to the steps are the first's, whoever is selected.
  void set_second_input(input_state const &input) {
    second_input = input;
  }
  session(session const &) = delete;
  session &operator=(session const &) = delete;
  session(session &&) = delete;
  session &operator=(session &&) = delete;
  void advance(input_state const &input, std::optional<std::function_ref<void()>> draw_frame = std::nullopt);
  void advance_time(input_state const &input, double seconds);
  double update_frame(double timestamp, input_state const &input, bool accelerated = false);
  maths::random_source &random_stream() noexcept;
  graphics::camera camera() const;                                             // Logical observer used by gameplay.
  // Presentation only; may follow behind the player, kept out of the models drawn, with the GPU's replacements if it draws them.
  graphics::camera render_camera(bool replacement_models = false) const;
  world::theatre const &world() const noexcept;
  player_mode player() const noexcept;
  flight::aircraft_state const &craft() const noexcept;
  flight::angular_response const &flight_response() const noexcept;
  person_state const &pilot() const noexcept;
  std::string const &message() const noexcept;
  uint32_t timer() const noexcept;
  void suspend_clock() noexcept;
  unsigned int frame_number() const noexcept;
  bool is_paused() const noexcept;
  unsigned int slalom_progress() const noexcept {
    return course ? course->progress() : 0;
  }
  bool autopilot_engaged() const noexcept;
  // The views' toggles, as their keys leave them, for buttons that show them.
  bool rear_mirror() const noexcept {
    return rear;
  }
  bool cockpit_shown() const noexcept {
    return cockpit;
  }
  bool ground_detail_shown() const noexcept {
    return ground_detail;
  }
  bool look_mode_on() const noexcept {
    return look_mode;
  }
  bool looking_around() const noexcept;
  bool walked_freely() const noexcept;
  bool chasing() const noexcept;
  bool in_map() const noexcept;
  bool in_builder() const noexcept;
  bool in_recording() const noexcept;
  void begin_builder();
  void begin_recording(std::span<uint8_t const> data);
  void edit(builder_command command);
  void builder_speed(unsigned int setting);
  bool messages_enabled() const noexcept;
  std::optional<resources::radio_notice> take_radio();
  bool request_exit();
  bool take_tower();
  void resume_from_tower();
  flight::damage_state const &aircraft_damage() const noexcept;
  sortie_statistics const &statistics() const noexcept;
  sound_cues const &sounds() const noexcept;
  proximity_sound const &proximity_sounds() const noexcept;
  bool remote_control() const noexcept;
  bool low_altitude_warning() const noexcept;
  unsigned int bomb_supply() const noexcept;
  uint8_t rocket_indicator_colour() const noexcept;
  void relocate(world::mission_start const &start);
  void set_invincible(bool value) noexcept;
  void set_beginner_flight(bool enabled) noexcept;
  void set_experimental_clearance(bool permitted) noexcept;
  // Puts the player in a new aircraft flying from position at speed, as the capture tool's flights and the game's --scene
  // start: the random stream seeded, invulnerable and without radio messages. Throws if no aircraft can be placed.
  void begin_scripted_flight(maths::world_position const &position, maths::angles attitude, int16_t speed, uint16_t throttle,
                             bool flaps, uint32_t seed, bool experimental = false);
  sortie_statistics results(bool aborted = false) const;
  world::theatre snapshot() const;
  bool finished() const noexcept;
  // For a throttle that slides, as the iOS app's does: sets it outright, where the throttle's own actions would move it.
  // Only that app uses these two. They are here, at the end of the header, so that the other ports' programs don't change by
  // a byte: the N64's holds the lines that inlined code is from.
  void set_throttle(unsigned int const setting) {
    unsigned int const before{aircraft.throttle};
    if(setting == before) return;
    press(setting > before ? action::throttle_up : action::throttle_down);
    if(aircraft.throttle == before) return;
    unsigned int const most{damage.maximum_throttle};
    aircraft.throttle = static_cast<uint16_t>(setting > most ? most : setting < 20 ? 20 : setting);
  }
  // How hot the selected player's weapons are, and the bombs left.
  weapon_supply const &supply() const noexcept {
    return weapons.supply();
  }
#ifndef N64
  // Whether the briefing's start can be taken as things are: one in the air from an aircraft, an errand's from anywhere.
  bool may_start_at(world::mission_start const &start) const noexcept {
    return mode == player_mode::in_aircraft || (start.sends_on != world::errand::none && mode == player_mode::on_foot);
  }
  // The errand the player is on, whose guide the view shows; none in an aircraft, and once it is won.
  world::errand on_errand() const noexcept {
    return errands.on;
  }
private:
  // The missions on foot, in a world that has them, for one player (session_errands.cpp).
  struct errand_progress {
    world::errand on{world::errand::none};
    bool won{false};                                                           // One has been, in this flight.
    std::array<std::optional<uint32_t>, 2> begun;                              // When each began, by the timer; its time is counted from then.
    struct kept_object {
      unsigned int index;
      world::placed_object object;
    };
    std::vector<kept_object> things;                                           // What stands for them, and the saucers at their posts, as the flight began.
  } errands;
  void keep_errand_things();
  void begin_errand(world::mission_start const &start);
  void go_on_errand(world::errand which);
  // One begun by what the player does, not from the briefing; the one they are on goes on.
  void meet_errand(world::errand which);
  // A charge about to be planted in reach of the parked saucer begins that errand, so that it is planted on it.
  void plan_burst();
  void leave_errand() noexcept;
  void win_errand(world::errand which, resources::radio_notice news);
  void send_saucers_back();
  void bring_aircraft_home();
  void advance_errands();
  std::optional<graphics::walking_guide> errand_guide(maths::angle heading) const;
#endif
  // Whether nothing can hurt the player on foot: invulnerable, or on an errand, which cannot be lost.
  bool unharmed_on_foot() const noexcept {
#ifndef N64
    if(errands.on != world::errand::none) return true;
#endif
    return invincible;
  }
};

} // namespace corncob::game
