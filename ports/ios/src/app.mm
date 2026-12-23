// Corncob Redux on iPhone and iPad: a UIKit app around the game, which runs a frame at each refresh of the display, flown
// by tilting the device, by the buttons over the screen, a hardware keyboard or a game controller.
#import <CoreMotion/CoreMotion.h>
#import <GameController/GameController.h>
#import <ImageIO/ImageIO.h>
#import <Metal/Metal.h>
#import <QuartzCore/QuartzCore.h>
#import <UIKit/UIKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>
#include "game/preferences.h"
#include "hid_keys.h"
#include "metal_presenter.h"
#include "screen_turn.h"
#include "tilt.h"
#include "touch_game.h"
#include "touch_pad.h"

#if !__has_feature(objc_arc)
#error "the iOS app is compiled with automatic reference counting"
#endif

namespace {

namespace keys = corncob::platform::key;
using corncob::ios::pad_button;
using corncob::ios::pad_context;
using corncob::platform::key_action;

// The sensitivities the tilt button steps through; 0 turns tilt off.
std::array<double, 6> constexpr sensitivities{0.0, 0.5, 0.75, 1.0, 1.5, 2.0};
NSString *const sensitivity_setting{@"tiltSensitivity"};

// Gravity in the device's axes, and when Core Motion measured it, in seconds of its own clock.
struct motion_sample {
  tilt_vec3 gravity;
  double at;
};

int modifiers_of(UIKeyModifierFlags const flags) {
  return ((flags & UIKeyModifierShift) != 0 ? corncob::platform::shift_modifier : 0) | ((flags & UIKeyModifierControl) != 0 ? corncob::platform::control_modifier : 0)
    | ((flags & UIKeyModifierAlternate) != 0 ? corncob::platform::alt_modifier : 0) | ((flags & UIKeyModifierCommand) != 0 ? corncob::platform::super_modifier : 0);
}

// Writes the frame as a PNG, for --capture.
bool write_png(corncob::render::framebuffer const &frame, NSURL *const url) {
  if(frame.pixels.empty()) return false;
  CGColorSpaceRef const space{CGColorSpaceCreateWithName(kCGColorSpaceSRGB)};
  CGDataProviderRef const data{CGDataProviderCreateWithData(nullptr, frame.pixels.data(), frame.pixels.size() * sizeof(frame.pixels[0]), nullptr)};
  CGImageRef const image{CGImageCreate(frame.width, frame.height, 8, 32, frame.width * 4, space, static_cast<CGBitmapInfo>(kCGImageAlphaNoneSkipLast) | kCGBitmapByteOrderDefault, data, nullptr, false,
                                       kCGRenderingIntentDefault)};
  CGImageDestinationRef const destination{CGImageDestinationCreateWithURL((__bridge CFURLRef)url, (__bridge CFStringRef)UTTypePNG.identifier, 1, nullptr)};
  bool written{false};
  if(destination && image) {
    CGImageDestinationAddImage(destination, image, nullptr);
    written = CGImageDestinationFinalize(destination);
  }
  if(destination) CFRelease(destination);
  if(image) CGImageRelease(image);
  CGDataProviderRelease(data);
  CGColorSpaceRelease(space);
  return written;
}

} // anonymous namespace

// The view the game is drawn in: its layer is a Metal layer.
@interface CorncobMetalView : UIView
@end
@implementation CorncobMetalView
+ (Class)layerClass {
  return CAMetalLayer.class;
}
@end

@class CorncobGameController;

// Takes typing from the on-screen keyboard while it is up, for the pages that ask for a pilot's name and the like.
@interface CorncobTyping : UIView <UIKeyInput>
@property(nonatomic, weak) CorncobGameController *game;
@end

@interface CorncobGameController : UIViewController
- (void)typeText:(NSString *)text;
- (void)typeBackspace;
- (void)leave;
@end

@implementation CorncobTyping
- (BOOL)canBecomeFirstResponder {
  return YES;
}
- (BOOL)hasText {
  return YES;
}
- (void)insertText:(NSString *)text {
  [self.game typeText:text];
}
- (void)deleteBackward {
  [self.game typeBackspace];
}
- (UITextAutocorrectionType)autocorrectionType {
  return UITextAutocorrectionTypeNo;
}
// Keys as typed: the game makes names capitals itself, and other pages, such as the briefing, tell j from J.
- (UITextAutocapitalizationType)autocapitalizationType {
  return UITextAutocapitalizationTypeNone;
}
@end

@implementation CorncobGameController {
  std::unique_ptr<corncob::ios::touch_game> game;
  std::unique_ptr<corncob::ios::metal_presenter> presenter;
  corncob::ios::launch_options options;
  id<MTLDevice> device;
  id<MTLCommandQueue> queue;
  CADisplayLink *link;
  CorncobTouchPad *pad;
  CorncobTyping *typing;
  // The hardware keys whose presses the on-screen keyboard took, whose releases it takes too.
  std::set<int> left_to_typing;
  UILabel *problem;
  CMMotionManager *motion;
  tilt_vec3 reference;
  tilt_orientation reference_orientation;                                     // The way up the screen was when the reference was taken.
  bool referenced;
  tilt_steady steady;                                                          // The tilt's steadying since the last recentre,
  double steadied_at;                                                          // and when Core Motion measured the sample it last took.
  int quarters;                                                                // The screen's quarter turns from the device's axes.
  bool turn_owed;                                                              // The last recentre couldn't tell them.
  bool owed;                                                                   // A recentre is due: the screen changed size, as when a
                                                                               // foldable folds, or the last had no gravity to go by.
  CGSize laid_out;                                                             // The screen's size as last laid out.
  CGSize mounted;                                                              // And its native pixels then.
  bool was_flying;
  bool naming;                                                                 // Whether the last frame asked for a name.
  // The controller's buttons as last seen, to act on each press once.
  bool pad_menu;
  bool pad_view;
  bool pad_up;
  bool pad_down;
  bool pad_left;
  bool pad_right;
  bool pad_accept;
  bool pad_back;
  // A and B, pressed in the menus and still held: not the guns or a missile until let go.
  bool accept_held_over;
  bool back_held_over;
  bool captured;
  bool presented;                                                              // Whether a frame has been presented, which the log says
                                                                               // once, for simulator-run.sh's screenshots.
  double started;
  NSURL *documents;
  NSString *reported;                                                          // The screen as last printed.
}

- (void)loadView {
  self.view = [[CorncobMetalView alloc] initWithFrame:UIScreen.mainScreen.bounds];
  self.view.multipleTouchEnabled = YES;
  self.view.backgroundColor = UIColor.blackColor;
}

- (void)viewDidLoad {
  [super viewDidLoad];
  documents = [NSFileManager.defaultManager URLsForDirectory:NSDocumentDirectory inDomains:NSUserDomainMask].firstObject;
  std::vector<std::string> arguments;
  for(NSString *argument in NSProcessInfo.processInfo.arguments) arguments.emplace_back(argument.UTF8String);
  if(!arguments.empty()) arguments.erase(arguments.begin());
  try {
    options = corncob::ios::parse_launch_options(arguments);
    device = MTLCreateSystemDefaultDevice();
    if(!device) throw std::runtime_error{"this device has no Metal GPU"};
    queue = [device newCommandQueue];
    if(!queue) throw std::runtime_error{"the Metal GPU gave no command queue"};
    auto *const layer{static_cast<CAMetalLayer *>(self.view.layer)};
    presenter = std::make_unique<corncob::ios::metal_presenter>(device, queue, layer);
    game = std::make_unique<corncob::ios::touch_game>(options, std::filesystem::path{documents.path.UTF8String}, (__bridge void *)device, (__bridge void *)queue);
  } catch(std::exception const &error) {
    [self showProblem:error.what() heading:@"Corncob Redux cannot start"];
    return;
  }
  pad = [[CorncobTouchPad alloc] initWithFrame:self.view.bounds];
  pad.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
  pad.hidden = options.no_controls;
  if(options.show_more) [pad showMore:YES];
  [self.view addSubview:pad];
  typing = [[CorncobTyping alloc] initWithFrame:CGRectZero];
  typing.game = self;
  [self.view addSubview:typing];
  motion = [CMMotionManager new];
  if(motion.deviceMotionAvailable) {
    motion.deviceMotionUpdateInterval = 1.0 / 60.0;
    [motion startDeviceMotionUpdates];
  }
  started = CACurrentMediaTime();
  link = [CADisplayLink displayLinkWithTarget:self selector:@selector(tick:)];
  link.preferredFrameRateRange = CAFrameRateRangeMake(60, 60, 60);
  [link addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
}

- (void)showProblem:(char const *)what heading:(NSString *)heading {
  std::cerr << "ERROR: " << what << std::endl;
  problem = [[UILabel alloc] initWithFrame:CGRectInset(self.view.bounds, 40, 40)];
  problem.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
  problem.numberOfLines = 0;
  problem.textColor = UIColor.whiteColor;
  problem.textAlignment = NSTextAlignmentCenter;
  problem.text = [NSString stringWithFormat:@"%@:\n%s", heading, what];
  [self.view addSubview:problem];
}

- (BOOL)prefersStatusBarHidden {
  return YES;
}
- (BOOL)prefersHomeIndicatorAutoHidden {
  return YES;
}
- (UIRectEdge)preferredScreenEdgesDeferringSystemGestures {
  return UIRectEdgeAll;
}
- (UIInterfaceOrientationMask)supportedInterfaceOrientations {
  return UIInterfaceOrientationMaskLandscape;
}
- (BOOL)canBecomeFirstResponder {
  return YES;
}
- (void)viewDidAppear:(BOOL)animated {
  [super viewDidAppear:animated];
  [self becomeFirstResponder];
}

// What the buttons show for the frame: those for the menus, for flight or for walking, lit as the game is, and where
// the gauges are on the screen, in the pad's points.
- (corncob::ios::pad_scene)padScene:(corncob::ios::shown_frame const &)shown {
  corncob::ios::pad_scene scene{
    .context{!shown.flying ? pad_context::menus : shown.walking ? pad_context::walking : pad_context::flight},
    .typing{shown.menu_text},
    .sensitivity{[self sensitivityLabel].UTF8String},
    .available{shown.available},
    .lit{shown.lit},
    .chasing{shown.chasing},
    .pages{shown.pages},
  };
  if(shown.gauges) {
    CGRect const placed{corncob::ios::frame_placement([self safeArea], shown.size)};
    if(!CGRectIsNull(placed)) {
      // From the frame's pixels to the drawable's, as the frame is placed, then to the view's points and the pad's.
      double const across{placed.size.width / shown.size.width};
      double const down{placed.size.height / shown.size.height};
      CGFloat const scale{[self scale]};
      CGRect const gauges{CGRectMake((placed.origin.x + shown.gauges->left * across) / scale, (placed.origin.y + shown.gauges->top * down) / scale,
                                     shown.gauges->width * across / scale, shown.gauges->height * down / scale)};
      scene.gauges = [pad convertRect:gauges fromView:self.view];
    }
  }
  return scene;
}

- (CGFloat)scale {
  return self.view.window.screen.nativeScale > 0 ? self.view.window.screen.nativeScale : UIScreen.mainScreen.nativeScale;
}

- (void)viewDidLayoutSubviews {
  [super viewDidLayoutSubviews];
  // A new size or screen, as when a foldable folds or unfolds, may be a screen mounted otherwise: the tilt recentres on
  // it.
  CGSize const native{(self.view.window.screen ?: UIScreen.mainScreen).nativeBounds.size};
  if(!CGSizeEqualToSize(laid_out, CGSizeZero) && (!CGSizeEqualToSize(laid_out, self.view.bounds.size) || !CGSizeEqualToSize(mounted, native))) owed = true;
  laid_out = self.view.bounds.size;
  mounted = native;
  CGFloat const scale{[self scale]};
  auto *const layer{static_cast<CAMetalLayer *>(self.view.layer)};
  layer.contentsScale = scale;
  layer.drawableSize = CGSizeMake(self.view.bounds.size.width * scale, self.view.bounds.size.height * scale);
  if(game) {
    // The 3D view fills the safe area, in pixels, at most 1920 across: beyond that the CPU renderer slows more than
    // the screen sharpens.
    CGRect const area{[self safeArea]};
    double const shrink{std::min(1.0, 1920.0 / std::max<double>(area.size.width, 1.0))};
    game->set_view_size({static_cast<unsigned int>(area.size.width * shrink), static_cast<unsigned int>(area.size.height * shrink)});
  }
  [self reportScreen];
}

// The screen as the app is given it, printed each time it changes, as a foldable's does when it folds or unfolds.
- (void)reportScreen {
  UIEdgeInsets const insets{self.view.safeAreaInsets};
  UITraitCollection *const traits{self.traitCollection};
  auto size_class{[](UIUserInterfaceSizeClass const size){
    return size == UIUserInterfaceSizeClassCompact ? "compact" : size == UIUserInterfaceSizeClassRegular ? "regular" : "unspecified";
  }};
  UIInterfaceOrientation const turned{self.view.window.windowScene.interfaceOrientation};
  char const *const orientation{turned == UIInterfaceOrientationLandscapeLeft ? "landscape left" : turned == UIInterfaceOrientationLandscapeRight ? "landscape right"
    : turned == UIInterfaceOrientationPortrait ? "portrait" : turned == UIInterfaceOrientationPortraitUpsideDown ? "portrait upside down" : "unknown"};
  UIScreen *const shown_on{self.view.window.screen ?: UIScreen.mainScreen};
  CGRect const screen{shown_on.bounds};
  CGRect const native{shown_on.nativeBounds};
  NSString *const report{[NSString stringWithFormat:@"screen: %.0fx%.0f points at %.2gx, safe area insets top %.0f left %.0f bottom %.0f right %.0f, %s, size classes %s wide and %s high, "
                                                    @"the screen %.0fx%.0f, %.0fx%.0f pixels as mounted, %s, the device %s",
                                                    self.view.bounds.size.width, self.view.bounds.size.height, [self scale], insets.top, insets.left, insets.bottom, insets.right,
                                                    orientation, size_class(traits.horizontalSizeClass), size_class(traits.verticalSizeClass), screen.size.width,
                                                    screen.size.height, native.size.width, native.size.height, [self turnableScreen] ? "may be turned from the body" : "mounted as the body",
                                                    UIDevice.currentDevice.model.UTF8String]};
  if([report isEqualToString:reported]) return;
  reported = report;
  std::cout << report.UTF8String << std::endl;
}

// The screen clear of its notch and rounded corners, in the drawable's pixels.
- (CGRect)safeArea {
  CGFloat const scale{[self scale]};
  CGRect const area{UIEdgeInsetsInsetRect(self.view.bounds, self.view.safeAreaInsets)};
  return CGRectMake(area.origin.x * scale, area.origin.y * scale, area.size.width * scale, area.size.height * scale);
}

- (tilt_orientation)orientation {
  return self.view.window.windowScene.interfaceOrientation == UIInterfaceOrientationLandscapeLeft ? TILT_LANDSCAPE_LEFT : TILT_LANDSCAPE_RIGHT;
}

// Whether the scene has settled into landscape, which way up the screen is then being known rather than taken.
- (bool)landscapeKnown {
  UIInterfaceOrientation const now{self.view.window.windowScene.interfaceOrientation};
  return now == UIInterfaceOrientationLandscapeLeft || now == UIInterfaceOrientationLandscapeRight;
}

- (double)sensitivity {
  NSNumber *const saved{[NSUserDefaults.standardUserDefaults objectForKey:sensitivity_setting]};
  return saved ? saved.doubleValue : 1.0;
}

- (NSString *)sensitivityLabel {
  double const chosen{[self sensitivity]};
  if(chosen <= 0) return @"TILT OFF";
  if(!motion.deviceMotionAvailable) return @"NO TILT";
  return [NSString stringWithFormat:@"TILT x%.2g", chosen];
}

// Core Motion's latest sample, where it has a reading of gravity that says which way it is, and a time.
- (std::optional<motion_sample>)gravity {
  CMDeviceMotion *const now{motion.deviceMotion};
  if(!now || !std::isfinite(now.timestamp)) return std::nullopt;
  tilt_vec3 const measured{now.gravity.x, now.gravity.y, now.gravity.z};
  bool const finite{std::isfinite(measured.x) && std::isfinite(measured.y) && std::isfinite(measured.z)};
  if(!finite || (measured.x == 0 && measured.y == 0 && measured.z == 0)) return std::nullopt;
  return motion_sample{measured, now.timestamp};
}

// The reference, in the axes of the screen as it is mounted, kept for the same hold when the screen turns over from one
// landscape to the other: the device then holds the same attitude upside down, its x and y the other way round.
- (void)followTurn {
  // Until the scene has settled into landscape, which way up the screen is is only taken, and a reference already taken
  // stays as it is.
  if(referenced && ![self landscapeKnown]) return;
  tilt_orientation const now{[self orientation]};
  if(!referenced) {
    reference = tilt_default_reference(now);
  } else if(now != reference_orientation) {
    reference = {-reference.x, -reference.y, reference.z};
    tilt_steady_reset(&steady);                                                // The steadying starts afresh from the new reference.
  }
  reference_orientation = now;
}

// Whether the screen may be mounted turned from the device's body, in whose axes Core Motion measures: a phone's screen
// wider across than any single-screen phone's, as the unfolded iPhone Duo's inner one is. An iPad's screen, and a phone's
// that is its only one, are mounted as their bodies are.
- (bool)turnableScreen {
  UIScreen *const screen{self.view.window.screen ?: UIScreen.mainScreen};
  CGSize const native{screen.nativeBounds.size};
  return UIDevice.currentDevice.userInterfaceIdiom == UIUserInterfaceIdiomPhone && std::min(native.width, native.height) > 1600;
}

// The screen's quarter turns from the device's body, as gravity tells them, which on the unfolded iPhone Duo is one. Where
// gravity can't tell, as with the screen held flat, or which way up the screen is isn't known yet, they are owed until it
// can be, and the reference, in the screen's axes, is turned with them when they are found.
- (void)findTurn:(tilt_vec3)gravity {
  std::optional<int> found;
  if([self landscapeKnown]) found = corncob::ios::screen_quarters(gravity, [self orientation], [self turnableScreen]);
  turn_owed = !found;
  if(!found) return;
  reference = corncob::ios::screen_gravity(reference, *found - quarters);
  quarters = *found;
}

// The attitude held now becomes the centre, on the screen as it is mounted: owed until there is gravity to go by and the
// scene has settled into landscape.
- (void)recentre {
  auto const now{[self gravity]};
  owed = !now || ![self landscapeKnown];
  if(owed) return;
  [self followTurn];
  [self findTurn:now->gravity];
  reference = tilt_recentre(corncob::ios::screen_gravity(now->gravity, quarters), reference);
  referenced = true;
  // The steadying starts afresh from the new centre, rather than gliding to it from the old.
  tilt_steady_reset(&steady);
}

// From the cockpit to the view from outside the aircraft, and back.
- (void)changeView {
  game->control(game->chasing() ? corncob::game::control_id::first_person : corncob::game::control_id::third_person);
}

- (void)press:(int)code {
  game->key(code, key_action::press, 0);
  game->key(code, key_action::release, 0);
}

// A failure while the game runs, such as a save that can't be written, stops the game and says why, rather than ending
// the app with an exception nothing catches. Each way into the game while it runs, a frame, a key or typing, comes here.
- (void)stopFor:(std::exception const &)error {
  [link invalidate];
  link = nil;
  game.reset();
  [self showProblem:error.what() heading:@"Corncob Redux has stopped"];
}

- (void)typeText:(NSString *)text {
  if(!game) return;
  try {
    [self typeEach:text];
  } catch(std::exception const &error) {
    [self stopFor:error];
  }
}

- (void)typeEach:(NSString *)text {
  for(NSUInteger at{0}; at < text.length;) {
    NSRange const range{[text rangeOfComposedCharacterSequenceAtIndex:at]};
    NSString *const character{[text substringWithRange:range]};
    at = NSMaxRange(range);
    if([character isEqualToString:@"\n"]) {
      [self press:keys::enter];
      continue;
    }
    // The menus' font has no lower case: names are typed in capitals, as on the original's keyboard. Other pages take
    // keys as typed, as the briefing tells j from J.
    NSString *const typed{naming ? character.uppercaseString : character};
    UTF32Char codepoint{0};
    if([typed getBytes:&codepoint maxLength:sizeof(codepoint) usedLength:nullptr encoding:NSUTF32LittleEndianStringEncoding options:0
                 range:NSMakeRange(0, typed.length) remainingRange:nullptr]) {
      game->character(codepoint);
    }
  }
}

- (void)typeBackspace {
  if(!game) return;
  try {
    [self press:keys::backspace];
  } catch(std::exception const &error) {
    [self stopFor:error];
  }
}

- (void)leave {
  if(!game) return;
  try {
    game->leave();
  } catch(std::exception const &error) {
    [self stopFor:error];
  }
}

// A hardware keyboard's keys, as GLFW codes, with the characters they type. While the on-screen keyboard is up, the keys
// that type reach the game through it, as text, Return and Backspace, and are left alone here so as not to act twice.
// Each key's release goes the way its press went: Return that ends the prompt puts the keyboard away before the key is
// let go, and its release must not then reach the next page as a second Return.
- (BOOL)keysOf:(NSSet<UIPress *> *)presses change:(key_action)change {
  if(!game) return NO;
  BOOL const typed_through{typing.isFirstResponder};
  BOOL handled{NO};
  for(UIPress *press in presses) {
    UIKey *const key{press.key};
    if(!key) continue;
    int const code{corncob::ios::glfw_key(key.keyCode)};
    if(code == keys::unbound) continue;
    int const modifiers{modifiers_of(key.modifierFlags)};
    if(change == key_action::press) {
      if(typed_through && (code == keys::enter || code == keys::keypad_enter || code == keys::backspace ||
                           (key.characters.length == 1 && [key.characters characterAtIndex:0] >= 0x20 && [key.characters characterAtIndex:0] < 0x7f))) {
        left_to_typing.insert(code);
        continue;
      }
      // A press the game takes, such as a repeat once the keyboard has gone, gives it the release too.
      left_to_typing.erase(code);
    } else if(left_to_typing.erase(code) != 0) {
      continue;
    }
    try {
      game->key(code, change, modifiers);
      if(change == key_action::press && (modifiers & (corncob::platform::control_modifier | corncob::platform::super_modifier)) == 0) {
        NSString *const typed{key.characters};
        if(typed.length == 1 && [typed characterAtIndex:0] >= 0x20 && [typed characterAtIndex:0] < 0x7f) game->character([typed characterAtIndex:0], code);
      }
    } catch(std::exception const &error) {
      [self stopFor:error];
      return YES;
    }
    handled = YES;
  }
  return handled;
}
- (void)pressesBegan:(NSSet<UIPress *> *)presses withEvent:(UIPressesEvent *)event {
  if(![self keysOf:presses change:key_action::press]) [super pressesBegan:presses withEvent:event];
}
- (void)pressesEnded:(NSSet<UIPress *> *)presses withEvent:(UIPressesEvent *)event {
  if(![self keysOf:presses change:key_action::release]) [super pressesEnded:presses withEvent:event];
}
- (void)pressesCancelled:(NSSet<UIPress *> *)presses withEvent:(UIPressesEvent *)event {
  if(![self keysOf:presses change:key_action::release]) [super pressesCancelled:presses withEvent:event];
}

- (void)controller:(corncob::ios::hands &)held flying:(bool)flying {
  /// The first extended gamepad: its left stick flies, its right stick's x steers on the ground and yaws, the triggers
  /// work the throttle; A fires, B launches a missile, X brakes, Y changes the view and Menu opens the menu. In the
  /// menus, the D-pad, A and B work the arrows, OK and Back
  GCExtendedGamepad *const gamepad{GCController.current.extendedGamepad};
  if(!gamepad) return;
  auto edge{[](bool &was, bool const now){
    bool const pressed{now && !was};
    was = now;
    return pressed;
  }};
  bool const menu{edge(pad_menu, gamepad.buttonMenu.pressed)};
  bool const view{edge(pad_view, gamepad.buttonY.pressed)};
  bool const up{edge(pad_up, gamepad.dpad.up.pressed)};
  bool const down{edge(pad_down, gamepad.dpad.down.pressed)};
  bool const left{edge(pad_left, gamepad.dpad.left.pressed)};
  bool const right{edge(pad_right, gamepad.dpad.right.pressed)};
  bool const accept{edge(pad_accept, gamepad.buttonA.pressed)};
  bool const back{edge(pad_back, gamepad.buttonB.pressed)};
  accept_held_over = accept_held_over && gamepad.buttonA.pressed;
  back_held_over = back_held_over && gamepad.buttonB.pressed;
  held.controller = true;
  if(flying) {
    held.stick_x = gamepad.leftThumbstick.xAxis.value;
    held.stick_y = -gamepad.leftThumbstick.yAxis.value;
    held.rudder = gamepad.rightThumbstick.xAxis.value;
    held.throttle_up = held.throttle_up || gamepad.rightTrigger.pressed;
    held.throttle_down = held.throttle_down || gamepad.leftTrigger.pressed;
    held.gun = held.gun || (gamepad.buttonA.pressed && !accept_held_over);
    held.missile = held.missile || (gamepad.buttonB.pressed && !back_held_over);
    held.brakes = held.brakes || gamepad.buttonX.pressed;
    if(menu) [self press:keys::escape];
    if(view) [self changeView];
  } else {
    if(up) [self press:keys::up];
    if(down) [self press:keys::down];
    if(left) [self press:keys::left];
    if(right) [self press:keys::right];
    if(accept) [self press:keys::enter];
    if(back || menu) [self press:keys::escape];
    // Held in the menus, however they came to be held.
    accept_held_over = gamepad.buttonA.pressed;
    back_held_over = gamepad.buttonB.pressed;
  }
}

- (void)tick:(CADisplayLink *)sender {
  if(!game) return;
  try {
    [self advance];
  } catch(std::exception const &error) {
    [self stopFor:error];
  }
}

- (void)advance {
  @autoreleasepool {
    corncob::ios::hands held;
    for(auto const tap : [pad takeTaps]) {
      switch(tap.button) {
      case pad_button::control:
        game->control(tap.control);
        break;
      case pad_button::view:
        [self changeView];
        break;
      case pad_button::recentre:
        [self recentre];
        break;
      case pad_button::menu:
      case pad_button::back:
        [self press:keys::escape];
        break;
      case pad_button::up:
        [self press:keys::up];
        break;
      case pad_button::down:
        [self press:keys::down];
        break;
      case pad_button::left:
        [self press:keys::left];
        break;
      case pad_button::right:
        [self press:keys::right];
        break;
      case pad_button::accept:
        [self press:keys::enter];
        break;
      case pad_button::keyboard:
        if(typing.isFirstResponder) {
          [typing resignFirstResponder];
          [self becomeFirstResponder];
        } else {
          [typing becomeFirstResponder];
        }
        break;
      case pad_button::sensitivity: {
        double const now{[self sensitivity]};
        auto const at{std::ranges::find_if(sensitivities, [&](double const step){return step >= now - 1e-9;})};
        double const chosen{at == sensitivities.end() || at + 1 == sensitivities.end() ? sensitivities.front() : *(at + 1)};
        [NSUserDefaults.standardUserDefaults setDouble:chosen forKey:sensitivity_setting];
        break;
      }
      case pad_button::mission:
        [self press:keys::function(2)];
        break;
      case pad_button::score:
        [self press:keys::function(3)];
        break;
      case pad_button::help:
        [self press:keys::function(4)];
        break;
      case pad_button::more:
        break;
      }
    }
    held.touched = [pad heldControls];
    // A flight starts from the attitude the device is held in, and so does one that goes on on a screen of a new size:
    // out of flight the centre follows the device, so the frame a flight starts in has it, and a recentre that had no
    // gravity to go by is tried again until it has.
    if(!was_flying || owed) [self recentre];
    double const sensitivity{[self sensitivity]};
    if(sensitivity > 0) {
      // The stick stays centred while which way up the screen is, or how it is turned from the device, isn't known: the
      // axes could be the wrong way round.
      if(auto const now{[self gravity]}) {
        bool const landscape{[self landscapeKnown]};
        if(landscape) {
          [self followTurn];
          if(turn_owed) [self findTurn:now->gravity];
        }
        if(landscape && !turn_owed) {
          // Each sample steadied once, by how long after the last Core Motion measured it: a frame that finds the same
          // sample again keeps the stick where it is.
          tilt_angles const measured{tilt_deflection(corncob::ios::screen_gravity(now->gravity, quarters), [self orientation], reference)};
          held.tilt = tilt_shape(tilt_steady_step(&steady, measured, now->at - steadied_at), sensitivity);
          steadied_at = now->at;
        } else {
          held.tilt = tilt_axes{};
          tilt_steady_reset(&steady);
        }
      }
    } else {
      tilt_steady_reset(&steady);
    }
    [self controller:held flying:was_flying];
    corncob::ios::shown_frame shown;
    double const now{CACurrentMediaTime()};
    if(!game->frame(now, held, shown)) {
      // The game ended: --seconds, a scene's end or Quit. An app may not close itself for good, but this one is done; a
      // still asked for and not yet made fails the run.
      bool const missed{!options.capture.empty() && !captured};
      if(missed) std::cout << "Could not capture " << options.capture << ": the run ended first" << std::endl;
      game.reset();
      exit(missed ? EXIT_FAILURE : EXIT_SUCCESS);
    }
    was_flying = shown.flying;
    naming = shown.naming;
    if(!shown.menu_text && typing.isFirstResponder) {
      [typing resignFirstResponder];
      [self becomeFirstResponder];
    }
    [pad show:[self padScene:shown]];
    if(!presenter->present(shown.pixels, (__bridge id<MTLTexture>)shown.texture, shown.texture_size, shown.readout, [self safeArea])) {
      game->drop_frame_timing();
    } else if(!presented) {
      presented = true;
      std::cout << "presented: the first frame" << std::endl;
    }
    if(!options.capture.empty() && !captured && now - started >= options.capture_at && game->ready_to_capture()) {
      captured = true;
      game->end_frame_timing();
      NSURL *const url{[documents URLByAppendingPathComponent:[NSString stringWithUTF8String:options.capture.c_str()]]};
      auto const *const still{game->captured()};
      bool const written{still && write_png(*still, url)};
      std::cout << (written ? "Captured " : "Could not capture ") << url.path.UTF8String << std::endl;
      // A still is all a capture without --seconds is for; a capture that failed fails the run at once.
      if(options.seconds <= 0 || !written) {
        game.reset();
        exit(written ? EXIT_SUCCESS : EXIT_FAILURE);
      }
    }
  }
}

@end

@interface CorncobSceneDelegate : UIResponder <UIWindowSceneDelegate>
@property(nonatomic, strong) UIWindow *window;
@end

@implementation CorncobSceneDelegate
- (void)scene:(UIScene *)scene willConnectToSession:(UISceneSession *)session options:(UISceneConnectionOptions *)connectionOptions {
  auto *const windowScene{static_cast<UIWindowScene *>(scene)};
  self.window = [[UIWindow alloc] initWithWindowScene:windowScene];
  self.window.rootViewController = [CorncobGameController new];
  [self.window makeKeyAndVisible];
}
- (void)sceneWillResignActive:(UIScene *)scene {
  [static_cast<CorncobGameController *>(self.window.rootViewController) leave];
}
@end

@interface CorncobAppDelegate : UIResponder <UIApplicationDelegate>
@end

@implementation CorncobAppDelegate
- (UISceneConfiguration *)application:(UIApplication *)application configurationForConnectingSceneSession:(UISceneSession *)session
                              options:(UISceneConnectionOptions *)options {
  UISceneConfiguration *const configuration{[[UISceneConfiguration alloc] initWithName:@"Default" sessionRole:session.role]};
  configuration.delegateClass = CorncobSceneDelegate.class;
  return configuration;
}
@end

int main(int const argc, char *argv[]) {
  @autoreleasepool {
    return UIApplicationMain(argc, argv, nil, NSStringFromClass(CorncobAppDelegate.class));
  }
}
