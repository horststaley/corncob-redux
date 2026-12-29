#include "flight_views.h"
#import <QuartzCore/QuartzCore.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <utility>

using corncob::ios::full_throttle;
using corncob::ios::idle_throttle;
using corncob::ios::weapon_drawing;

std::string_view pad_trial() {
  static std::string_view const chosen{[]{
    char const *const named{getenv("PAD_TRIAL")};
    return std::string_view{named ? named : "old"};
  }()};
  return chosen;
}

namespace {

// A label's own rounded background, without clipping the label.
void back(UILabel *const label, UIColor *const colour) {
  if(pad_trial() == "old") {
    label.backgroundColor = colour;
    label.clipsToBounds = YES;
  } else {
    label.layer.backgroundColor = colour.CGColor;
  }
}

CGRect rectangle(corncob::ios::menu_place const &place) {
  return CGRectMake(place.left, place.top, place.width, place.height);
}

UIColor *amber(CGFloat const alpha) {
  return [UIColor colorWithRed:0.95 green:0.6 blue:0.1 alpha:alpha];
}

// A control's track or button: dark enough for its white to be read over sand and snow.
UIColor *shade() {
  return [UIColor colorWithWhite:0.1 alpha:0.6];
}

void edge(CALayer *const layer) {
  layer.borderWidth = 1.5;
  layer.borderColor = [UIColor colorWithWhite:1.0 alpha:0.75].CGColor;
}

UILabel *words(NSString *const text, CGFloat const size, UIColor *const colour) {
  UILabel *const label{[UILabel new]};
  label.text = text;
  label.font = [UIFont systemFontOfSize:size weight:UIFontWeightBold];
  label.textColor = colour;
  label.textAlignment = NSTextAlignmentCenter;
  label.adjustsFontSizeToFitWidth = YES;
  label.minimumScaleFactor = 0.6;
  return label;
}

// A knob put somewhere: at once under a finger, or as the engine moves it, and springing back once let go of.
void move_knob(UIView *const knob, CGPoint const to, bool const springs) {
  if(!springs || UIAccessibilityIsReduceMotionEnabled()) {
    [knob.layer removeAllAnimations];                                          // It may still be springing back.
    knob.center = to;
    return;
  }
  [UIView animateWithDuration:0.3 delay:0 usingSpringWithDamping:0.65 initialSpringVelocity:0 options:UIViewAnimationOptionBeginFromCurrentState animations:^{knob.center = to;}
                   completion:nil];
}

} // anonymous namespace

@implementation CorncobThrottleView {
  corncob::ios::flight_layout places;
  UIView *fill;
  UIView *lost;                                                                // Over what damage has taken from the engine.
  UIView *mark;
  UIView *knob;
  UILabel *reading;
  UILabel *full;
  UILabel *brake;
  unsigned int shown_setting;
  unsigned int shown_most;                                                     // Full until told.
  double shown_pull;
  bool shown_braking;
  bool shown_held;
}

- (instancetype)initWithFrame:(CGRect)frame {
  if((self = [super initWithFrame:frame])) {
    self.userInteractionEnabled = NO;
    shown_most = full_throttle;
    self.backgroundColor = shade();
    edge(self.layer);
    fill = [UIView new];
    fill.backgroundColor = [UIColor colorWithRed:0.45 green:0.75 blue:1.0 alpha:0.6];
    lost = [UIView new];
    lost.backgroundColor = [UIColor colorWithRed:0.8 green:0.1 blue:0.1 alpha:0.45];
    mark = [UIView new];
    mark.backgroundColor = [UIColor colorWithWhite:1.0 alpha:0.8];
    knob = [UIView new];
    knob.backgroundColor = [UIColor colorWithWhite:1.0 alpha:0.92];
    full = words(@"FULL", 11, UIColor.whiteColor);
    brake = words(@"BRAKE", 12, amber(1.0));
    // Its part of the track is darker still, as amber is hard to read on grey.
    back(brake, [UIColor colorWithWhite:0.0 alpha:0.6]);
    brake.layer.maskedCorners = kCALayerMinXMaxYCorner | kCALayerMaxXMaxYCorner;
    reading = words(@"", 15, [UIColor colorWithRed:0.05 green:0.1 blue:0.25 alpha:1.0]);
    [knob addSubview:reading];
    for(UIView *part in @[fill, lost, mark, full, brake, knob]) [self addSubview:part];
  }
  return self;
}

// How far down the track the knob's middle is at a setting.
- (CGFloat)heightOf:(unsigned int)setting {
  double const open{std::clamp((static_cast<double>(setting) - idle_throttle) / (full_throttle - idle_throttle), 0.0, 1.0)};
  return places.idle - places.throttle.top - open * places.travel;
}

- (void)place:(corncob::ios::flight_layout const &)layout {
  places = layout;
  self.frame = rectangle(layout.throttle);
  CGFloat const width{layout.throttle.width};
  CGFloat const height{layout.throttle.height};
  CGFloat const corner{std::min(width, height) * 0.3};
  self.layer.cornerRadius = corner;
  knob.bounds = CGRectMake(0, 0, width - 6, layout.knob);
  knob.layer.cornerRadius = layout.knob * 0.4;
  reading.frame = CGRectInset(knob.bounds, 3, 0);
  full.frame = CGRectMake(3, 3, width - 6, layout.knob);
  CGFloat const idle{[self heightOf:idle_throttle] + layout.knob / 2 + 2};
  mark.frame = CGRectMake(6, idle, width - 12, 2);
  brake.frame = CGRectMake(3, idle + 2, width - 6, std::max<CGFloat>(height - idle - 5, 0));
  brake.layer.cornerRadius = std::max<CGFloat>(corner - 3, 0);
  [self arrange:false];
}

- (void)arrange:(bool)springs {
  CGFloat const width{self.bounds.size.width};
  CGFloat const at{[self heightOf:shown_setting]};
  CGFloat const idle{[self heightOf:idle_throttle]};
  // Down to the mark, behind the knob; at idle there is none for a pulled knob to uncover.
  fill.frame = CGRectMake(5, at, width - 10, at < idle ? idle + places.knob / 2 - at : 0);
  CGFloat const top{places.knob / 2 + 3};
  lost.frame = CGRectMake(5, top, width - 10, std::max<CGFloat>([self heightOf:shown_most] - top, 0));
  // Pulled, it is below idle even if a key has opened the throttle since.
  move_knob(knob, CGPointMake(width / 2, shown_pull > 0 ? idle + shown_pull : at), springs);
}

- (void)showSetting:(unsigned int)setting most:(unsigned int)most pulled:(double)pulled braking:(bool)braking held:(bool)held {
  if(setting == shown_setting && most == shown_most && pulled == shown_pull && braking == shown_braking && held == shown_held) return;
  bool const springs{shown_pull > 0 && !held};
  if(setting != shown_setting || braking != shown_braking || !reading.text.length) {
    auto const percent{static_cast<int>(std::lround((static_cast<double>(std::max(setting, idle_throttle)) - idle_throttle) * 100 / (full_throttle - idle_throttle)))};
    reading.text = braking ? @"BRAKE" : percent == 0 ? @"IDLE" : [NSString stringWithFormat:@"%d%%", percent];
  }
  if(braking != shown_braking || held != shown_held) {
    knob.backgroundColor = braking ? amber(1.0) : [UIColor colorWithWhite:1.0 alpha:held ? 1.0 : 0.88];
  }
  shown_setting = setting;
  shown_most = most;
  shown_pull = pulled;
  shown_braking = braking;
  shown_held = held;
  [self arrange:springs];
}

@end

@implementation CorncobRudderView {
  UIView *knob;
  UIImageView *left;
  UIImageView *right;
  UILabel *name;
  double shown_value;
  bool shown_held;
}

- (instancetype)initWithFrame:(CGRect)frame {
  if((self = [super initWithFrame:frame])) {
    self.userInteractionEnabled = NO;
    self.backgroundColor = shade();
    edge(self.layer);
    UIImageSymbolConfiguration *const bold{[UIImageSymbolConfiguration configurationWithPointSize:18 weight:UIImageSymbolWeightBold]};
    left = [[UIImageView alloc] initWithImage:[UIImage systemImageNamed:@"chevron.left" withConfiguration:bold]];
    right = [[UIImageView alloc] initWithImage:[UIImage systemImageNamed:@"chevron.right" withConfiguration:bold]];
    for(UIImageView *arrow in @[left, right]) {
      arrow.tintColor = UIColor.whiteColor;
      arrow.contentMode = UIViewContentModeCenter;
      [self addSubview:arrow];
    }
    knob = [UIView new];
    knob.backgroundColor = [UIColor colorWithWhite:1.0 alpha:0.88];
    name = words(@"RUDDER", 11, [UIColor colorWithRed:0.05 green:0.1 blue:0.25 alpha:1.0]);
    [knob addSubview:name];
    [self addSubview:knob];
  }
  return self;
}

- (void)place:(corncob::ios::menu_place const &)place {
  self.frame = rectangle(place);
  self.layer.cornerRadius = place.height / 2;
  CGFloat const side{place.height};
  left.frame = CGRectMake(0, 0, side * 0.8, side);
  right.frame = CGRectMake(place.width - side * 0.8, 0, side * 0.8, side);
  knob.bounds = CGRectMake(0, 0, side * 1.25, side - 8);
  knob.layer.cornerRadius = (side - 8) / 2;
  name.frame = CGRectInset(knob.bounds, 5, 0);
  [self arrange:false];
}

- (void)arrange:(bool)springs {
  CGFloat const reach{std::max<CGFloat>((self.bounds.size.width - knob.bounds.size.width) / 2 - 4, 0)};
  move_knob(knob, CGPointMake(CGRectGetMidX(self.bounds) + shown_value * reach, CGRectGetMidY(self.bounds)), springs);
}

- (void)showValue:(double)value held:(bool)held {
  if(value == shown_value && held == shown_held) return;
  bool const springs{value == 0 && !held};
  if(held != shown_held) knob.backgroundColor = [UIColor colorWithWhite:1.0 alpha:held ? 1.0 : 0.88];
  shown_value = value;
  shown_held = held;
  [self arrange:springs];
}

@end

@implementation CorncobWeaponView {
  weapon_drawing drawing;
  CALayer *ring;                                                               // Its edge, not the view's own, which would be drawn over the count.
  CAShapeLayer *picture;
  UILabel *name;
  UILabel *count;
  bool shown_held;
  std::optional<unsigned int> shown_ready;
}

- (instancetype)initWithDrawing:(weapon_drawing)which name:(NSString *)called {
  if((self = [super initWithFrame:CGRectZero])) {
    drawing = which;
    self.userInteractionEnabled = NO;
    ring = [CALayer layer];
    edge(ring);
    [self.layer addSublayer:ring];
    picture = [CAShapeLayer layer];
    bool const lines{drawing == weapon_drawing::guns};
    picture.fillColor = lines ? nil : UIColor.whiteColor.CGColor;
    picture.strokeColor = lines ? UIColor.whiteColor.CGColor : nil;
    [self.layer addSublayer:picture];
    name = words(called, 11, UIColor.whiteColor);
    [self addSubview:name];
    count = words(@"", 12, UIColor.blackColor);
    back(count, amber(1.0));
    count.layer.borderWidth = 1.5;
    count.layer.borderColor = UIColor.blackColor.CGColor;
    count.hidden = YES;
    [self addSubview:count];
    [self colour];
  }
  return self;
}

- (void)layoutSubviews {
  [super layoutSubviews];
  CGFloat const side{self.bounds.size.width};
  self.layer.cornerRadius = side / 2;
  [CATransaction begin];
  CATransaction.disableActions = YES;
  ring.frame = self.bounds;
  ring.cornerRadius = side / 2;
  if(drawing == weapon_drawing::guns) ring.borderWidth = 2.5;
  picture.frame = self.bounds;
  picture.lineWidth = side * 0.03;
  picture.path = [self outline:side].CGPath;
  [CATransaction commit];
  name.font = [UIFont systemFontOfSize:std::max<CGFloat>(9.0, side * (drawing == weapon_drawing::guns ? 0.13 : 0.15)) weight:UIFontWeightBold];
  name.frame = CGRectMake(side * 0.14, side * 0.66, side * 0.72, side * 0.2);
  CGFloat const badge{std::max<CGFloat>(22.0, side * (drawing == weapon_drawing::guns ? 0.24 : 0.3))};
  // At the left, clear of the next weapon: at the top, but for the guns, whose top left is the cannon's.
  count.frame = CGRectMake(-badge * 0.15, drawing == weapon_drawing::guns ? side - badge * 0.85 : -badge * 0.15, badge, badge);
  count.layer.cornerRadius = badge / 2;
}

- (void)colour {
  bool const guns{drawing == weapon_drawing::guns};
  self.backgroundColor = shown_held ? [UIColor colorWithWhite:0.9 alpha:0.6] : guns ? [UIColor colorWithRed:0.8 green:0.1 blue:0.15 alpha:0.6] : shade();
}

- (void)showHeld:(bool)held {
  if(held == shown_held) return;
  shown_held = held;
  [self colour];
}

- (void)showReady:(std::optional<unsigned int>)ready {
  if(ready == shown_ready) return;
  shown_ready = ready;
  count.hidden = !ready;
  if(ready) count.text = [NSString stringWithFormat:@"%u", *ready];
  self.alpha = ready && *ready == 0 ? 0.4 : 1.0;
}

// The weapon's outline, in the upper two thirds of a button so big.
- (UIBezierPath *)outline:(CGFloat)side {
  CGPoint const middle{CGPointMake(side / 2, side * 0.4)};
  auto at{[&](CGFloat const x, CGFloat const y){return CGPointMake(middle.x + x * side, middle.y + y * side);}};
  UIBezierPath *const shape{[UIBezierPath bezierPath]};
  switch(drawing) {
  case weapon_drawing::guns:
    // A sight: a ring, and a line across it at each quarter.
    [shape addArcWithCenter:middle radius:side * 0.15 startAngle:0 endAngle:2 * M_PI clockwise:YES];
    for(auto const &[x, y] : {std::pair{1.0, 0.0}, {-1.0, 0.0}, {0.0, 1.0}, {0.0, -1.0}}) {
      [shape moveToPoint:at(x * 0.09, y * 0.09)];
      [shape addLineToPoint:at(x * 0.23, y * 0.23)];
    }
    return shape;
  case weapon_drawing::missile:
    // Pointing up to the right, with fins at its tail.
    [shape moveToPoint:at(0.2, -0.2)];
    for(auto const &[x, y] : {std::pair{0.17, -0.1}, {-0.07, 0.14}, {-0.07, 0.22}, {-0.13, 0.17}, {-0.2, 0.2}, {-0.17, 0.13}, {-0.22, 0.07}, {-0.14, 0.07}, {0.1, -0.17}}) {
      [shape addLineToPoint:at(x, y)];
    }
    break;
  case weapon_drawing::cannon:
    // A shell on end.
    [shape moveToPoint:at(-0.09, 0.2)];
    [shape addLineToPoint:at(-0.09, -0.04)];
    [shape addQuadCurveToPoint:at(0, -0.24) controlPoint:at(-0.08, -0.17)];
    [shape addQuadCurveToPoint:at(0.09, -0.04) controlPoint:at(0.08, -0.17)];
    [shape addLineToPoint:at(0.09, 0.2)];
    break;
  case weapon_drawing::bomb:
    // Nose down, its fins above.
    [shape moveToPoint:at(-0.13, -0.24)];
    [shape addLineToPoint:at(0.13, -0.24)];
    [shape addLineToPoint:at(0.04, -0.1)];
    [shape addCurveToPoint:at(0, 0.22) controlPoint1:at(0.14, 0.0) controlPoint2:at(0.12, 0.17)];
    [shape addCurveToPoint:at(-0.04, -0.1) controlPoint1:at(-0.12, 0.17) controlPoint2:at(-0.14, 0.0)];
    break;
  }
  [shape closePath];
  return shape;
}

@end
