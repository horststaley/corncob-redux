#include "touch_pad.h"
#include "menu_settings.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <utility>

using corncob::game::control_id;
using corncob::ios::control_set;
using corncob::ios::pad_button;
using corncob::ios::pad_context;
using corncob::ios::pad_key;
using corncob::ios::pad_scene;
using corncob::ios::pad_tap;

namespace corncob::ios {

bool pad_scene::operator==(pad_scene const &other) const {
  return context == other.context && typing == other.typing && settings == other.settings && sensitivity == other.sensitivity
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

// The buttons for flight or walking: columns from the left and right edges inwards, a row across the middle of the top,
// and the pop-out's.
struct layout {
  std::vector<column> left;
  std::vector<column> right;
  std::vector<item> middle;
  std::vector<item> more;
};

layout flight_layout() {
  /// The throttle and brakes at the left thumb, the weapons at the right, flaps, autopilot, the rudder, bombs and the view
  /// within reach above them, and the rest in the pop-out, with the pages F2, F3 and F4 show: the mission, the score and
  /// help
  using enum control_id;
  return {
    .left{
      {.top{button(pad_button::recentre, "LEVEL")}, .bottom{control(brakes, "BRK"), control(throttle_down, "THR -"), control(throttle_up, "THR +")}},
      {.top{control(flaps, "FLAPS"), control(autopilot, "AUTO"), control(rudder_left, "\u25C0RUD")}},
    },
    .right{
      {.top{button(pad_button::menu, "MENU")}, .bottom{control(gun, "FIRE", true), control(missile, "MSL"), control(cannon, "CAN")}},
      {.top{button(pad_button::view, "VIEW"), control(bomb, "BOMB"), control(rudder_right, "RUD\u25B6")}},
    },
    .middle{control(fast_forward, "FAST"), button(pad_button::more, "MORE")},
    .more{control(rocket, "ROCKET"), control(eject, "EJECT"), control(parachute, "CHUTE"), control(look, "LOOK"), control(rear, "REAR"),
          control(cockpit, "PANEL"), control(map, "MAP"), control(messages, "RADIO"), control(ground, "GROUND"), control(remote, "REMOTE"),
          control(sound, "SOUND"), button(pad_button::mission, "MISSION"), button(pad_button::score, "SCORE"), button(pad_button::help, "HELP")},
  };
}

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

// The layout with the controls that don't apply now left out, VIEW with both views', the pages with pages unset, and MORE
// too if the pop-out would be empty.
layout available(layout chosen, control_set const &applies, bool const pages) {
  bool const views{applies.test(static_cast<std::size_t>(control_id::first_person)) || applies.test(static_cast<std::size_t>(control_id::third_person))};
  auto keep{[&](std::vector<item> &items){
    std::erase_if(items, [&](item const &each){
      switch(each.id.button) {
      case pad_button::control:
        return !applies.test(static_cast<std::size_t>(each.id.control));
      case pad_button::view:
        return !views;
      case pad_button::mission:
      case pad_button::score:
      case pad_button::help:
        return !pages;
      default:
        return false;
      }
    });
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
  for(layout const &chosen : {flight_layout(), walking_layout()}) {
    for(auto const *const side : {&chosen.left, &chosen.right}) {
      for(column const &each : *side) {
        for(item const &one : each.top) note(found.every, one.id);
        for(item const &one : each.bottom) note(found.every, one.id);
      }
    }
    for(item const &one : chosen.middle) note(found.every, one.id);
    for(item const &one : chosen.more) {
      note(found.every, one.id);
      note(found.popped, one.id);
    }
  }
  using enum pad_button;
  for(pad_button const which : {up, down, left, right, accept, back, keyboard, sensitivity, telemetry}) note(found.every, {which});
  if(sends) note(found.every, {sending});
  return found;
}

} // namespace corncob::ios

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
}

- (instancetype)initWithFrame:(CGRect)frame {
  if((self = [super initWithFrame:frame])) {
    self.multipleTouchEnabled = YES;
    self.opaque = NO;
    self.backgroundColor = UIColor.clearColor;
    self.contentMode = UIViewContentModeRedraw;
    tray = CGRectNull;
    played = pad_context::menus;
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
  keys.clear();
  tray = CGRectNull;
  CGRect const area{UIEdgeInsetsInsetRect(self.bounds, self.safeAreaInsets)};
  if(scene.context == pad_context::menus) {
    [self layoutMenus:area];
  } else {
    [self layoutPlay:area];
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
  [self setNeedsDisplay];
}

- (void)layoutMenus:(CGRect)area {
  /// The arrows at the left thumb and the choices at the right; where settings may be changed, their buttons at the top
  /// left, far from MENU, whose place in play is the top right
  CGFloat const size{std::clamp<CGFloat>(area.size.height / 6.0, 44.0, 76.0)};
  CGFloat const gap{size * 0.2};
  CGFloat const left{CGRectGetMinX(area) + gap};
  CGFloat const right{CGRectGetMaxX(area) - gap - size};
  CGFloat const bottom{CGRectGetMaxY(area) - gap - size};
  CGFloat const top{CGRectGetMinY(area) + gap};
  auto add{[&](pad_button const which, std::string const &label, CGFloat const x, CGFloat const y, CGFloat const wide = 1.0){
    keys.push_back({{which}, label, CGRectMake(x, y, size * wide, size), false, false});
  }};
  add(pad_button::up, "\u25B2", left + size + gap, bottom - (size + gap));
  add(pad_button::left, "\u25C0", left, bottom);
  add(pad_button::down, "\u25BC", left + size + gap, bottom);
  add(pad_button::right, "\u25B6", left + 2 * (size + gap), bottom);
  add(pad_button::accept, "OK", right, bottom);
  add(pad_button::back, "BACK", right, bottom - (size + gap));
  if(scene.settings) {
    auto const places{corncob::ios::settings_places(CGRectGetMinX(area), CGRectGetMinY(area), size)};
    auto set{[&](std::size_t const index, pad_button const which, std::string const &label){
      auto const &place{places[index]};
      keys.push_back({{which}, label, CGRectMake(place.left, place.top, place.width, place.height), false, false});
    }};
    set(0, pad_button::sensitivity, scene.sensitivity);
    if(_recording.length > 0) set(1, pad_button::telemetry, _recording.UTF8String);
    if(_sending.length > 0) set(2, pad_button::sending, _sending.UTF8String);
  }
  if(scene.typing) add(pad_button::keyboard, "ABC", right - size * 0.6, top + size + gap, 1.6);
}

- (void)layoutPlay:(CGRect)area {
  /// Columns in from each edge, each stacking from the top down and from the bottom up, standing on the gauges where it
  /// is over them; a row across the middle of the top; and, while it is open, the pop-out between the outer columns in
  /// place of the inner ones
  layout const chosen{available(scene.context == pad_context::walking ? walking_layout() : flight_layout(), scene.available, scene.pages)};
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
    bool const lit{each.id.button == pad_button::control ? scene.lit.test(static_cast<std::size_t>(each.id.control))
                   : each.id.button == pad_button::view ? scene.chasing : each.id.button == pad_button::more && popped};
    bool const held{each.id.button == pad_button::control && corncob::ios::held_control(each.id.control)};
    keys.push_back({each.id, each.label, CGRectMake(x, y, side, each.tall ? side * 1.4 : side), held, lit});
  }};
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
  if(!popped) return;
  // The pop-out: a grid as even as it can be, between the outer columns, below the top row and above the gauges.
  CGFloat const inner_left{column_x(false, 0, size) + size + gap};
  CGFloat const inner_right{column_x(true, 0, size) - gap};
  CGFloat const ceiling{top + size + gap};
  CGFloat const foot{(gauges ? std::max(CGRectGetMinY(scene.gauges), ceiling) : CGRectGetMaxY(area)) - gap};
  CGFloat const width{std::max<CGFloat>(inner_right - inner_left, size)};
  CGFloat const height{std::max<CGFloat>(foot - ceiling, size)};
  std::size_t const count{chosen.more.size()};
  std::size_t const most_across{std::max<std::size_t>(1, static_cast<std::size_t>((width + gap) / (size + gap)))};
  std::size_t const rows{(count + most_across - 1) / most_across};
  std::size_t const across{(count + rows - 1) / rows};
  CGFloat const cell{std::min(size, (height + gap) / static_cast<CGFloat>(rows) - gap)};
  CGFloat const grid_width{static_cast<CGFloat>(across) * (cell + gap) - gap};
  CGFloat const grid_height{static_cast<CGFloat>(rows) * (cell + gap) - gap};
  CGFloat const grid_left{inner_left + (width - grid_width) / 2};
  CGFloat const grid_top{ceiling + (height - grid_height) / 2};
  tray = CGRectInset(CGRectMake(grid_left, grid_top, grid_width, grid_height), -gap / 2, -gap / 2);
  for(std::size_t index{0}; index < count; ++index) {
    add(chosen.more[index], grid_left + static_cast<CGFloat>(index % across) * (cell + gap), grid_top + static_cast<CGFloat>(index / across) * (cell + gap), cell);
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
    CGFloat const distance{across * across + down * down};
    if(!nearest || distance < nearest_distance) {
      nearest = &key;
      nearest_distance = distance;
    }
  }
  return nearest;
}

- (BOOL)pointInside:(CGPoint)point withEvent:(UIEvent *)event {
  // Touches off the buttons pass through to the game's view beneath.
  return [self keyAt:point] != nullptr;
}

- (void)touchesBegan:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
  for(UITouch *touch in touches) {
    if(auto const *const key{[self keyAt:[touch locationInView:self]]}) fingers[touch] = {key->id, true, touch.timestamp, touch.timestamp};
  }
  [self setNeedsDisplay];
}

- (void)touchesMoved:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
  // A finger that slides off its button lets go of it, and takes it again if it slides back. The pad is drawn again only
  // when a button is let go or taken, as a thumb resting on one moves a little all the time.
  bool changed{false};
  for(UITouch *touch in touches) {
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
  for(UITouch *touch in touches) {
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
  }
  if(toggled) [self showMore:!more];
  [self setNeedsDisplay];
}

- (void)touchesCancelled:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
  for(UITouch *touch in touches) {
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
  if(!CGRectIsNull(tray)) {
    [[UIColor colorWithWhite:0.0 alpha:0.45] setFill];
    [[UIBezierPath bezierPathWithRoundedRect:tray cornerRadius:12.0] fill];
  }
  for(auto const &key : keys) {
    BOOL const down{[self holding:key.id]};
    UIBezierPath *const shape{[UIBezierPath bezierPathWithRoundedRect:key.frame cornerRadius:std::min(key.frame.size.width, key.frame.size.height) * 0.25]};
    // Held, light; on, such as the flaps down, amber; otherwise dark.
    UIColor *const fill{down ? [UIColor colorWithWhite:0.85 alpha:0.55] : key.lit ? [UIColor colorWithRed:0.95 green:0.6 blue:0.1 alpha:0.6] : [UIColor colorWithWhite:0.15 alpha:0.35]};
    [fill setFill];
    [shape fill];
    [[UIColor colorWithWhite:1.0 alpha:key.lit ? 0.95 : 0.6] setStroke];
    shape.lineWidth = key.lit ? 2.5 : 1.5;
    [shape stroke];
    NSString *const label{[NSString stringWithUTF8String:key.label.c_str()]};
    CGFloat const side{std::min(key.frame.size.width, key.frame.size.height)};
    UIFont *font{[UIFont monospacedSystemFontOfSize:std::max<CGFloat>(10.0, side * 0.24) weight:UIFontWeightBold]};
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
