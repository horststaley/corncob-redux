#include "touch_pad.h"
#include "flight_views.h"
#include <algorithm>
#include <array>
#include <utility>

using corncob::game::control_id;
using corncob::ios::full_throttle;
using corncob::ios::idle_throttle;
using corncob::ios::menu_place;
using corncob::ios::pad_button;
using corncob::ios::pad_key;
using corncob::ios::pad_weapons;
using corncob::ios::weapon_drawing;

namespace {

// Each weapon's drawing, in pad_weapons' order.
std::array<weapon_drawing, pad_weapons.size()> constexpr drawings{weapon_drawing::guns, weapon_drawing::missile, weapon_drawing::cannon, weapon_drawing::bomb};

CGRect rectangle(menu_place const &place) {
  return CGRectMake(place.left, place.top, place.width, place.height);
}

// The pad's clock, which touches are timed by.
NSTimeInterval uptime() {
  return NSProcessInfo.processInfo.systemUptime;
}

// A touch's number, for as long as UIKit keeps it.
corncob::ios::pad::finger_id number(UITouch *const touch) {
  return reinterpret_cast<corncob::ios::pad::finger_id>((__bridge void *)touch);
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

} // anonymous namespace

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
  corncob::ios::pad model;
  unsigned int layouts_seen;
  UILabel *notice;                                                             // What announce: says, over everything.
  CorncobThrottleView *throttle_view;
  CorncobRudderView *rudder_view;
  std::array<CorncobWeaponView *, pad_weapons.size()> weapon_views;
  // Taps felt on an iPhone, nil on an iPad, which has none.
  UIImpactFeedbackGenerator *thud;
  UISelectionFeedbackGenerator *click;
  bool asked_throttle;                                                         // By a finger or VoiceOver, this frame.
  bool felt_braking;
}

- (instancetype)initWithFrame:(CGRect)frame {
  if((self = [super initWithFrame:frame])) {
    self.multipleTouchEnabled = YES;
    self.opaque = NO;
    self.backgroundColor = UIColor.clearColor;
    self.contentMode = UIViewContentModeRedraw;
    throttle_view = [[CorncobThrottleView alloc] initWithFrame:CGRectZero];
    rudder_view = [[CorncobRudderView alloc] initWithFrame:CGRectZero];
    throttle_view.hidden = rudder_view.hidden = YES;
    [self addSubview:throttle_view];
    [self addSubview:rudder_view];
    for(std::size_t index{0}; index < pad_weapons.size(); ++index) {
      weapon_views[index] = [[CorncobWeaponView alloc] initWithDrawing:drawings[index] name:[NSString stringWithUTF8String:pad_weapons[index].label]];
      weapon_views[index].hidden = YES;
      [self addSubview:weapon_views[index]];
    }
    if(UIDevice.currentDevice.userInterfaceIdiom == UIUserInterfaceIdiomPhone) {
      thud = [[UIImpactFeedbackGenerator alloc] initWithStyle:UIImpactFeedbackStyleLight];
      click = [UISelectionFeedbackGenerator new];
    }
  }
  return self;
}

- (corncob::ios::pad &)model {
  return model;
}

- (void)show:(corncob::ios::pad_scene const &)scene {
  model.show(scene, uptime());
  [self refresh];
}

- (void)showMore:(BOOL)open {
  model.show_more(open, uptime());
  [self refresh];
}

- (void)labelRecording:(NSString *)label {
  model.label_recording(label.UTF8String, uptime());
  [self refresh];
}

- (void)labelSending:(NSString *)label {
  model.label_sending(label.UTF8String, uptime());
  [self refresh];
}

- (void)announce:(NSString *)text for:(NSTimeInterval)seconds {
  if(!notice) {
    notice = [UILabel new];
    notice.font = [UIFont monospacedSystemFontOfSize:24.0 weight:UIFontWeightBold];
    notice.textAlignment = NSTextAlignmentCenter;
    notice.textColor = UIColor.blackColor;
    set_ground(notice, [UIColor colorWithRed:0.95 green:0.6 blue:0.1 alpha:0.95]);
    notice.layer.cornerRadius = 12.0;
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
  CGRect const area{UIEdgeInsetsInsetRect(self.bounds, self.safeAreaInsets)};
  model.resize(self.bounds.size.width, self.bounds.size.height, {area.origin.x, area.origin.y, area.size.width, area.size.height}, uptime());
  [self refresh];
}

// Brings what is drawn up to the pad: after a new layout, the views of the flight controls and VoiceOver's elements too.
- (void)refresh {
  if(std::exchange(layouts_seen, model.layouts()) != model.layouts()) {
    if(!model.throttle_held()) felt_braking = false;                           // A new layout may have let go of the brakes.
    throttle_view.hidden = !model.throttle_shown();
    rudder_view.hidden = !model.rudder_shown();
    if(model.throttle_shown()) [throttle_view place:*model.flying()];
    if(model.rudder_shown()) [rudder_view place:model.flying()->rudder];
    for(std::size_t index{0}; index < pad_weapons.size(); ++index) {
      auto const laid{std::ranges::find_if(model.keys(), [&](pad_key const &key){
        return key.label.empty() && key.id == corncob::ios::pad_tap{pad_button::control, pad_weapons[index].id};
      })};
      weapon_views[index].hidden = laid == model.keys().end();
      if(laid != model.keys().end()) weapon_views[index].frame = rectangle(laid->frame);
    }
    [self showFlight];
    [self listElements];
  }
  if(model.take_dirty()) [self setNeedsDisplay];
}

- (BOOL)pointInside:(CGPoint)point withEvent:(UIEvent *)event {
  // Touches off the buttons pass through to the game's view beneath.
  return model.takes(point.x, point.y);
}

- (void)letGo {
  model.let_go(uptime());
  felt_braking = false;
  [self showFlight];
  [self refresh];
}

- (corncob::ios::pad_slides)slides {
  auto const asked{model.slides(uptime())};
  asked_throttle = asked.throttle.has_value();
  // Felt as the brakes go on and off, unless the touch was lost.
  if(asked.brakes != felt_braking) [thud impactOccurred];
  felt_braking = asked.brakes;
  return asked;
}

- (void)read:(corncob::ios::flight_readings const &)now {
  // Felt at each ninth of the throttle that the engine takes: it refuses some.
  if(asked_throttle && model.throttle_shown() && now.throttle / 20 != model.engine().throttle / 20) [click selectionChanged];
  model.read(now);
  [self showFlight];
}

- (void)showFlight {
  /// Each view moves or colours only what has changed
  auto const &engine{model.engine()};
  if(!throttle_view.hidden) {
    [throttle_view showSetting:engine.throttle most:engine.most pulled:model.pulled() braking:model.braking() held:model.throttle_held()];
  }
  if(!rudder_view.hidden) [rudder_view showValue:model.steered() held:model.rudder_held()];
  for(std::size_t index{0}; index < pad_weapons.size(); ++index) {
    if(weapon_views[index].hidden) continue;
    [weapon_views[index] showHeld:model.holding({pad_button::control, pad_weapons[index].id})];
    [weapon_views[index] showReady:model.ready(pad_weapons[index].id)];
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
  if(model.throttle_shown()) {
    CorncobPadElement *const element{add(@"Throttle", rectangle(model.flying()->throttle), UIAccessibilityTraitAdjustable)};
    element.accessibilityHint = @"To brake, double tap and hold, then pull down past idle";
    element.said = ^NSString *{
      CorncobTouchPad *const pad{weak};
      if(!pad) return nil;
      auto const open{pad->model.stepped() - idle_throttle};
      return [NSString stringWithFormat:@"%u percent", open * 100 / (full_throttle - idle_throttle)];
    };
    element.stepped = ^(int const steps) {
      if(CorncobTouchPad *const pad{weak}) pad->model.step_throttle(steps);
    };
  }
  if(model.rudder_shown()) {
    CorncobPadElement *const element{add(@"Rudder", rectangle(model.flying()->rudder), UIAccessibilityTraitAllowsDirectInteraction)};
    element.accessibilityHint = @"Slide left or right and hold";
  }
  for(auto const &key : model.keys()) {
    CorncobPadElement *const element{add(spoken(key), rectangle(key.frame), UIAccessibilityTraitButton | (key.lit ? UIAccessibilityTraitSelected : UIAccessibilityTraitNone))};
    if(!key.label.empty()) continue;
    control_id const id{key.id.control};
    element.said = ^NSString *{
      CorncobTouchPad *const pad{weak};
      if(!pad) return nil;
      auto const ready{pad->model.ready(id)};
      return ready ? [NSString stringWithFormat:@"%u ready", *ready] : nil;
    };
  }
  self.accessibilityElements = elements;
}

- (void)touchesBegan:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
  // The sliders go by the time a touch is handled, as their frames do; its own is earlier, and could be before the last frame.
  NSTimeInterval const now{uptime()};
  for(UITouch *touch in touches) {
    CGPoint const at{[touch locationInView:self]};
    switch(model.touch(number(touch), at.x, at.y, touch.timestamp, now)) {
    case corncob::ios::pad::touched::weapon:
      [thud impactOccurred];
      break;
    case corncob::ios::pad::touched::slider:
      [click prepare];
      break;
    default:
      break;
    }
  }
  [self refresh];
}

- (void)touchesMoved:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
  for(UITouch *touch in touches) {
    CGPoint const at{[touch locationInView:self]};
    model.move(number(touch), at.x, at.y, touch.timestamp, uptime());
  }
  [self refresh];
}

- (void)touchesEnded:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
  for(UITouch *touch in touches) {
    CGPoint const at{[touch locationInView:self]};
    model.lift(number(touch), at.x, at.y, touch.timestamp, uptime());
  }
  [self refresh];
}

- (void)touchesCancelled:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
  for(UITouch *touch in touches) model.cancel(number(touch), touch.timestamp, uptime());
  if(!model.throttle_held()) felt_braking = false;
  [self refresh];
}

- (void)drawRect:(CGRect)rect {
  if(model.tray()) {
    [[UIColor colorWithWhite:0.0 alpha:0.45] setFill];
    [[UIBezierPath bezierPathWithRoundedRect:rectangle(*model.tray()) cornerRadius:12.0] fill];
  }
  for(auto const &key : model.keys()) {
    if(key.label.empty()) continue;                                            // A weapon's, whose view draws it.
    CGRect const frame{rectangle(key.frame)};
    BOOL const down{model.holding(key.id)};
    UIBezierPath *const shape{[UIBezierPath bezierPathWithRoundedRect:frame cornerRadius:std::min(frame.size.width, frame.size.height) * (key.quiet ? 0.5 : 0.25)]};
    // Held, light; on, such as the flaps down, amber; otherwise dark.
    UIColor *const fill{down ? [UIColor colorWithWhite:0.85 alpha:0.55] : key.lit ? [UIColor colorWithRed:0.95 green:0.6 blue:0.1 alpha:0.6] : [UIColor colorWithWhite:0.15 alpha:0.35]};
    [fill setFill];
    [shape fill];
    [[UIColor colorWithWhite:1.0 alpha:key.lit ? 0.95 : 0.6] setStroke];
    shape.lineWidth = key.lit ? 2.5 : 1.5;
    [shape stroke];
    NSString *const label{[NSString stringWithUTF8String:key.label.c_str()]};
    CGFloat const side{std::min(frame.size.width, frame.size.height)};
    UIFont *font{[UIFont monospacedSystemFontOfSize:std::max<CGFloat>(10.0, side * (key.quiet ? 0.3 : 0.24)) weight:UIFontWeightBold]};
    // A long label shrinks to fit its button.
    CGFloat const room{frame.size.width - 6.0};
    CGFloat const wide{[label sizeWithAttributes:@{NSFontAttributeName: font}].width};
    if(wide > room) font = [font fontWithSize:std::max<CGFloat>(8.0, font.pointSize * room / wide)];
    NSDictionary *const style{@{
      NSFontAttributeName: font,
      NSForegroundColorAttributeName: [UIColor colorWithWhite:1.0 alpha:0.9],
    }};
    CGSize const measured{[label sizeWithAttributes:style]};
    [label drawAtPoint:CGPointMake(CGRectGetMidX(frame) - measured.width / 2, CGRectGetMidY(frame) - measured.height / 2) withAttributes:style];
  }
}

@end
