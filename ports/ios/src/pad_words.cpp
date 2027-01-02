#include "pad_words.h"

namespace corncob::ios {

namespace {

using control = game::touch_words::control;
using enum game::touch_words::shape;

// How the device flies and walks by its tilt. Kept apart, as these change with the tilt itself.
control const flight_tilt{tilt, "TILT", "Turn the device like a wheel to roll. Tip its top towards you to climb, away to dive."};
std::vector<control> const walking_tilt{
  {tilt, "TURN", "Or tilt to a side, or push one side away, and hold: you keep turning until level."},
  {tilt, "LOOK", "Or tip its top well towards you to look up, away to look down."},
};
control const level{button, "LEVEL", "Makes the way you hold the device now the middle of the tilt."};
control const walking_level{button, "LEVEL", "Levels a view you tilted or dragged, and makes how you now hold the device the middle."};
control const menu{button, "MENU", "Pauses, for the options and to end the sortie."};
control const more{button, "MORE", "Opens and closes the rest of the buttons, below:"};

} // anonymous namespace

game::touch_words pad_words() {
  using enum resources::radio_notice;
  game::touch_words words;
  words.flying = {
    flight_tilt,
    level,
    {slider_up, "THROTTLE", "At the left edge. Drag it up for more power; it stays where you leave it."},
    {slider_up, "BRAKE", "The throttle's foot. Hold the slider pulled down to it to stop on the ground."},
    {slider_across, "RUDDER", "Drag it sideways to swing the nose, and to steer on the ground. It centres itself."},
    {round, "GUNS", "Fires for as long as you hold it."},
    {round, "CANNON", "The heavy cannon, for as long as you hold it."},
    {round, "MISSILE", "Launches a missile. The number is how many are ready."},
    {round, "BOMB", "Drops a bomb. The number is how many are left."},
    {button, "FLAPS", "Lowers the flaps to fly slowly, and raises them."},
    {button, "AUTO", "The autopilot."},
    {button, "FAST", "Time passes faster while you hold it."},
    {button, "VIEW", "The cockpit, or the camera behind the aircraft."},
    menu,
    more,
    {button, "ROCKET", "The rocket booster, for height and speed in need."},
    {button, "EJECT", "Leaves the aircraft, in the air too."},
    {button, "CHUTE", "Opens the parachute."},
    {button, "LOOK", "Looks around, by the tilt."},
    {button, "REAR", "A mirror, in the view from behind."},
    {button, "PANEL", "Shows the cockpit, or the view alone."},
    {button, "MAP", "The map, and out of it again."},
    {button, "RADIO", "Turns the radio's messages off and on."},
    {button, "GROUND", "How much of the ground is drawn."},
    {button, "REMOTE", "Flies the remote aircraft."},
    {button, "SOUND", "Turns the sounds off and on."},
    {button, "MISSION", "The tower's briefing, and where its missions start."},
    {button, "SCORE", "What the flight has scored so far."},
    {button, "HELP", "This page."},
  };
  words.walking = {
    {round, "WALK", "The stick at the left thumb: push it the way to go. It starts wherever your thumb lands."},
    {round, "DRAG", "Drag a finger on the picture to turn, and to look up and down."},
  };
  words.walking.insert(words.walking.end(), walking_tilt.begin(), walking_tilt.end());
  words.walking.insert(words.walking.end(), {
    walking_level,
    {round, "FIRE", "The pistol, for as long as you hold it. Move that finger to aim."},
    {round, "JUMP", "Jumps."},
    {round, "PLANT", "Plants your charge. It is dim once you have none."},
    {round, "BOOM", "Sets off the charge you planted. It shows while one waits."},
    {round, "DROP", "Drops through what you stand on. It shows while you can."},
    {button, "FAST", "You walk faster while you hold it."},
    {button, "VIEW", "Your own eyes, or the camera behind you."},
    menu,
    more,
    {button, "RESCUE", "Calls the rescue van."},
    {button, "CHUTE", "Opens the parachute."},
    {button, "MAP", "The map, and out of it again."},
    {button, "RADIO", "Turns the radio's messages off and on."},
    {button, "GROUND", "How much of the ground is drawn."},
    {button, "REMOTE", "Flies the remote aircraft, from where you stand."},
    {button, "MISSION", "The tower's briefing."},
    {button, "SCORE", "What the flight has scored so far."},
    {button, "HELP", "This page."},
  });
  // In place of the lines the original has, one fewer than its box holds.
  words.radio = {
    {choose_mission, {"  MORE, then MISSION, has your", "  missions, or fly from here."}},
    {training, {"  Your mission is 10 miles North", "  MORE, then HELP: the controls"}},
    {objective_complete, {"   Congratulations for completing a mission objective!", "", "  Follow the homing pointer which runs along the bottom",
                          "  of your viewscreen to your airstrip to get credit; Or", "  go for the points: MORE, then MISSION, has others."}},
    {map_instructions, {"                    Map mode instructions", "", "    The map view looks down from a height of 65 miles.",
                        "  The big blinking white dot is your plane.  The smaller", "  blinking dots are survey markers.  Most objects aren't",
                        "  visible from 65 miles.", "", "  MORE, then MAP, leaves the map, and so does MENU."}},
    {low_altitude, {"              Low Altitude Warning!!!!!", "", "  Your plane is lower than 150 feet from the ground.", "  You are in great danger of slamming into the turf.",
                    "  Level your plane out, and tip the top of the device", "  towards you to pull your nose up.  MORE, then RADIO,", "  turns these messages off."}},
    {leave_aircraft, {"       Premature End of Mission Warning!!!!!", "", "  You must return to your airstrip to avoid a low score", "  and a lost plane.  You can find the airstrip by",
                      "  following the homing pointer on the bottom of your", "  view screen.  The radar dish blinks when you are", "  close enough to home."}},
    {leave_on_foot, {"       Premature End of Mission Warning!!!!!", "", "  You must call the rescue van to avoid a low score:", "  MORE, then RESCUE.  The van will approach from the",
                     "  direction of the homing pointer on the bottom of your", "  view screen.  It is your responsibility to ensure", "  the van has a clear path."}},
    {ground_steering, {"  On the ground, you must steer your plane with the", "  rudder: drag RUDDER sideways.  To stop, pull the", "  throttle down to BRAKE and hold it there.",
                       "  MORE, then RADIO, turns these messages off."}},
    {parked_saucer, {"                 Parked Saucer", "", "  The screen points to the empty saucer. Stand by it,", "  and tap PLANT to plant your charge. Get clear, then",
                     "  tap BOOM to set it off."}},
  };
  return words;
}

} // namespace corncob::ios
