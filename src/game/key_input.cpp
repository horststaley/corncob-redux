#include "game/key_input.h"
#include <cmath>
#include "game/timing.h"
#include "world/airfields.h"

namespace corncob::game {

namespace keys = platform::key;
using platform::key_action;

bool match_over(key_state const &state) noexcept {
  return state.game && state.game->contest() && state.game->contest()->over();
}

bool applies(control_binding const &binding, bool const walking) {
  return binding.context == control_context::both || binding.context == (walking ? control_context::walking : control_context::flight);
}

walking_keys held_walking_keys(std::function_ref<bool(control_id)> const down) {
  return {.left{down(control_id::turn_left)}, .right{down(control_id::turn_right)}, .up{down(control_id::look_up)}, .down{down(control_id::look_down)}};
}

void walk_by_keys(input_state &input, walking_keys const &held) noexcept {
  /// The session turns by the stick each of its steps: right for its roll, and up for its pitch
  auto deflection{[](double const degrees_per_second){
    return static_cast<int16_t>(std::lround(degrees_per_second * 65'536.0 / 360.0 * timing::seconds_per_step));
  }};
  if(held.turning()) input.stick.roll = static_cast<int16_t>((held.right - held.left) * deflection(key_turn_rate));
  if(held.looking()) input.stick.pitch = static_cast<int16_t>((held.up - held.down) * deflection(key_look_rate));
}

void activate_control(key_state &state, control_id const id) {
  auto &game{*state.game};
  switch(id) {
  case control_id::sound:
    state.sound_enabled = !state.sound_enabled;
    break;
  case control_id::autopilot:
    game.press(action::toggle_autopilot);
    break;
  case control_id::flaps:
    game.press(action::toggle_flaps);
    break;
  case control_id::rocket:
    game.press(action::rocket);
    break;
  case control_id::eject:
    game.press(action::eject);
    break;
  case control_id::parachute:
    game.press(action::parachute);
    break;
  case control_id::remote:
    game.press(action::toggle_remote);
    break;
  case control_id::rear:
    game.press(action::toggle_rear);
    break;
  case control_id::cockpit:
    game.press(action::toggle_cockpit);
    break;
  case control_id::first_person:
    game.press(action::first_person);
    break;
  case control_id::third_person:
    game.press(action::third_person);
    break;
  case control_id::ground:
    game.press(action::toggle_ground);
    break;
  case control_id::look:
    game.press(action::toggle_look);
    break;
  case control_id::map:
    game.press(action::toggle_map);
    break;
  case control_id::rescue:
    game.press(action::call_rescue);
    break;
  case control_id::messages:
    game.press(action::toggle_messages);
    break;
  case control_id::pause:
    if(match_over(state)) game.press(action::pause);                            // Another match begins.
    else state.front.show_menu(&game.world(), game.results());
    break;
  case control_id::bomb:
    game.press(action::drop_bomb);
    break;
  case control_id::charge:
    game.press(action::plant_charge);
    break;
  case control_id::detonate:
    game.press(action::arm_charges);
    break;
  default:
    break;
  }
}

void handle_letter(key_state &state, uint32_t const codepoint, int const key) {
  // One that comes without its key may be the repeat of any that is held.
  if(state.scripted || (key >= 0 ? state.bound_keys.test(static_cast<unsigned int>(key)) : state.bound_keys.any())) return;
  // The briefing scrolls by the keypad's arrows as keys, and not again by the digits they type.
  if(state.front.current_page() == interface_page::briefing && (key == keys::keypad_2 || key == keys::keypad_4 || key == keys::keypad_6 || key == keys::keypad_8)) return;
  state.front.character(codepoint);
}

void handle_button(key_state &state, int const button, key_action const change) {
  auto const index{static_cast<unsigned int>(button)};
  bool const consumed{state.consumed_button_releases.test(index)};
  state.consumed_button_releases.reset(index);
  if(change != key_action::release || consumed) return;
  bool const walking{state.game->player() == player_mode::on_foot && !state.game->remote_control()};
  for(auto const &binding : state.front.options().bindings) {
    if(applies(binding, walking) && binding.mouse == button) activate_control(state, binding.id);
  }
}

void handle_key(key_state &state, int const key, key_action const change, int const modifiers) {
  // A scene's flight, settings and saves stay as they are: no menu, control or window shortcut reaches them.
  if(state.scripted) {
    if(change != key_action::release) return;
    if(key == keys::letter('F') && (modifiers & platform::alt_modifier) != 0) state.frame_times_shown = !state.frame_times_shown;
    if(key == keys::escape) state.close_requested = true;
    return;
  }
  auto &game{state.game};
  auto &front{state.front};
  if(key >= 0 && state.bound_keys.test(static_cast<unsigned int>(key))) {
    // Held, it comes again as pressed where the platform tells no repeat from a press.
    if(change != key_action::release) return;
    state.bound_keys.reset(static_cast<unsigned int>(key));
  }
  if(key >= 0 && change == key_action::release && state.consumed_key_releases.test(static_cast<unsigned int>(key))) {
    state.consumed_key_releases.reset(static_cast<unsigned int>(key));
    return;
  }
  if((key == keys::enter || key == keys::keypad_enter) && (modifiers & platform::alt_modifier) != 0) {
    if(change == key_action::press) {
      front.set_fullscreen(!front.options().fullscreen);
      state.consumed_key_releases.set(static_cast<unsigned int>(key));
    }
    return;
  }
  if(front.capturing_binding()) {
    if(change == key_action::press) {
      front.bind_input(key);
      if(key >= 0) {
        state.bound_keys.set(static_cast<unsigned int>(key));
        state.consumed_key_releases.set(static_cast<unsigned int>(key));
      }
    }
    return;
  }
  if(front.current_page() == interface_page::briefing && change != key_action::release) {
    /// DOS consumes presses and repeats; a closing reader must not pass the matching release into flight
    using enum interface_command;
    if(key < 0 || (key >= keys::left_shift && key <= keys::right_super)) return;
    state.consumed_key_releases.set(static_cast<unsigned int>(key));
    if((modifiers & platform::control_modifier) != 0 && key >= keys::letter_a && key <= keys::letter_z) {
      front.character(static_cast<uint32_t>(key - keys::letter_a + 1));
      return;
    }
    switch(key) {
    case keys::up:
    case keys::left:
    case keys::keypad_4:
    case keys::keypad_8:
      front.command(up);
      break;
    case keys::down:
    case keys::right:
    case keys::keypad_2:
    case keys::keypad_6:
      front.command(down);
      break;
    case keys::home:
    case keys::keypad_7:
      front.command(home);
      break;
    case keys::end:
    case keys::keypad_1:
      front.command(end);
      break;
    case keys::page_up:
    case keys::keypad_9:
      front.command(page_up);
      break;
    case keys::page_down:
    case keys::keypad_3:
      front.command(page_down);
      break;
    case keys::enter:
    case keys::keypad_enter:
      front.command(accept);
      break;
    case keys::escape:
    case keys::backspace:
      front.command(cancel);
      break;
    case keys::function(1):
      front.show_boss();
      break;
    default:
      front.command(any_key);
      break;
    }
    return;
  }
  if(change != key_action::release) return;
  if(!front.in_flight()) {
    using enum interface_command;
    if(front.current_page() == interface_page::help && (key == keys::letter('P') || key == keys::escape)) {
      if(game->is_paused()) game->press(action::pause);
      front.command(cancel);
      return;
    }
    if(front.current_page() == interface_page::radio) {
      if(key == keys::letter('O') && game->messages_enabled()) game->press(action::toggle_messages);
      front.command(accept);
      return;
    }
    if(front.current_page() == interface_page::boss) {
      /// Modifier releases do not produce a DOS input character and must not dismiss the disguise
      if(key < keys::left_shift || key > keys::right_super) front.command(accept);
      return;
    }
    switch(key) {
    case keys::up:
      front.command(up);
      break;
    case keys::down:
      front.command(down);
      break;
    case keys::left:
      front.command(previous);
      break;
    case keys::right:
      front.command(next);
      break;
    case keys::insert:
      front.command(details);
      break;
    case keys::home:
      front.command(home);
      break;
    case keys::end:
      front.command(end);
      break;
    case keys::page_up:
      front.command(page_up);
      break;
    case keys::page_down:
      front.command(page_down);
      break;
    case keys::enter:
    case keys::keypad_enter:
      front.command(accept);
      break;

    case keys::space:
      if(!front.editing_name() && (front.current_page() == interface_page::help
          || front.current_page() == interface_page::title || front.current_page() == interface_page::story
          || front.current_page() == interface_page::high_scores || front.current_page() == interface_page::notice)) front.command(accept);
      break;
    case keys::backspace:
      front.command(backspace);
      break;
    case keys::escape:
      front.command(cancel);
      break;
    case keys::function(4):
      front.command(help);
      break;
    default:
      break;
    }
    return;
  }
  if(game->in_recording() && key == keys::escape) {
    front.leave_sortie();
    return;
  }
  if(game->in_builder()) {
    using enum builder_command;
    if(key >= keys::digit_0 + 1 && key <= keys::digit_0 + 8) game->builder_speed(static_cast<unsigned int>(key - keys::digit_0));
    switch(key) {
    case keys::left_shift:
      game->edit(cursor);
      break;
    case keys::left_control:
      game->edit(hide_cursor);
      break;
    case keys::letter('C'):
      game->edit(create);
      break;
    case keys::space:
      game->edit(select);
      break;
    case keys::letter('D'):
      game->edit(erase);
      break;
    case keys::equal:
      game->edit(next_type);
      break;
    case keys::minus:
      game->edit(previous_type);
      break;
    case keys::right_bracket:
      game->edit(next_quality);
      break;
    case keys::left_bracket:
      game->edit(previous_quality);
      break;
    case keys::function(9):
      game->edit(special);
      break;
    case keys::function(10):
      game->edit(complete);
      break;
    case keys::caps_lock:
      game->edit(level);
      break;
    case keys::letter('H'):
      game->edit((modifiers & platform::alt_modifier) != 0 ? remember_height : lock_height);
      break;
    case keys::letter('B'):
    case keys::letter('M'):
    case keys::escape:
      game->edit(map);
      break;
    case keys::function(5):
      front.leave_sortie();
      break;
    default:
      break;
    }
    return;
  }
  if(game->in_map()) {
    for(auto const &binding : front.options().bindings) {
      if(binding.id == control_id::map && binding.matches_key(key)) {
        game->press(action::toggle_map);
        return;
      }
    }
    if(key == keys::escape || key == keys::letter('M') || key == keys::enter || key == keys::keypad_enter || key == keys::space) game->press(action::toggle_map);
    return;
  }
  if(key == keys::letter('C') && (modifiers & platform::control_modifier) != 0) {
    front.abort_sortie();
    return;
  }
  // One of two players has no invulnerability, and neither has a tower to call or a career to score.
  if(game->two_players() && (key == keys::function(2) || key == keys::function(3)
    || (key == keys::letter('I') && (modifiers & platform::alt_modifier) != 0))) return;
  if(key == keys::letter('I') && (modifiers & platform::alt_modifier) != 0) {
    game->press(action::toggle_invulnerability);
    return;
  }
  if(key == keys::letter('F') && (modifiers & platform::alt_modifier) != 0) {
    state.frame_times_shown = !state.frame_times_shown;
    return;
  }
  if(key == keys::escape) {
    if(match_over(state)) front.leave_sortie();
    else front.show_menu(&game->world(), game->results());
    return;
  }
  if(key == keys::function(1)) {
    front.show_boss();
    return;
  }
  if(key == keys::function(2)) {
    front.show_intelligence(game->world(), world::nearest_airfield(game->world(), game->camera().position), game->player() == player_mode::in_aircraft);
    return;
  }
  if(key == keys::function(3)) {
    auto const &world{game->world()};
    front.show_current_score(game->results(), world.slalom ? "Slalom" : world.training ? "Training mission" : "");
    return;
  }
  if(key == keys::function(4)) {
    front.show_flight_help(game->player() == player_mode::on_foot && !game->remote_control());
    return;
  }
  bool const walking{game->player() == player_mode::on_foot && !game->remote_control()};
  for(auto const &binding : front.options().bindings) {
    if(applies(binding, walking) && binding.matches_key(key)) activate_control(state, binding.id);
  }
}

} // namespace corncob::game
