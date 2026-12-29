#include "touch_pad.h"
#include "flight_views.h"
#include "menu_settings.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <map>
#include <utility>

using corncob::game::control_id;
using corncob::ios::control_set;
using corncob::ios::full_throttle;
using corncob::ios::idle_throttle;
using corncob::ios::menu_place;
using corncob::ios::pad_button;
using corncob::ios::pad_context;
using corncob::ios::pad_key;
using corncob::ios::pad_scene;
using corncob::ios::pad_tap;

namespace corncob::ios {

bool pad_scene::operator==(pad_scene const &other) const {
  return context == other.context && typing == other.typing && back == other.back && settings == other.settings && sensitivity == other.sensitivity
    && available == other.available && lit == other.lit && chasing == other.chasing && pages == other.pages && CGRectEqualToRect(gauges, other.gauges);
}

bool held_control(control_id const id) {
  /// The controls the game reads as keys held each frame; the rest act once, as their keys do when released
  using enum control_id;
  switch(id) {
  case roll_left:
  case roll_right:
  case pitch_up:
  case pitch_down:
  case rudder_left:
  case rudder_right:
  case brakes:
  case throttle_up:
  case throttle_down:
  case forward:
  case backward:
  case strafe_left:
  case strafe_right:
  case jump:
  case drop_through:
  case gun:
  case pistol:
  case cannon:
  case missile:
  case fast_forward:
    return true;
  default:
    return false;
  }
}

} // namespace corncob::ios

namespace {

// A finger that went down on a button, whether it is still on it, and how long it has been on it, by the system's uptime.
struct finger {
  pad_tap id;
  bool on;
  NSTimeInterval on_since;
  NSTimeInterval began;
  NSTimeInterval held{0};
  NSTimeInterval held_until(NSTimeInterval const now) const {return held + (on ? now - on_since : 0);}
};

// A button to lay out, taller than the rest if tall.
struct item {
  pad_tap id;
  char const *label;
  bool tall{false};
};

item control(control_id const id, char const *const label, bool const tall = false) {
  return {{pad_button::control, id}, label, tall};
}

item button(pad_button const which, char const *const label) {
  return {{which}, label};
}

// Whether the button changes a setting, which a stray touch mustn't.
bool changes_setting(pad_button const which) {
  return which == pad_button::sensitivity || which == pad_button::telemetry || which == pad_button::sending;
}

// A column of buttons at an edge of the screen: some from the top down, the rest from the bottom up.
struct column {
  std::vector<item> top;
  std::vector<item> bottom;                                                    // From the bottom up.
};

// The buttons for walking: columns from the left and right edges inwards, a row across the middle of the top, and the
// pop-out's.
struct layout {
  std::vector<column> left;
  std::vector<column> right;
  std::vector<item> middle;
  std::vector<item> more;
};

// Flight's buttons along the top, in the order lay_out_flight has their places, and its pop-out: the controls used less,
// with the pages F2, F3 and F4 show, the mission, the score and help.
std::vector<item> flight_row() {
  using enum control_id;
  return {button(pad_button::recentre, "LEVEL"), control(flaps, "FLAPS"), control(autopilot, "AUTO"), control(fast_forward, "FAST"), button(pad_button::more, "MORE"),
          button(pad_button::view, "VIEW"), button(pad_button::menu, "MENU")};
}
std::vector<item> flight_more() {
  using enum control_id;
  return {control(rocket, "ROCKET"), control(eject, "EJECT"), control(parachute, "CHUTE"), control(look, "LOOK"), control(rear, "REAR"),
          control(cockpit, "PANEL"), control(map, "MAP"), control(messages, "RADIO"), control(ground, "GROUND"), control(remote, "REMOTE"),
          control(sound, "SOUND"), button(pad_button::mission, "MISSION"), button(pad_button::score, "SCORE"), button(pad_button::help, "HELP")};
}

// The weapons at the right thumb, by their views.
struct weapon {
  control_id id;
  corncob::ios::weapon_drawing drawing;
  char const *label;
  menu_place corncob::ios::flight_layout::*place;
};
std::array<weapon, 4> constexpr weapons{{
  {control_id::gun, corncob::ios::weapon_drawing::guns, "GUNS", &corncob::ios::flight_layout::guns},
  {control_id::missile, corncob::ios::weapon_drawing::missile, "MISSILE", &corncob::ios::flight_layout::missile},
  {control_id::cannon, corncob::ios::weapon_drawing::cannon, "CANNON", &corncob::ios::flight_layout::cannon},
  {control_id::bomb, corncob::ios::weapon_drawing::bomb, "BOMB", &corncob::ios::flight_layout::bomb},
}};

layout walking_layout() {
  /// Walking and strafing under the left thumb, the pistol, jumping and the charges under the right
  using enum control_id;
  return {
    .left{
      {.top{button(pad_button::recentre, "LEVEL")}, .bottom{control(strafe_left, "\u25C0")}},
      {.bottom{control(backward, "\u25BC"), control(forward, "\u25B2")}},
      {.bottom{control(strafe_right, "\u25B6")}},
    },
    .right{
      {.top{button(pad_button::menu, "MENU")}, .bottom{control(pistol, "FIRE", true), control(jump, "JUMP")}},
      {.top{button(pad_button::view, "VIEW")}, .bottom{control(drop_through, "DROP"), control(charge, "PLANT"), control(detonate, "BOOM")}},
    },
    .middle{control(fast_forward, "FAST"), button(pad_button::more, "MORE")},
    .more{control(rescue, "RESCUE"), control(parachute, "CHUTE"), control(map, "MAP"), control(messages, "RADIO"), control(ground, "GROUND"),
          control(remote, "REMOTE"), button(pad_button::mission, "MISSION"), button(pad_button::score, "SCORE"), button(pad_button::help, "HELP")},
  };
}

// Whether a button applies now: a control among those that do, VIEW with either view, and the pages where they show.
bool available(item const &each, control_set const &applies, bool const pages) {
  auto has{[&](control_id const id){return applies.test(static_cast<std::size_t>(id));}};
  switch(each.id.button) {
  case pad_button::control:
    return has(each.id.control);
  case pad_button::view:
    return has(control_id::first_person) || has(control_id::third_person);
  case pad_button::mission:
  case pad_button::score:
  case pad_button::help:
    return pages;
  default:
    return true;
  }
}

// The layout with the buttons that don't apply now left out, and MORE too if the pop-out would be empty.
layout available(layout chosen, control_set const &applies, bool const pages) {
  auto keep{[&](std::vector<item> &items){
    std::erase_if(items, [&](item const &each){return !available(each, applies, pages);});
  }};
  for(auto *const side : {&chosen.left, &chosen.right}) {
    for(auto &each : *side) {
      keep(each.top);
      keep(each.bottom);
    }
  }
  keep(chosen.more);
  keep(chosen.middle);
  if(chosen.more.empty()) std::erase_if(chosen.middle, [](item const &each){return each.id.button == pad_button::more;});
  return chosen;
}

CGRect rectangle(menu_place const &place) {
  return CGRectMake(place.left, place.top, place.width, place.height);
}

// What VoiceOver says for a button: its label, or more where that is a sign or cut short.
NSString *spoken(pad_key const &key) {
  switch(key.id.button) {
  case pad_button::recentre: return @"Level the tilt";
  case pad_button::up: return @"Up";
  case pad_button::down: return @"Down";
  case pad_button::left: return @"Left";
  case pad_button::right: return @"Right";
  case pad_button::keyboard: return @"Keyboard";
  case pad_button::control: break;
  default: return [NSString stringWithUTF8String:key.label.c_str()].localizedCapitalizedString;
  }
  switch(key.id.control) {
  case control_id::gun: return @"Guns";
  case control_id::missile: return @"Missile";
  case control_id::cannon: return @"Cannon";
  case control_id::bomb: return @"Bomb";
  case control_id::autopilot: return @"Autopilot";
  case control_id::fast_forward: return @"Fast forward";
  case control_id::parachute: return @"Parachute";
  case control_id::look: return @"Look around";
  case control_id::rear: return @"Rear-view mirror";
  case control_id::messages: return @"Radio messages";
  case control_id::ground: return @"Ground detail";
  case control_id::remote: return @"Remote control";
  case control_id::forward: return @"Walk forward";
  case control_id::backward: return @"Walk back";
  case control_id::strafe_left: return @"Step left";
  case control_id::strafe_right: return @"Step right";
  case control_id::charge: return @"Plant a charge";
  case control_id::detonate: return @"Detonate the charges";
  default: return [NSString stringWithUTF8String:key.label.c_str()].localizedCapitalizedString;
  }
}

double heights(std::vector<item> const &items) {
  double total{0};
  for(auto const &each : items) total += each.tall ? 1.4 : 1.0;
  return total;
}

} // namespace

namespace corncob::ios {

pad_buttons every_pad_button(bool const sends) {
  pad_buttons found;
  auto note{[](std::vector<pad_tap> &into, pad_tap const tap){
    if(std::ranges::find(into, tap) == into.end()) into.push_back(tap);
  }};
  using enum pad_button;
  for(pad_tap const slid : {pad_tap{throttle}, pad_tap{control, control_id::brakes}, pad_tap{rudder}}) note(found.every, slid);
  for(weapon const &each : weapons) note(found.every, {control, each.id});
  for(item const &one : flight_row()) note(found.every, one.id);
  layout const walked{walking_layout()};
  for(auto const *const side : {&walked.left, &walked.right}) {
    for(column const &each : *side) {
      for(item const &one : each.top) note(found.every, one.id);
      for(item const &one : each.bottom) note(found.every, one.id);
    }
  }
  for(item const &one : walked.middle) note(found.every, one.id);
  for(auto const &more : {flight_more(), walked.more}) {
    for(item const &one : more) {
      note(found.every, one.id);
      note(found.popped, one.id);
    }
  }
  for(pad_button const which : {up, down, left, right, accept, back, keyboard, sensitivity, telemetry}) note(found.every, {which});
  if(sends) note(found.every, {sending});
  return found;
}

} // namespace corncob::ios

// What VoiceOver finds of the pad, which draws its buttons itself: what it says, and for the throttle, what steps it.
@interface CorncobPadElement : UIAccessibilityElement
@property(nonatomic, copy) NSString *(^said)(void);
@property(nonatomic, copy) void (^stepped)(int steps);
@end

@implementation CorncobPadElement
- (NSString *)accessibilityValue {
  return self.said ? self.said() : nil;
}
- (void)accessibilityIncrement {
  if(self.stepped) self.stepped(1);
}
- (void)accessibilityDecrement {
  if(self.stepped) self.stepped(-1);
}
@end

@implementation CorncobTouchPad {
  std::vector<pad_key> keys;
  std::map<UITouch *, finger> fingers;                                         // Each finger that went down on a button.
  std::vector<pad_tap> taps;
  pad_scene scene;
  BOOL more;                                                                   // The pop-out is open.
  pad_context played;                                                          // Flight or walking, as last shown; menus before.
  CGRect tray;                                                                 // Behind the pop-out's buttons; null when shut.
  corncob::ios::settings_guard guard;                                          // Of the buttons that change a setting.
  UILabel *notice;                                                             // What announce: says, over everything.
  // The flight controls: each slider with its finger and the place it is at, null where it isn't shown.
  corncob::ios::flight_readings readings;
  corncob::ios::throttle_slider throttle;
  corncob::ios::rudder_slider rudder;
  UITouch *on_throttle;
  UITouch *on_rudder;
  CGRect throttle_place;
  CGRect rudder_place;
  corncob::ios::slides_shown posed;
  int steps_asked;                                                             // Of the throttle, by VoiceOver.
  bool asked_throttle;                                                         // By a finger or VoiceOver, this frame.
  CorncobThrottleView *throttle_view;
  CorncobRudderView *rudder_view;
  std::array<CorncobWeaponView *, weapons.size()> weapon_views;
  // Taps felt on an iPhone, nil on an iPad, which has none.
  UIImpactFeedbackGenerator *thud;
  UISelectionFeedbackGenerator *click;
  bool felt_braking;
  // This branch's trial.
  std::array<UIImageView *, 2 + weapons.size()> pictures;
  std::string pictured;
  int layouts;
  int draws;
  int frames;
}

- (std::vector<UIView *>)flightViews {
  std::vector<UIView *> views{throttle_view, rudder_view};
  for(auto *const each : weapon_views) views.push_back(each);
  return views;
}

- (void)trial {
  /// Once a frame: how often the pad was laid out and drawn, and each control as a picture of itself, or hidden, if so asked
  if(++frames % 60 == 0) printf("pad: %d frames, %d layouts, %d draws\n", frames, layouts, draws), fflush(stdout);
  bool const flat{pad_trial() == "flat"};
  if(!flat && pad_trial() != "none") return;
  auto const views{[self flightViews]};
  bool const flying{!CGRectIsNull(throttle_place)};
  auto const now{std::format("{} {} {} {}", flying, readings.throttle, layouts, readings.missiles.value_or(0))};
  if(now == pictured) return;
  pictured = now;
  for(std::size_t index{0}; index < views.size(); ++index) {
    UIView *const view{views[index]};
    if(flat && flying) {
      view.hidden = NO;
      [view layoutIfNeeded];
      CGRect const whole{CGRectInset(view.bounds, -10, -10)};
      UIGraphicsImageRenderer *const renderer{[[UIGraphicsImageRenderer alloc] initWithBounds:whole]};
      UIImage *const image{[renderer imageWithActions:^(UIGraphicsImageRendererContext *context) {
        [view.layer renderInContext:context.CGContext];
      }]};
      if(!pictures[index]) {
        pictures[index] = [UIImageView new];
        [self addSubview:pictures[index]];
      }
      pictures[index].image = image;
      pictures[index].frame = CGRectInset(view.frame, -10, -10);
    }
    pictures[index].hidden = !flying;
    view.hidden = YES;
  }
}

- (instancetype)initWithFrame:(CGRect)frame {
  if((self = [super initWithFrame:frame])) {
    self.multipleTouchEnabled = YES;
    self.opaque = NO;
    self.backgroundColor = UIColor.clearColor;
    self.contentMode = UIViewContentModeRedraw;
    tray = CGRectNull;
    played = pad_context::menus;
    throttle_place = rudder_place = CGRectNull;
    throttle_view = [[CorncobThrottleView alloc] initWithFrame:CGRectZero];
    rudder_view = [[CorncobRudderView alloc] initWithFrame:CGRectZero];
    throttle_view.hidden = rudder_view.hidden = YES;
    [self addSubview:throttle_view];
    [self addSubview:rudder_view];
    for(std::size_t index{0}; index < weapons.size(); ++index) {
      weapon_views[index] = [[CorncobWeaponView alloc] initWithDrawing:weapons[index].drawing name:[NSString stringWithUTF8String:weapons[index].label]];
      weapon_views[index].hidden = YES;
      [self addSubview:weapon_views[index]];
    }
    if(pad_trial() == "raster") {
      for(UIView *const view : [self flightViews]) {
        view.layer.shouldRasterize = YES;
        view.layer.rasterizationScale = UIScreen.mainScreen.scale;
      }
    }
    if(UIDevice.currentDevice.userInterfaceIdiom == UIUserInterfaceIdiomPhone) {
      thud = [[UIImpactFeedbackGenerator alloc] initWithStyle:UIImpactFeedbackStyleLight];
      click = [UISelectionFeedbackGenerator new];
    }
  }
  return self;
}

- (void)show:(pad_scene const &)next {
  if(next == scene && !keys.empty()) return;
  // The pop-out is for the buttons it was opened among: leaving the aircraft or climbing into one closes it.
  if(next.context != pad_context::menus) {
    if(played != pad_context::menus && next.context != played) more = NO;
    played = next.context;
  }
  if(next.settings && !scene.settings) guard.shown(NSProcessInfo.processInfo.systemUptime);
  scene = next;
  [self layoutKeys];
}

- (void)showMore:(BOOL)open {
  more = open;
  [self layoutKeys];
}

- (void)showSlides:(corncob::ios::slides_shown)which {
  posed = which;
}

- (void)setRecording:(NSString *)label {
  if([label isEqualToString:_recording]) return;
  _recording = [label copy];
  [self layoutKeys];
}

- (void)setSending:(NSString *)label {
  if([label isEqualToString:_sending]) return;
  _sending = [label copy];
  [self layoutKeys];
}

- (void)announce:(NSString *)text for:(NSTimeInterval)seconds {
  if(!notice) {
    notice = [UILabel new];
    notice.font = [UIFont monospacedSystemFontOfSize:24.0 weight:UIFontWeightBold];
    notice.textAlignment = NSTextAlignmentCenter;
    notice.textColor = UIColor.blackColor;
    notice.backgroundColor = [UIColor colorWithRed:0.95 green:0.6 blue:0.1 alpha:0.95];
    notice.layer.cornerRadius = 12.0;
    notice.clipsToBounds = YES;
    notice.autoresizingMask = UIViewAutoresizingFlexibleLeftMargin | UIViewAutoresizingFlexibleRightMargin | UIViewAutoresizingFlexibleTopMargin
      | UIViewAutoresizingFlexibleBottomMargin;
    [self addSubview:notice];
  }
  [self bringSubviewToFront:notice];
  notice.text = text;
  CGSize const wanted{[notice sizeThatFits:CGSizeZero]};
  notice.bounds = CGRectMake(0, 0, wanted.width + 40.0, wanted.height + 28.0);
  notice.center = CGPointMake(CGRectGetMidX(self.bounds), CGRectGetMidY(self.bounds));
  notice.hidden = NO;
  [NSObject cancelPreviousPerformRequestsWithTarget:self selector:@selector(clearNotice) object:nil];
  [self performSelector:@selector(clearNotice) withObject:nil afterDelay:seconds];
}

- (void)clearNotice {
  notice.hidden = YES;
}

- (void)layoutSubviews {
  [super layoutSubviews];
  [self layoutKeys];
}

- (void)layoutKeys {
  /// Within the safe area, each button a comfortable thumb's width, smaller where a column would otherwise not fit
  ++layouts;
  keys.clear();
  tray = CGRectNull;
  CGRect const throttle_was{std::exchange(throttle_place, CGRectNull)};
  CGRect const rudder_was{std::exchange(rudder_place, CGRectNull)};
  CGRect const area{UIEdgeInsetsInsetRect(self.bounds, self.safeAreaInsets)};
  switch(scene.context) {
  case pad_context::menus:
    [self layoutMenus:area];
    break;
  case pad_context::flight:
    [self layoutFlight:area];
    break;
  case pad_context::walking:
    [self layoutWalking:area];
    break;
  }
  // A slider that has gone, or moved, lets go of its finger, and so of the brakes.
  if(!CGRectEqualToRect(throttle_was, throttle_place)) [self dropThrottle];
  if(!CGRectEqualToRect(rudder_was, rudder_place)) [self dropRudder];
  throttle_view.hidden = CGRectIsNull(throttle_place);
  rudder_view.hidden = CGRectIsNull(rudder_place);
  for(std::size_t index{0}; index < weapons.size(); ++index) {
    weapon_views[index].hidden = std::ranges::none_of(keys, [&](pad_key const &key){return key.label.empty() && key.id == pad_tap{pad_button::control, weapons[index].id};});
  }
  // A finger on a button that is gone acts no more, and one its button moved from under lets go of it until it slides
  // back, as if it had slid off. Touches are timed by the system's uptime.
  NSTimeInterval const now{NSProcessInfo.processInfo.systemUptime};
  std::erase_if(fingers, [&](auto const &held){
    bool const gone{std::ranges::none_of(keys, [&](pad_key const &key){return key.id == held.second.id;})};
    if(gone && self.pressed) self.pressed(held.second.id, held.second.held_until(now));
    return gone;
  });
  for(auto &[touch, held] : fingers) {
    auto const *const key{[self keyAt:[touch locationInView:self]]};
    bool const on{key && key->id == held.id};
    if(on && !held.on) held.on_since = now;
    if(!on && held.on) held.held += now - held.on_since;
    held.on = on;
  }
  [self showFlight];
  [self listElements];
  [self setNeedsDisplay];
}

- (void)layoutMenus:(CGRect)area {
  /// The arrows at the left thumb and the choices at the right, off the menu; where settings may be changed, their
  /// buttons in place of the arrows left and right
  auto const places{corncob::ios::lay_out_menus({CGRectGetMinX(area), CGRectGetMinY(area), area.size.width, area.size.height})};
  auto add{[&](pad_button const which, std::string const &label, corncob::ios::menu_place const &place){
    keys.push_back({{which}, label, rectangle(place), false, false});
  }};
  add(pad_button::up, "\u25B2", places.up);
  add(pad_button::down, "\u25BC", places.down);
  if(!scene.settings) {
    add(pad_button::left, "\u25C0", places.left);
    add(pad_button::right, "\u25B6", places.right);
  }
  add(pad_button::accept, "OK", places.accept);
  if(scene.back) add(pad_button::back, "BACK", places.back);
  if(scene.settings) {
    add(pad_button::sensitivity, scene.sensitivity, places.settings[0]);
    if(_recording.length > 0) add(pad_button::telemetry, _recording.UTF8String, places.settings[1]);
    if(_sending.length > 0) add(pad_button::sending, _sending.UTF8String, places.settings[2]);
  }
  if(scene.typing) add(pad_button::keyboard, "ABC", places.keyboard);
}

- (void)add:(item const &)each at:(CGRect)frame {
  bool const lit{each.id.button == pad_button::control ? scene.lit.test(static_cast<std::size_t>(each.id.control))
                 : each.id.button == pad_button::view ? scene.chasing : each.id.button == pad_button::more && !CGRectIsNull(tray)};
  bool const held{each.id.button == pad_button::control && corncob::ios::held_control(each.id.control)};
  keys.push_back({each.id, each.label, frame, held, lit});
}

// The pop-out's buttons in a place, on their tray.
- (void)layoutMore:(std::vector<item> const &)items in:(menu_place const &)place size:(CGFloat)size gap:(CGFloat)gap {
  auto const grid{corncob::ios::lay_out_grid(place, items.size(), size, gap)};
  tray = CGRectInset(rectangle(grid.whole()), -gap / 2, -gap / 2);
  for(std::size_t index{0}; index < items.size(); ++index) [self add:items[index] at:rectangle(grid.place(index))];
}

- (void)layoutFlight:(CGRect)area {
  /// The throttle and the rudder at the left thumb, the weapons at the right, and the rest along the top; while it is open,
  /// the pop-out between them
  std::optional<menu_place> gauges;
  if(!CGRectIsNull(scene.gauges)) gauges = menu_place{scene.gauges.origin.x, scene.gauges.origin.y, scene.gauges.size.width, scene.gauges.size.height};
  auto const places{corncob::ios::lay_out_flight({area.origin.x, area.origin.y, area.size.width, area.size.height}, gauges)};
  auto applies{[&](item const &each){return available(each, scene.available, scene.pages);}};
  auto items{flight_more()};
  std::erase_if(items, [&](item const &each){return !applies(each);});
  if(more && !items.empty()) [self layoutMore:items in:places.between size:places.cell gap:8.0];
  auto const row{flight_row()};
  for(std::size_t index{0}; index < row.size(); ++index) {
    if(!applies(row[index]) || (row[index].id.button == pad_button::more && items.empty())) continue;
    [self add:row[index] at:rectangle(places.row[index])];
    keys.back().quiet = true;
  }
  for(std::size_t index{0}; index < weapons.size(); ++index) {
    auto const &each{weapons[index]};
    if(!applies(control(each.id, ""))) continue;
    [self add:control(each.id, "") at:rectangle(places.*each.place)];
    weapon_views[index].frame = keys.back().frame;
  }
  if(applies(control(control_id::throttle_up, ""))) {
    throttle_place = rectangle(places.throttle);
    throttle.measure(places.travel);
    [throttle_view place:places];
  }
  if(applies(control(control_id::rudder_left, ""))) {
    rudder_place = rectangle(places.rudder);
    rudder.measure(places.rudder.width / 2);
    [rudder_view place:places.rudder];
  }
  if(!self.placed) return;
  auto say{[](menu_place const &each){return std::format("{:.1f} {:.1f} {:.1f} {:.1f}", each.left, each.top, each.width, each.height);}};
  self.placed(std::format("of {:.0f}x{:.0f} points, throttle {}, idle at {:.1f}, full {:.1f} above, rudder {}, guns {}", self.bounds.size.width, self.bounds.size.height,
                          say(places.throttle), places.idle, places.travel, say(places.rudder), say(places.guns)));
}

- (void)layoutWalking:(CGRect)area {
  /// Columns in from each edge, each stacking from the top down and from the bottom up, standing on the gauges where it
  /// is over them; a row across the middle of the top; and, while it is open, the pop-out between the outer columns in
  /// place of the inner ones
  layout const chosen{available(walking_layout(), scene.available, scene.pages)};
  bool const popped{more && !chosen.more.empty()};
  std::size_t const columns{popped ? std::size_t{1} : std::max(chosen.left.size(), chosen.right.size())};
  bool const gauges{!CGRectIsNull(scene.gauges)};
  auto column_x{[&](bool const from_right, std::size_t const index, CGFloat const size){
    CGFloat const gap{size * 0.2};
    CGFloat const inwards{gap + static_cast<CGFloat>(index) * (size + gap)};
    return from_right ? CGRectGetMaxX(area) - inwards - size : CGRectGetMinX(area) + inwards;
  }};
  // How far down a column at x may reach: to the gauges, where it is over them, or else the safe area's foot.
  auto floor_at{[&](CGFloat const x, CGFloat const size){
    bool const over{gauges && x < CGRectGetMaxX(scene.gauges) && x + size > CGRectGetMinX(scene.gauges)};
    return over ? std::max(CGRectGetMinY(scene.gauges), CGRectGetMinY(area)) : CGRectGetMaxY(area);
  }};
  // The size that lets every column fit, a little smaller each time one doesn't, as the gauges a column stands on depend
  // on where the size puts it.
  CGFloat size{std::clamp<CGFloat>(area.size.height / 6.0, 44.0, 76.0)};
  for(int attempt{0}; attempt < 4; ++attempt) {
    CGFloat fits{size};
    for(bool const from_right : {false, true}) {
      auto const &side{from_right ? chosen.right : chosen.left};
      for(std::size_t index{0}; index < std::min(columns, side.size()); ++index) {
        auto const &each{side[index]};
        std::size_t const count{each.top.size() + each.bottom.size()};
        if(count == 0) continue;
        double const units{heights(each.top) + heights(each.bottom) + 0.2 * static_cast<double>(count + 1)};
        CGFloat const room{floor_at(column_x(from_right, index, size), size) - CGRectGetMinY(area)};
        fits = std::min(fits, static_cast<CGFloat>(room / units));
      }
    }
    if(fits >= size - 0.5) break;
    size = std::max<CGFloat>(std::floor(fits), 30.0);
  }
  CGFloat const gap{size * 0.2};
  CGFloat const top{CGRectGetMinY(area) + gap};
  auto add{[&](item const &each, CGFloat const x, CGFloat const y, CGFloat const side){
    [self add:each at:CGRectMake(x, y, side, each.tall ? side * 1.4 : side)];
  }};
  // The pop-out: a grid as even as it can be, between the outer columns, below the top row and above the gauges.
  if(popped) {
    CGFloat const inner_left{column_x(false, 0, size) + size + gap};
    CGFloat const inner_right{column_x(true, 0, size) - gap};
    CGFloat const ceiling{top + size + gap};
    CGFloat const foot{(gauges ? std::max(CGRectGetMinY(scene.gauges), ceiling) : CGRectGetMaxY(area)) - gap};
    [self layoutMore:chosen.more in:{inner_left, ceiling, inner_right - inner_left, foot - ceiling} size:size gap:gap];
  }
  // The edges' columns, and how far in from each edge those with buttons at the top reach.
  CGFloat top_left{CGRectGetMinX(area)};
  CGFloat top_right{CGRectGetMaxX(area)};
  for(bool const from_right : {false, true}) {
    auto const &side{from_right ? chosen.right : chosen.left};
    for(std::size_t index{0}; index < std::min(columns, side.size()); ++index) {
      auto const &each{side[index]};
      CGFloat const x{column_x(from_right, index, size)};
      CGFloat y{top};
      for(auto const &one : each.top) {
        add(one, x, y, size);
        y += (one.tall ? size * 1.4 : size) + gap;
      }
      if(!each.top.empty()) {
        if(from_right) top_right = std::min(top_right, x - gap);
        else top_left = std::max(top_left, x + size + gap);
      }
      y = floor_at(x, size) - gap;
      for(auto const &one : each.bottom) {
        y -= one.tall ? size * 1.4 : size;
        add(one, x, y, size);
        y -= gap;
      }
    }
  }
  // The middle row, centred between the columns' top buttons, or on the screen where it doesn't fit between them.
  CGFloat const row{static_cast<CGFloat>(chosen.middle.size()) * (size + gap) - gap};
  CGFloat x{top_right - top_left >= row ? (top_left + top_right - row) / 2 : CGRectGetMidX(area) - row / 2};
  for(auto const &each : chosen.middle) {
    add(each, x, top, size);
    x += size + gap;
  }
}

- (pad_key const *)keyAt:(CGPoint)point {
  /// The button under the point, or else the nearest whose slack, a little room for a thumb that lands near, takes it in:
  /// the slack of neighbours overlaps between them
  pad_key const *nearest{nullptr};
  CGFloat nearest_distance{0};
  for(auto const &key : keys) {
    // A setting's button has none, so that a tap meant for a menu's item beside it can't change the setting.
    CGFloat const slack{changes_setting(key.id.button) ? 0.0 : 8.0};
    if(!CGRectContainsPoint(CGRectInset(key.frame, -slack, -slack), point)) continue;
    CGFloat const across{std::max({CGRectGetMinX(key.frame) - point.x, CGFloat{0}, point.x - CGRectGetMaxX(key.frame)})};
    CGFloat const down{std::max({CGRectGetMinY(key.frame) - point.y, CGFloat{0}, point.y - CGRectGetMaxY(key.frame)})};
    // A weapon is round, and the corners of its frame, over its neighbours', aren't its.
    bool const round{key.label.empty()};
    CGFloat const distance{round ? std::max(std::hypot(point.x - CGRectGetMidX(key.frame), point.y - CGRectGetMidY(key.frame)) - key.frame.size.width / 2, CGFloat{0}) : std::hypot(across, down)};
    if(round && distance > slack) continue;
    if(!nearest || distance < nearest_distance) {
      nearest = &key;
      nearest_distance = distance;
    }
  }
  return nearest;
}

// The slider under a point: on it, or, with no button there, near it. The throttle's reaches to the screen's edge, as a
// thumb there may be off its track.
- (bool)on:(CGRect)place at:(CGPoint)point toEdge:(bool)to_edge {
  if(CGRectIsNull(place)) return false;
  if(CGRectContainsPoint(place, point)) return true;
  CGRect reach{CGRectInset(place, -8, -8)};
  if(to_edge) reach = CGRectMake(0, reach.origin.y, CGRectGetMaxX(reach), reach.size.height);
  return CGRectContainsPoint(reach, point) && ![self keyAt:point];
}
- (bool)onThrottle:(CGPoint)point {
  return [self on:throttle_place at:point toEdge:true];
}
- (bool)onRudder:(CGPoint)point {
  return [self on:rudder_place at:point toEdge:false];
}

- (BOOL)pointInside:(CGPoint)point withEvent:(UIEvent *)event {
  // Touches off the buttons pass through to the game's view beneath.
  return [self keyAt:point] != nullptr || [self onThrottle:point] || [self onRudder:point];
}

- (void)record:(std::string const &)fields {
  if(self.slid) self.slid(fields);
}

- (void)dropThrottle {
  on_throttle = nil;
  felt_braking = false;
  auto const ended{throttle.cancel(NSProcessInfo.processInfo.systemUptime)};
  if(!ended) return;
  for(auto const &line : corncob::ios::describe(*ended)) [self record:line];
}

- (void)dropRudder {
  on_rudder = nil;
  if(auto const ended{rudder.release(NSProcessInfo.processInfo.systemUptime)}) [self record:corncob::ios::describe(*ended)];
}

- (void)letGo {
  [self dropThrottle];
  [self dropRudder];
  NSTimeInterval const now{NSProcessInfo.processInfo.systemUptime};
  for(auto const &entry : std::exchange(fingers, {})) {
    if(self.pressed) self.pressed(entry.second.id, entry.second.held_until(now));
  }
  [self showFlight];
  [self setNeedsDisplay];
}

// The throttle's setting once VoiceOver's steps are taken, each of the size a key's is.
- (unsigned int)stepped {
  return static_cast<unsigned int>(std::clamp(static_cast<int>(readings.throttle) + steps_asked * 20, static_cast<int>(idle_throttle), static_cast<int>(std::max(readings.most, idle_throttle))));
}

// The rudder's finger and the brakes' together, so that a finger at rest on the one takes nothing from the other.
- (double)steered {
  return std::clamp(rudder.value() + throttle.steering(), -1.0, 1.0);
}

- (corncob::ios::pad_slides)slides {
  if(CGRectIsNull(throttle_place)) steps_asked = 0;
  if(posed != corncob::ios::slides_shown::none && !throttle_view.hidden && !rudder_view.hidden && !throttle.touched()) {
    // As fingers that went down, moved and stay there; again after a new layout, which lets go, but the throttle opens once.
    NSTimeInterval const now{NSProcessInfo.processInfo.systemUptime};
    bool const brakes{posed == corncob::ios::slides_shown::brakes};
    throttle.touch(0, 0, now);
    if(brakes || readings.throttle <= idle_throttle) throttle.move(0, throttle_place.size.height * (brakes ? 1.0 : -0.4), now);
    if(!brakes && rudder.touch(0, now)) rudder.move(rudder_place.size.width);
  }
  auto const moved{throttle.frame(readings.throttle, readings.most, NSProcessInfo.processInfo.systemUptime)};
  if(moved.ended) {
    for(auto const &line : corncob::ios::describe(*moved.ended)) [self record:line];
  }
  corncob::ios::pad_slides asked{.throttle{moved.setting}, .brakes{throttle.braking()}, .rudder{[self steered]}};
  if(steps_asked != 0) {
    asked.throttle = [self stepped];
    steps_asked = 0;
    corncob::ios::throttle_drag const step{.from{readings.throttle}, .to{*asked.throttle}, .held{0}, .braked{0}, .steered{0}};
    for(auto const &line : corncob::ios::describe(step)) [self record:line];
  }
  asked_throttle = asked.throttle.has_value();
  // Felt as the brakes go on and off, unless the touch was lost.
  if(asked.brakes != felt_braking) [thud impactOccurred];
  felt_braking = asked.brakes;
  return asked;
}

- (void)read:(corncob::ios::flight_readings const &)now {
  // Felt at each ninth of the throttle that the engine takes: it refuses some.
  if(asked_throttle && !CGRectIsNull(throttle_place) && now.throttle / 20 != readings.throttle / 20) [click selectionChanged];
  readings = now;
  [self showFlight];
  [self trial];
}

- (void)showFlight {
  /// Each view moves or colours only what has changed
  if(!throttle_view.hidden) {
    [throttle_view showSetting:readings.throttle most:readings.most pulled:throttle.pulled() braking:throttle.braking() held:throttle.touched()];
  }
  if(!rudder_view.hidden) [rudder_view showValue:[self steered] held:rudder.touched() || throttle.braking()];
  for(std::size_t index{0}; index < weapons.size(); ++index) {
    if(weapon_views[index].hidden) continue;
    [weapon_views[index] showHeld:[self holding:{pad_button::control, weapons[index].id}]];
    [weapon_views[index] showReady:[self ready:weapons[index].id]];
  }
}

// How many of a weapon are ready, where they are counted.
- (std::optional<unsigned int>)ready:(control_id)id {
  switch(id) {
  case control_id::missile:
    return readings.missiles;
  case control_id::bomb:
    return readings.bombs;
  default:
    return readings.rounds;                                                    // The guns' and the cannon's, which heat together.
  }
}

- (void)listElements {
  /// For VoiceOver, whose double tap touches a button's middle, as a finger would
  NSMutableArray *const elements{[NSMutableArray new]};
  __weak CorncobTouchPad *const weak{self};
  auto add{[&](NSString *const label, CGRect const place, UIAccessibilityTraits const traits){
    CorncobPadElement *const element{[[CorncobPadElement alloc] initWithAccessibilityContainer:self]};
    element.accessibilityLabel = label;
    element.accessibilityTraits = traits;
    element.accessibilityFrameInContainerSpace = place;
    [elements addObject:element];
    return element;
  }};
  if(!CGRectIsNull(throttle_place)) {
    CorncobPadElement *const element{add(@"Throttle", throttle_place, UIAccessibilityTraitAdjustable)};
    element.accessibilityHint = @"To brake, double tap and hold, then pull down past idle";
    element.said = ^NSString *{
      CorncobTouchPad *const pad{weak};
      if(!pad) return nil;
      auto const open{[pad stepped] - idle_throttle};
      return [NSString stringWithFormat:@"%u percent", open * 100 / (full_throttle - idle_throttle)];
    };
    element.stepped = ^(int const steps) {
      if(CorncobTouchPad *const pad{weak}) pad->steps_asked += steps;
    };
  }
  if(!CGRectIsNull(rudder_place)) {
    CorncobPadElement *const element{add(@"Rudder", rudder_place, UIAccessibilityTraitAllowsDirectInteraction)};
    element.accessibilityHint = @"Slide left or right and hold";
  }
  for(auto const &key : keys) {
    CorncobPadElement *const element{add(spoken(key), key.frame, UIAccessibilityTraitButton | (key.lit ? UIAccessibilityTraitSelected : UIAccessibilityTraitNone))};
    if(!key.label.empty()) continue;
    control_id const id{key.id.control};
    element.said = ^NSString *{
      auto const ready{[weak ready:id]};
      return ready ? [NSString stringWithFormat:@"%u ready", *ready] : nil;
    };
  }
  self.accessibilityElements = elements;
}

- (void)touchesBegan:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
  // The sliders go by the time a touch is handled, as their frames do; its own is earlier, and could be before the last frame.
  NSTimeInterval const now{NSProcessInfo.processInfo.systemUptime};
  bool redrawn{false};
  for(UITouch *touch in touches) {
    CGPoint const at{[touch locationInView:self]};
    if([self onThrottle:at]) {
      if(throttle.touch(at.x, at.y, now)) on_throttle = touch;
      [click prepare];
    } else if([self onRudder:at]) {
      if(rudder.value() != 0) continue;                                        // A finger that has it over keeps it; one that hasn't gives way.
      [self dropRudder];
      if(rudder.touch(at.x, now)) on_rudder = touch;
    } else if(auto const *const key{[self keyAt:at]}) {
      fingers[touch] = {key->id, true, touch.timestamp, touch.timestamp};
      redrawn = redrawn || !key->label.empty();
      if(key->label.empty()) [thud impactOccurred];
    }
  }
  // The weapons and the sliders show their own fingers, with the next frame.
  if(redrawn) [self setNeedsDisplay];
}

- (void)touchesMoved:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
  // A finger that slides off its button lets go of it, and takes it again if it slides back. The pad is drawn again only
  // when a button is let go or taken, as a thumb resting on one moves a little all the time.
  bool changed{false};
  for(UITouch *touch in touches) {
    CGPoint const at{[touch locationInView:self]};
    if(touch == on_throttle) throttle.move(at.x, at.y, NSProcessInfo.processInfo.systemUptime);
    if(touch == on_rudder) rudder.move(at.x);
    auto const found{fingers.find(touch)};
    if(found == fingers.end()) continue;
    auto const *const key{[self keyAt:[touch locationInView:self]]};
    bool const on{key && key->id == found->second.id};
    changed = changed || on != found->second.on;
    if(on && !found->second.on) found->second.on_since = touch.timestamp;
    if(!on && found->second.on) found->second.held += touch.timestamp - found->second.on_since;
    found->second.on = on;
  }
  if(changed) [self setNeedsDisplay];
}

- (void)touchesEnded:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
  bool toggled{false};
  bool redrawn{false};
  for(UITouch *touch in touches) {
    if(touch == on_throttle) {
      CGPoint const at{[touch locationInView:self]};
      throttle.lift(at.x, at.y, NSProcessInfo.processInfo.systemUptime);
      on_throttle = nil;
    }
    if(touch == on_rudder) {
      rudder.move([touch locationInView:self].x);
      [self dropRudder];
    }
    auto const found{fingers.find(touch)};
    if(found == fingers.end()) continue;
    // A tap acts where the finger lifts on the button it went down on, if it was meant where it changes a setting; MORE
    // opens and closes the pop-out here.
    auto const *const key{[self keyAt:[touch locationInView:self]]};
    if(key && key->id == found->second.id && !key->held) {
      if(key->id.button == pad_button::more) toggled = !toggled;
      else if(!changes_setting(key->id.button) || guard.meant(found->second.began, touch.timestamp)) taps.push_back(found->second.id);
    }
    if(self.pressed) self.pressed(found->second.id, found->second.held_until(touch.timestamp));
    fingers.erase(found);
    redrawn = true;
  }
  if(toggled) [self showMore:!more];
  if(redrawn) [self setNeedsDisplay];
}

- (void)touchesCancelled:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
  for(UITouch *touch in touches) {
    if(touch == on_throttle) [self dropThrottle];
    if(touch == on_rudder) [self dropRudder];
    auto const found{fingers.find(touch)};
    if(found == fingers.end()) continue;
    if(self.pressed) self.pressed(found->second.id, found->second.held_until(touch.timestamp));
    fingers.erase(found);
  }
  [self setNeedsDisplay];
}

- (BOOL)holding:(pad_tap)which {
  return std::ranges::any_of(fingers, [&](auto const &held){return held.second.on && held.second.id == which;});
}

- (control_set)heldControls {
  // Each finger's button is laid out: layoutKeys lets go of those that aren't.
  control_set held;
  for(auto const &entry : fingers) {
    finger const &each{entry.second};
    if(each.on && each.id.button == pad_button::control && corncob::ios::held_control(each.id.control)) held.set(static_cast<std::size_t>(each.id.control));
  }
  return held;
}

- (std::optional<control_id>)controlUnder:(std::string const &)label {
  auto const labelled{std::ranges::find(keys, label, &pad_key::label)};
  if(labelled == keys.end()) return std::nullopt;
  auto const *const under{[self keyAt:CGPointMake(CGRectGetMidX(labelled->frame), CGRectGetMidY(labelled->frame))]};
  return under && under->id.button == pad_button::control ? std::optional{under->id.control} : std::nullopt;
}

- (std::vector<pad_tap>)takeTaps {
  return std::exchange(taps, {});
}

- (void)drawRect:(CGRect)rect {
  ++draws;
  if(!CGRectIsNull(tray)) {
    [[UIColor colorWithWhite:0.0 alpha:0.45] setFill];
    [[UIBezierPath bezierPathWithRoundedRect:tray cornerRadius:12.0] fill];
  }
  for(auto const &key : keys) {
    if(key.label.empty()) continue;                                            // A weapon's, whose view draws it.
    BOOL const down{[self holding:key.id]};
    UIBezierPath *const shape{[UIBezierPath bezierPathWithRoundedRect:key.frame cornerRadius:std::min(key.frame.size.width, key.frame.size.height) * (key.quiet ? 0.5 : 0.25)]};
    // Held, light; on, such as the flaps down, amber; otherwise dark.
    UIColor *const fill{down ? [UIColor colorWithWhite:0.85 alpha:0.55] : key.lit ? [UIColor colorWithRed:0.95 green:0.6 blue:0.1 alpha:0.6] : [UIColor colorWithWhite:0.15 alpha:0.35]};
    [fill setFill];
    [shape fill];
    [[UIColor colorWithWhite:1.0 alpha:key.lit ? 0.95 : 0.6] setStroke];
    shape.lineWidth = key.lit ? 2.5 : 1.5;
    [shape stroke];
    NSString *const label{[NSString stringWithUTF8String:key.label.c_str()]};
    CGFloat const side{std::min(key.frame.size.width, key.frame.size.height)};
    UIFont *font{[UIFont monospacedSystemFontOfSize:std::max<CGFloat>(10.0, side * (key.quiet ? 0.3 : 0.24)) weight:UIFontWeightBold]};
    // A long label shrinks to fit its button.
    CGFloat const room{key.frame.size.width - 6.0};
    CGFloat const wide{[label sizeWithAttributes:@{NSFontAttributeName: font}].width};
    if(wide > room) font = [font fontWithSize:std::max<CGFloat>(8.0, font.pointSize * room / wide)];
    NSDictionary *const style{@{
      NSFontAttributeName: font,
      NSForegroundColorAttributeName: [UIColor colorWithWhite:1.0 alpha:0.9],
    }};
    CGSize const measured{[label sizeWithAttributes:style]};
    [label drawAtPoint:CGPointMake(CGRectGetMidX(key.frame) - measured.width / 2, CGRectGetMidY(key.frame) - measured.height / 2) withAttributes:style];
  }
}

@end
