#include "touch_pad.h"
#include <algorithm>
#include <map>
#include <utility>

using corncob::ios::pad_button;
using corncob::ios::pad_key;

namespace {

// A finger that went down on a button, and whether it is still on it.
struct finger {
  pad_button button;
  bool on;
};

} // namespace

@implementation CorncobTouchPad {
  std::vector<pad_key> keys;
  std::map<UITouch *, finger> fingers;                                         // Each finger that went down on a button.
  std::vector<pad_button> taps;
  BOOL flying;
  BOOL typing;
  NSString *sensitivity;
}

- (instancetype)initWithFrame:(CGRect)frame {
  if((self = [super initWithFrame:frame])) {
    self.multipleTouchEnabled = YES;
    self.opaque = NO;
    self.backgroundColor = UIColor.clearColor;
    self.contentMode = UIViewContentModeRedraw;
    sensitivity = @"";
  }
  return self;
}

- (void)showFlight:(BOOL)nowFlying typing:(BOOL)nowTyping sensitivity:(NSString *)label {
  if(nowFlying == flying && nowTyping == typing && [label isEqualToString:sensitivity] && !keys.empty()) return;
  flying = nowFlying;
  typing = nowTyping;
  sensitivity = [label copy];
  [self layoutKeys];
}

- (void)layoutSubviews {
  [super layoutSubviews];
  [self layoutKeys];
}

- (void)layoutKeys {
  /// Within the safe area: flight's throttle at the left thumb and weapons at the right, the menus' arrows at the left
  /// and choices at the right, each button a comfortable thumb's width
  keys.clear();
  CGRect const area{UIEdgeInsetsInsetRect(self.bounds, self.safeAreaInsets)};
  CGFloat const size{std::clamp<CGFloat>(area.size.height / 6.0, 44.0, 76.0)};
  CGFloat const gap{size * 0.2};
  CGFloat const left{CGRectGetMinX(area) + gap};
  CGFloat const right{CGRectGetMaxX(area) - gap - size};
  CGFloat const bottom{CGRectGetMaxY(area) - gap - size};
  CGFloat const top{CGRectGetMinY(area) + gap};
  auto add{[&](pad_button const button, char const *const label, CGFloat const x, CGFloat const y, bool const held, CGFloat const wide = 1.0){
    keys.push_back({button, label, CGRectMake(x, y, size * wide, size), held});
  }};
  if(flying) {
    add(pad_button::throttle_up, "THR +", left, bottom - 2 * (size + gap), true);
    add(pad_button::throttle_down, "THR -", left, bottom - (size + gap), true);
    add(pad_button::brakes, "BRK", left, bottom, true);
    add(pad_button::gun, "FIRE", right - size * 0.4, bottom - size * 0.4, true, 1.4);
    keys.back().frame.size.height = size * 1.4;
    add(pad_button::missile, "MSL", right - size * 0.4 - size - gap, bottom, true);
    add(pad_button::menu, "MENU", right, top, false);
    add(pad_button::view, "VIEW", right - size - gap, top, false);
    add(pad_button::recentre, "LEVEL", left, top, false);
  } else {
    add(pad_button::up, "\u25B2", left + size + gap, bottom - (size + gap), false);
    add(pad_button::left, "\u25C0", left, bottom, false);
    add(pad_button::down, "\u25BC", left + size + gap, bottom, false);
    add(pad_button::right, "\u25B6", left + 2 * (size + gap), bottom, false);
    add(pad_button::accept, "OK", right, bottom, false);
    add(pad_button::back, "BACK", right, bottom - (size + gap), false);
    add(pad_button::sensitivity, sensitivity.UTF8String, right - size * 0.6, top, false, 1.6);
    if(typing) add(pad_button::keyboard, "ABC", right - size * 0.6, top + size + gap, false, 1.6);
  }
  // A finger on a button that is gone acts no more.
  std::erase_if(fingers, [&](auto const &held){
    return std::ranges::none_of(keys, [&](pad_key const &key){return key.button == held.second.button;});
  });
  [self setNeedsDisplay];
}

- (pad_key const *)keyAt:(CGPoint)point {
  /// The button under the point, or else the nearest whose slack, a little room for a thumb that lands near, takes it in:
  /// the slack of neighbours overlaps between them
  pad_key const *nearest{nullptr};
  CGFloat nearest_distance{0};
  for(auto const &key : keys) {
    if(!CGRectContainsPoint(CGRectInset(key.frame, -8, -8), point)) continue;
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
    if(auto const *const key{[self keyAt:[touch locationInView:self]]}) fingers[touch] = {key->button, true};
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
    bool const on{key && key->button == found->second.button};
    changed = changed || on != found->second.on;
    found->second.on = on;
  }
  if(changed) [self setNeedsDisplay];
}

- (void)touchesEnded:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
  for(UITouch *touch in touches) {
    auto const found{fingers.find(touch)};
    if(found == fingers.end()) continue;
    // A tap acts where the finger lifts on the button it went down on.
    auto const *const key{[self keyAt:[touch locationInView:self]]};
    auto const pressed{std::ranges::find(keys, found->second.button, &pad_key::button)};
    if(key && key->button == found->second.button && pressed != keys.end() && !pressed->held) taps.push_back(found->second.button);
    fingers.erase(found);
  }
  [self setNeedsDisplay];
}

- (void)touchesCancelled:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
  for(UITouch *touch in touches) fingers.erase(touch);
  [self setNeedsDisplay];
}

- (BOOL)holding:(pad_button)button {
  return std::ranges::any_of(fingers, [&](auto const &held){return held.second.on && held.second.button == button;});
}

- (std::vector<pad_button>)takeTaps {
  return std::exchange(taps, {});
}

- (void)drawRect:(CGRect)rect {
  for(auto const &key : keys) {
    BOOL const down{[self holding:key.button]};
    UIBezierPath *const shape{[UIBezierPath bezierPathWithRoundedRect:key.frame cornerRadius:key.frame.size.height * 0.25]};
    [[UIColor colorWithWhite:down ? 0.85 : 0.15 alpha:down ? 0.55 : 0.35] setFill];
    [shape fill];
    [[UIColor colorWithWhite:1.0 alpha:0.6] setStroke];
    shape.lineWidth = 1.5;
    [shape stroke];
    NSString *const label{[NSString stringWithUTF8String:key.label.c_str()]};
    NSDictionary *const style{@{
      NSFontAttributeName: [UIFont monospacedSystemFontOfSize:std::max<CGFloat>(12.0, key.frame.size.height * 0.24) weight:UIFontWeightBold],
      NSForegroundColorAttributeName: [UIColor colorWithWhite:1.0 alpha:0.9],
    }};
    CGSize const measured{[label sizeWithAttributes:style]};
    [label drawAtPoint:CGPointMake(CGRectGetMidX(key.frame) - measured.width / 2, CGRectGetMidY(key.frame) - measured.height / 2) withAttributes:style];
  }
}

@end
