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
#include <chrono>
#include <cmath>
#include <format>
#include <iostream>
#include <mach-o/dyld.h>
#include <mach-o/loader.h>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>
#include <os/proc.h>
#include <sys/sysctl.h>
#include "game/front_end.h"
#include "game/preferences.h"
#include "hid_keys.h"
#include "made_up_tilt.h"
#include "menu_settings.h"
#include "metal/chip_watch.h"
#include "metal_presenter.h"
#include "screen_turn.h"
#include "session_sender.h"
#include "telemetry.h"
#include "tilt.h"
#include "tilt_centre.h"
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

// The tilt's sensitivity. One kept as tiltSensitivity, by builds before GEN-161, may be a stray touch's, so it goes unread
// and the tilt starts again at 1.
NSString *const sensitivity_setting{@"tiltSensitivityChosen"};
// Whether play sessions are recorded, on unless turned off.
NSString *const telemetry_setting{@"telemetry"};
// Whether finished sessions are sent to the build's receiver, if it names one, on unless turned off.
NSString *const sending_setting{@"sendSessions"};
// Seconds away from the app after which the play so far is closed and sent, as the app may never run again. A shorter
// absence leaves the session whole. iOS gives an app that leaves about 30 seconds, and the rest are for the sending.
NSTimeInterval constexpr brief_absence{10};

namespace telemetry = corncob::ios::telemetry;

// Each on-screen button by the name the session's record gives it, every one of them in order, those for the game's
// controls, MORE's pop-out's among them, by the control's name.
using corncob::game::control_id;
std::array<std::pair<control_id, std::string_view>, corncob::game::control_count> constexpr control_names{{
  {control_id::roll_left, "roll_left"},
  {control_id::roll_right, "roll_right"},
  {control_id::pitch_up, "pitch_up"},
  {control_id::pitch_down, "pitch_down"},
  {control_id::rudder_left, "rudder_left"},
  {control_id::rudder_right, "rudder_right"},
  {control_id::brakes, "brakes"},
  {control_id::throttle_up, "throttle_up"},
  {control_id::throttle_down, "throttle_down"},
  {control_id::forward, "forward"},
  {control_id::backward, "backward"},
  {control_id::strafe_left, "strafe_left"},
  {control_id::strafe_right, "strafe_right"},
  {control_id::jump, "jump"},
  {control_id::drop_through, "drop_through"},
  {control_id::gun, "gun"},
  {control_id::pistol, "pistol"},
  {control_id::cannon, "cannon"},
  {control_id::missile, "missile"},
  {control_id::autopilot, "autopilot"},
  {control_id::flaps, "flaps"},
  {control_id::rocket, "rocket"},
  {control_id::eject, "eject"},
  {control_id::parachute, "parachute"},
  {control_id::remote, "remote"},
  {control_id::rear, "rear"},
  {control_id::cockpit, "cockpit"},
  {control_id::ground, "ground"},
  {control_id::look, "look"},
  {control_id::map, "map"},
  {control_id::rescue, "rescue"},
  {control_id::messages, "messages"},
  {control_id::pause, "pause"},
  {control_id::bomb, "bomb"},
  {control_id::charge, "charge"},
  {control_id::detonate, "detonate"},
  {control_id::sound, "sound"},
  {control_id::fast_forward, "fast_forward"},
  {control_id::first_person, "first_person"},
  {control_id::third_person, "third_person"},
  {control_id::turn_left, "turn_left"},
  {control_id::turn_right, "turn_right"},
  {control_id::look_up, "look_up"},
  {control_id::look_down, "look_down"},
}};
static_assert([]{
  for(std::size_t at{0}; at < control_names.size(); ++at) {
    if(static_cast<std::size_t>(control_names[at].first) != at) return false;
  }
  return true;
}(), "control_names has each control once, in order");
std::array<std::pair<pad_button, std::string_view>, 19> constexpr button_names{{
  {pad_button::view, "view"},
  {pad_button::recentre, "level"},
  {pad_button::menu, "menu"},
  {pad_button::more, "more"},
  {pad_button::mission, "mission"},
  {pad_button::score, "score"},
  {pad_button::help, "help"},
  {pad_button::up, "up"},
  {pad_button::down, "down"},
  {pad_button::left, "left"},
  {pad_button::right, "right"},
  {pad_button::accept, "ok"},
  {pad_button::back, "back"},
  {pad_button::keyboard, "keyboard"},
  {pad_button::sensitivity, "tilt"},
  {pad_button::telemetry, "log"},
  {pad_button::sending, "send"},
  {pad_button::throttle, "throttle"},
  {pad_button::rudder, "rudder"},
}};

std::string_view pad_name(corncob::ios::pad_tap const tap) {
  if(tap.button == pad_button::control) {
    auto const at{static_cast<std::size_t>(tap.control)};
    return at < control_names.size() ? control_names[at].second : "unknown";
  }
  auto const found{std::ranges::find(button_names, tap.button, &std::pair<pad_button, std::string_view>::first)};
  return found == button_names.end() ? "unknown" : found->second;
}

std::string text_of(NSString *const text) {
  return telemetry::token(text ? text.UTF8String : "");
}

std::string_view thermal_name(NSProcessInfoThermalState const state) {
  switch(state) {
  case NSProcessInfoThermalStateNominal: return "nominal";
  case NSProcessInfoThermalStateFair: return "fair";
  case NSProcessInfoThermalStateSerious: return "serious";
  case NSProcessInfoThermalStateCritical: return "critical";
  }
  return "unknown";
}

std::string_view orientation_name(UIInterfaceOrientation const orientation) {
  switch(orientation) {
  case UIInterfaceOrientationPortrait: return "portrait";
  case UIInterfaceOrientationPortraitUpsideDown: return "portrait_upside_down";
  case UIInterfaceOrientationLandscapeLeft: return "landscape_left";
  case UIInterfaceOrientationLandscapeRight: return "landscape_right";
  default: return "unknown";
  }
}

// The device's model, as Apple names it, such as iPhone17,1; in the simulator, the model it simulates.
std::string device_model() {
  NSString *const simulated{NSProcessInfo.processInfo.environment[@"SIMULATOR_MODEL_IDENTIFIER"]};
  if(simulated) return text_of(simulated);
  std::array<char, 64> model{};
  std::size_t size{model.size()};
  if(sysctlbyname("hw.machine", model.data(), &size, nullptr, 0) != 0) return "-";
  return telemetry::token(model.data());
}

// The app's executable's UUID, which its dSYM shares, for naming a crash's backtrace with atos.
std::string executable_uuid() {
  auto const *const header{reinterpret_cast<mach_header_64 const *>(_dyld_get_image_header(0))};
  if(!header || header->magic != MH_MAGIC_64) return "-";
  auto const *command{reinterpret_cast<load_command const *>(header + 1)};
  for(uint32_t index{0}; index < header->ncmds; ++index) {
    if(command->cmd == LC_UUID) {
      std::string text;
      for(uint8_t const byte : reinterpret_cast<uuid_command const *>(command)->uuid) text += std::format("{:02X}", byte);
      return text;
    }
    command = reinterpret_cast<load_command const *>(reinterpret_cast<char const *>(command) + command->cmdsize);
  }
  return "-";
}

// An Objective-C exception nothing caught, written before the app aborts, which the crash handler then writes too.
void uncaught(NSException *const exception) {
  // Its name only: its reason can hold any text, a path or what was typed among it.
  telemetry::write_crash_reason("exception", exception.name.UTF8String);
}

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
  corncob::metal::chip_watch chip;                                             // Before what waits by it, which it must outlive.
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
  corncob::ios::tilt_centre centre;
  bool was_flying;
  UITouch *on_menu;                                                            // The finger on the menus, off the pad's buttons,
  NSTimeInterval on_menu_since;                                                // when it went down, by the system's uptime,
  CGRect on_menu_area;                                                         // and the screen it went down on.
  corncob::render::video_size shown_size;                                      // The frame last shown, which it touches,
  CGRect shown_area;                                                           // where on the screen it was placed,
  bool shown_beside;                                                           // whether beside the menus' buttons
  bool shown_filling;                                                          // or over the whole screen, with them on it.
  corncob::render::video_size shown_places;                                    // In what places on it are given.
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
  corncob::ios::tilt_steps stepper;
  bool stalled;                                                                // Whether --stall-chip has stalled the graphics chip.
  bool captured;
  bool presented;                                                              // Whether a frame has been presented, which the log says
                                                                               // once, for simulator-run.sh's screenshots.
  double started;
  NSURL *documents;
  NSString *reported;                                                          // The screen as last printed.
  // The play session being recorded, if one is.
  std::unique_ptr<telemetry::recorder> session;
  bool logging;                                                                // Whether LOG is on, as it stays once a session has ended with the game.
  std::string play;                                                            // The play's first session, by name, and which of its
  unsigned int part;                                                           // sessions this is: each long absence starts another.
  bool away;                                                                   // Whether the app is in the background,
  NSTimer *parting;                                                            // the wait for the absence to be a long one, and the time
  UIBackgroundTaskIdentifier held_open;                                        // asked of the system to wait and send in.
  CorncobSessionSender *sender;                                                // Nil where the build names no receiver.
  double last_shown;                                                           // When the frame before was shown, 0 after a pause.
  bool shown_now;                                                              // Whether this tick put a frame on the screen.
  std::string layout_noted;                                                    // The layout as last recorded.
  NSMutableArray<id<NSObject>> *observers;
}

- (void)loadView {
  self.view = [[CorncobMetalView alloc] initWithFrame:UIScreen.mainScreen.bounds];
  self.view.multipleTouchEnabled = YES;
  self.view.backgroundColor = UIColor.blackColor;
}

- (void)viewDidLoad {
  [super viewDidLoad];
  telemetry::install_crash_handler();
  NSSetUncaughtExceptionHandler(&uncaught);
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
    presenter = std::make_unique<corncob::ios::metal_presenter>(device, queue, layer, &chip);
    game = std::make_unique<corncob::ios::touch_game>(options, std::filesystem::path{documents.path.UTF8String}, (__bridge void *)device, (__bridge void *)queue, &chip);
  } catch(std::exception const &error) {
    [self showProblem:error.what() heading:@"Corncob Redux cannot start"];
    return;
  }
  pad = [[CorncobTouchPad alloc] initWithFrame:self.view.bounds];
  pad.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
  pad.hidden = options.no_controls;
  if(options.show_more) [pad showMore:YES];
  [pad showSlides:options.slides];
  __weak CorncobGameController *const weak{self};
  pad.pressed = ^(corncob::ios::pad_tap const tap, NSTimeInterval const held) {
    [weak notePress:tap held:held];
  };
  pad.slid = ^(std::string const &fields) {
    [weak noteSlide:fields];
  };
  __block std::string said;
  pad.placed = ^(std::string const &places) {
    if(places == said) return;
    said = places;
    std::cout << "flight controls: " << places << std::endl;
  };
  [self.view addSubview:pad];
  typing = [[CorncobTyping alloc] initWithFrame:CGRectZero];
  typing.game = self;
  [self.view addSubview:typing];
  motion = [CMMotionManager new];
  if(motion.deviceMotionAvailable) {
    motion.deviceMotionUpdateInterval = 1.0 / 60.0;
    [motion startDeviceMotionUpdates];
  }
  held_open = UIBackgroundTaskInvalid;
  [self watchTheSystem];
  sender = [[CorncobSessionSender alloc] initWithFolder:[documents URLByAppendingPathComponent:@"telemetry" isDirectory:YES]];
  NSNumber *const recording{[NSUserDefaults.standardUserDefaults objectForKey:telemetry_setting]};
  if(options.telemetry.value_or(recording ? recording.boolValue : true)) [self startSession];
  pad.recording = session ? @"LOG ON" : @"LOG OFF";
  [self updateSending];
  started = CACurrentMediaTime();
  link = [CADisplayLink displayLinkWithTarget:self selector:@selector(tick:)];
  link.preferredFrameRateRange = CAFrameRateRangeMake(60, 60, 60);
  [link addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
}

// The first session of a play.
- (void)startSession {
  play.clear();
  part = 0;
  [self startPart];
}

// A new session's file, which begins with its place in the play, the app, the device and its screen, and the controls
// there are.
- (void)startPart {
  try {
    session = std::make_unique<telemetry::recorder>(std::filesystem::path{documents.path.UTF8String} / "telemetry", std::chrono::system_clock::now());
  } catch(std::exception const &error) {
    std::cerr << "WARNING: no telemetry: " << error.what() << std::endl;
    return;
  }
  if(play.empty()) play = session->path().stem().string();
  session->line("play", "first={} part={}", play, ++part);
  // The folder, made by the recorder, stays out of iCloud and computer backups, so that its sessions leave the device
  // only when shared; the Files app still shows them. A folder the flag can't be set on is said in the session.
  NSURL *const folder{[documents URLByAppendingPathComponent:@"telemetry" isDirectory:YES]};
  NSError *problem_setting{nil};
  bool const unbacked{[folder setResourceValue:@YES forKey:NSURLIsExcludedFromBackupKey error:&problem_setting] == YES};
  if(!unbacked) std::cerr << "WARNING: the sessions' folder may be backed up: " << problem_setting.localizedDescription.UTF8String << std::endl;
  NSBundle *const bundle{NSBundle.mainBundle};
  session->line("app", "version={} build={} uuid={}", text_of([bundle objectForInfoDictionaryKey:@"CFBundleShortVersionString"]),
                text_of([bundle objectForInfoDictionaryKey:@"CFBundleVersion"]), executable_uuid());
  UIDevice *const device{UIDevice.currentDevice};
  session->line("device", "model={} kind={} os={} version={} simulator={:d}", device_model(), text_of(device.model), text_of(device.systemName),
                text_of(device.systemVersion), NSProcessInfo.processInfo.environment[@"SIMULATOR_MODEL_IDENTIFIER"] != nil);
  UIScreen *const screen{UIScreen.mainScreen};
  session->line("display", "points={:.0f}x{:.0f} pixels={:.0f}x{:.0f} scale={:.2f} max_fps={}", screen.bounds.size.width, screen.bounds.size.height,
                screen.nativeBounds.size.width, screen.nativeBounds.size.height, screen.nativeScale, screen.maximumFramesPerSecond);
  auto const buttons{corncob::ios::every_pad_button(sender != nil)};
  auto listed{[](std::vector<corncob::ios::pad_tap> const &taps){
    std::string names;
    for(auto const tap : taps) names += (names.empty() ? "" : ",") + std::string{pad_name(tap)};
    return names;
  }};
  // With what the menus list, tapped itself.
  session->line("controls", "names={},item more={}", listed(buttons.every), listed(buttons.popped));
  session->line("setting", "tilt={:.2f} tilt_available={:d}", [self sensitivity], motion.deviceMotionAvailable);
  session->line("storage", "backed_up={:d}", !unbacked);
  [self noteThermal];
  [self notePower];
  for(GCController *controller in GCController.controllers) [self noteController:controller connected:YES];
  layout_noted.clear();
  // Before the view is in its window its layout is no layout yet: the first real one is recorded as it comes.
  if(self.view.window) [self noteLayout];
  // A part begun as the play goes on may keep the centre an earlier one tells of.
  if(auto const carried{centre.carried([self tiltScreen], [self clock])}) session->write("tilt", *carried);
  if(game) game->record(session.get());
  telemetry::records(session.get());
  logging = true;
}

- (void)stopSession {
  logging = false;
  // Before the session is closed, which would have it be the next to send.
  [self updateSending];
  if(!session) return;
  session->line("telemetry", "state=off");
  telemetry::records(nullptr);
  if(game) game->record(nullptr);
  session.reset();
}

- (bool)sendsSessions {
  NSNumber *const saved{[NSUserDefaults.standardUserDefaults objectForKey:sending_setting]};
  return saved ? saved.boolValue : true;
}

// Sessions are sent while LOG and SEND are both on. SEND shows only where there is a receiver to send to.
- (void)updateSending {
  if(!sender) return;
  bool const on{[self sendsSessions]};
  pad.sending = on ? @"SEND ON" : @"SEND OFF";
  [sender allow:logging && on];
}

- (void)notePress:(corncob::ios::pad_tap)tap held:(NSTimeInterval)held {
  if(session) session->line("touch", "control={} held={:.3f}", pad_name(tap), held);
}

- (void)noteSlide:(std::string const &)fields {
  if(session) session->write("slide", fields);
}

- (void)noteThermal {
  if(session) session->line("thermal", "state={}", thermal_name(NSProcessInfo.processInfo.thermalState));
}

- (void)notePower {
  if(session) session->line("power", "low={:d}", NSProcessInfo.processInfo.lowPowerModeEnabled);
}

- (void)noteController:(GCController *)controller connected:(BOOL)connected {
  if(session) {
    session->line("controller", "state={} category={} extended={:d}", connected ? "connected" : "disconnected", text_of(controller.productCategory),
                  controller.extendedGamepad != nil);
  }
}

- (void)noteApp:(NSString *)state {
  // The time away isn't a frame's.
  last_shown = 0;
  if([state isEqualToString:@"foreground"]) [self comeBack];
  if(session) session->line("app", "state={}", text_of(state));
  if([state isEqualToString:@"inactive"]) {
    [self holdOpen];
  } else if([state isEqualToString:@"background"]) {
    // A suspended app may never run again: what it has recorded is written first.
    if(session) session->flush();
    [self goAway];
  } else if([state isEqualToString:@"active"]) {
    [self letGo:held_open];
  }
}

// Time for the app to run in the background, asked for before it goes there, as the system may take a moment to grant it:
// only where sessions are sent. There may be some to send even once the game has stopped and its session has ended.
- (void)holdOpen {
  if(held_open != UIBackgroundTaskInvalid || !logging || !sender || ![self sendsSessions]) return;
  __weak CorncobGameController *const weak{self};
  held_open = [UIApplication.sharedApplication beginBackgroundTaskWithName:@"play" expirationHandler:^{
    CorncobGameController *const controller{weak};
    if(!controller) return;
    // Taken back before the absence was a long one, with no time to send in: the session goes on if the player comes back.
    [controller->parting invalidate];
    controller->parting = nil;
    [controller letGo:controller->held_open];
  }];
}

- (void)letGo:(UIBackgroundTaskIdentifier)held {
  // One let go already, as when the system took it back, is another's by now, or none.
  if(held == UIBackgroundTaskInvalid || held != held_open) return;
  held_open = UIBackgroundTaskInvalid;
  [UIApplication.sharedApplication endBackgroundTask:held];
}

- (void)goAway {
  away = true;
  // Asked for again if the system took it back while the app was inactive.
  [self holdOpen];
  if(held_open == UIBackgroundTaskInvalid) return;
  if(!session) {
    // None to close: any still to be sent are tried at once.
    [self sendHeldOpen];
    return;
  }
  __weak CorncobGameController *const weak{self};
  parting = [NSTimer scheduledTimerWithTimeInterval:brief_absence repeats:NO block:^(NSTimer *) {[weak partNow];}];
}

// The absence is a long one: the session is closed and sent, and the play goes on in another if the player comes back.
- (void)partNow {
  [parting invalidate];
  parting = nil;
  if(!away || !session) return;
  session->line("left", "part={}", part);
  telemetry::records(nullptr);
  if(game) game->record(nullptr);
  session.reset();
  [self updateSending];
  [self sendHeldOpen];
}

// Sends what there is in the time held, which is let go once that is done.
- (void)sendHeldOpen {
  __weak CorncobGameController *const weak{self};
  UIBackgroundTaskIdentifier const held{held_open};
  [sender finishWithin:30 then:^{[weak letGo:held];}];
}

// The app comes to the foreground: from a long absence, with the play's next session. A launch, which comes to it too, is
// no return.
- (void)comeBack {
  if(!away) return;
  away = false;
  [parting invalidate];
  parting = nil;
  if(game && logging && !session) {
    [self startPart];
    if(!session) {
      logging = false;
      pad.recording = @"LOG OFF";
      [self updateSending];
    }
  }
  // The network may be another by now.
  [sender tryNow];
}

// What the waits for the graphics chip have told, for the session: one that ran out, or the chip back from that.
- (void)noteChip {
  for(auto const &note : chip.take_notes()) {
    if(session) session->write("chip", note);
  }
}

// Work the graphics chip can't finish until --stall-chip's seconds are up, nor any of the app's after it.
- (void)stallChip {
  stalled = true;
  id<MTLSharedEvent> const event{[device newSharedEvent]};
  id<MTLCommandBuffer> const commands{[queue commandBuffer]};
  if(!event || !commands) {
    std::cout << "Could not stall the graphics chip" << std::endl;
    return;
  }
  [commands encodeWaitForEvent:event value:1];
  [commands commit];
  dispatch_after(dispatch_time(DISPATCH_TIME_NOW, static_cast<std::int64_t>(options.stall_for * NSEC_PER_SEC)), dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
    event.signaledValue = 1;
  });
  std::cout << "Stalling the graphics chip, as --stall-chip asks" << std::endl;
}

// The game is done: the session is written to its end, and sent.
- (void)endSession {
  [self noteChip];
  telemetry::records(nullptr);
  session.reset();
  [self updateSending];
}

// The app ends itself, with the session ended and, where there is a receiver, up to 3 seconds to send it: one not sent
// by then is sent when the app next starts.
- (void)exitWith:(int)status {
  game.reset();
  [self endSession];
  if(!sender) exit(status);
  [link invalidate];
  link = nil;
  [sender finishWithin:3 then:^{exit(status);}];
}

// The screen as laid out: its size changes as a foldable folds or unfolds, and the view's as it turns, and the unfolded
// iPhone Duo's inner screen may be turned from the body.
- (void)noteLayout {
  if(!session) return;
  CGRect const screen{(self.view.window.screen ?: UIScreen.mainScreen).bounds};
  CGSize const view{self.view.bounds.size};
  UIEdgeInsets const safe{self.view.safeAreaInsets};
  std::string const layout{std::format("screen={:.0f}x{:.0f} view={:.0f}x{:.0f} safe={:.0f},{:.0f},{:.0f},{:.0f} orientation={} turnable={:d}",
                                       screen.size.width, screen.size.height, view.width, view.height, safe.top, safe.left, safe.bottom, safe.right,
                                       orientation_name(self.view.window.windowScene.interfaceOrientation), [self turnableScreen])};
  if(layout == layout_noted) return;
  layout_noted = layout;
  session->write("layout", layout);
}

// What the system tells the app that the session records: heat, low power, memory running short, the app going to the
// background and back, and controllers, each on the main thread.
- (void)watchTheSystem {
  observers = [NSMutableArray new];
  __weak CorncobGameController *const weak{self};
  auto watch{[&](NSNotificationName const name, void (^const act)(NSNotification *)) {
    [observers addObject:[NSNotificationCenter.defaultCenter addObserverForName:name object:nil queue:NSOperationQueue.mainQueue usingBlock:act]];
  }};
  watch(NSProcessInfoThermalStateDidChangeNotification, ^(NSNotification *) {[weak noteThermal];});
  watch(NSProcessInfoPowerStateDidChangeNotification, ^(NSNotification *) {[weak notePower];});
  watch(UIApplicationDidReceiveMemoryWarningNotification, ^(NSNotification *) {[weak noteMemory];});
  watch(UIApplicationDidEnterBackgroundNotification, ^(NSNotification *) {[weak noteApp:@"background"];});
  watch(UIApplicationWillEnterForegroundNotification, ^(NSNotification *) {[weak noteApp:@"foreground"];});
  watch(UIApplicationWillResignActiveNotification, ^(NSNotification *) {[weak noteApp:@"inactive"];});
  watch(UIApplicationDidBecomeActiveNotification, ^(NSNotification *) {[weak noteApp:@"active"];});
  watch(GCControllerDidConnectNotification, ^(NSNotification *note) {[weak noteController:note.object connected:YES];});
  watch(GCControllerDidDisconnectNotification, ^(NSNotification *note) {[weak noteController:note.object connected:NO];});
}

- (void)noteMemory {
  if(session) session->line("memory", "warning=1 available_mb={}", os_proc_available_memory() / (1024 * 1024));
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
    .back{shown.back},
    .settings{shown.settings},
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
  [self noteLayout];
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

// That part of it, in points, as the menus are laid out in it.
- (corncob::ios::menu_place)menuArea {
  CGRect const area{UIEdgeInsetsInsetRect(self.view.bounds, self.view.safeAreaInsets)};
  return {area.origin.x, area.origin.y, area.size.width, area.size.height};
}

// Where the frame goes: a menu made to fill the screen on all of it, the others clear of their buttons, and all else, or
// one without buttons, in the whole of what is clear.
- (CGRect)frameArea {
  if(!shown_beside || (options.no_controls && !shown_filling)) return [self safeArea];
  CGFloat const scale{[self scale]};
  if(shown_filling) return CGRectMake(0, 0, self.view.bounds.size.width * scale, self.view.bounds.size.height * scale);
  auto const menu{corncob::ios::lay_out_menus([self menuArea]).menu};
  return CGRectMake(menu.left * scale, menu.top * scale, menu.width * scale, menu.height * scale);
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

// Seconds of a clock that runs on while the device sleeps, as a pause may be spent, which CACurrentMediaTime's doesn't:
// Apple's steady_clock reads CLOCK_MONOTONIC_RAW, chosen in libc++ for that.
- (double)clock {
  return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// Core Motion's latest sample, where it has a reading of gravity that says which way it is, and a time; or a made-up
// hand's, as this device would measure it.
- (std::optional<corncob::ios::motion_sample>)gravity {
  if(auto const hand{game->hand_gravity()}) {
    return corncob::ios::motion_sample{corncob::ios::as_measured(*hand, [self orientation], [self screenQuarters]), game->hand_time(),
                                       corncob::ios::as_measured(game->hand_rotation(), [self orientation], [self screenQuarters])};
  }
  CMDeviceMotion *const now{motion.deviceMotion};
  if(!now || !std::isfinite(now.timestamp)) return std::nullopt;
  tilt_vec3 const measured{now.gravity.x, now.gravity.y, now.gravity.z};
  bool const finite{std::isfinite(measured.x) && std::isfinite(measured.y) && std::isfinite(measured.z)};
  if(!finite || (measured.x == 0 && measured.y == 0 && measured.z == 0)) return std::nullopt;
  return corncob::ios::motion_sample{measured, now.timestamp, {now.rotationRate.x, now.rotationRate.y, now.rotationRate.z}};
}

// Whether the screen may be mounted turned from the device's body, in whose axes Core Motion measures: a phone's screen
// wider across than any single-screen phone's, as the unfolded iPhone Duo's inner one is. An iPad's screen, and a phone's
// that is its only one, are mounted as their bodies are.
- (bool)turnableScreen {
  UIScreen *const screen{self.view.window.screen ?: UIScreen.mainScreen};
  CGSize const native{screen.nativeBounds.size};
  return UIDevice.currentDevice.userInterfaceIdiom == UIUserInterfaceIdiomPhone && std::min(native.width, native.height) > 1600;
}

// The quarter turns the screen is mounted at: the unfolded iPhone Duo's is the only one turned.
- (int)screenQuarters {
  return [self turnableScreen] ? corncob::ios::duo_quarters : 0;
}

// The screen as the tilt's centre goes by it.
- (corncob::ios::tilt_screen)tiltScreen {
  CGSize const native{(self.view.window.screen ?: UIScreen.mainScreen).nativeBounds.size};
  return {.orientation{[self orientation]}, .settled{[self landscapeKnown]}, .quarters{[self screenQuarters]}, .width{native.width}, .height{native.height}};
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
  if(session) session->line("stopped", "reason={}", telemetry::brief(error.what()));
  [link invalidate];
  link = nil;
  game.reset();
  // The game won't run again, so its session is written to its end now, not if the app is one day closed.
  [self endSession];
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
  on_menu = nil;                                                               // Its end may never come once the app is left,
  [pad letGo];                                                                 // nor those of the pad's fingers.
  if(!game) return;
  try {
    game->leave();
    // Flight is left now, even if it goes on again before a frame shows the menu.
    centre.shown({}, [self clock]);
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

// Where a finger is on the menu shown, in its own places, however finely it is drawn.
- (corncob::render::frame_point)placeOf:(UITouch *)touch {
  CGPoint const point{[touch locationInView:self.view]};
  CGRect const placed{corncob::ios::frame_placement(shown_area, shown_size, shown_filling)};
  if(CGRectIsNull(placed)) return {-1, -1};
  CGFloat const scale{[self scale]};
  return corncob::render::point_in_frame(point.x * scale, point.y * scale, placed.origin.x, placed.origin.y, placed.size.width, placed.size.height,
                                         shown_places);
}

// Lets go of a finger once the screen has changed under it, as when a phone unfolds: it is over another place of the page.
// So is one that went down since, until a frame shows that was made for the screen as it is now.
- (void)dropMovedFinger {
  if(!on_menu || CGRectEqualToRect([self frameArea], on_menu_area)) return;
  on_menu = nil;
  if(game) game->cancel_menu_touch();
}

// Touches off the pad's buttons come here. One finger at a time works the menus; in flight they do nothing.
- (void)touchesBegan:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
  if(!game || was_flying || on_menu) return;
  on_menu = touches.anyObject;
  on_menu_since = on_menu.timestamp;
  on_menu_area = shown_area;
  game->touch_menu([self placeOf:on_menu], on_menu.timestamp);
}

- (void)touchesMoved:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
  [self dropMovedFinger];
  if(game && on_menu && [touches containsObject:on_menu]) game->move_on_menu([self placeOf:on_menu]);
}

- (void)touchesEnded:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
  [self dropMovedFinger];
  if(!on_menu || ![touches containsObject:on_menu]) return;
  UITouch *const lifted{on_menu};
  on_menu = nil;
  if(!game) return;
  try {
    game->lift_from_menu([self placeOf:lifted], lifted.timestamp - on_menu_since);
  } catch(std::exception const &error) {
    [self stopFor:error];
  }
}

- (void)touchesCancelled:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
  if(!on_menu || ![touches containsObject:on_menu]) return;
  on_menu = nil;
  if(game) game->cancel_menu_touch();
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
  double const began{CACurrentMediaTime()};
  shown_now = false;
  try {
    [self advance];
  } catch(std::exception const &error) {
    [self stopFor:error];
  }
  // Told now, not with the next frame: the app may be suspended before that, and never run again.
  [self noteChip];
  // A frame the screen never showed is not one: the next that is shown counts the whole wait since the last.
  if(!shown_now) return;
  // The time since the frame before was shown, and the time this one took the app.
  if(session && last_shown > 0) session->frame(sender.timestamp - last_shown, CACurrentMediaTime() - began, sender.targetTimestamp - sender.timestamp);
  last_shown = sender.timestamp;
}

- (void)advance {
  @autoreleasepool {
    // While the graphics chip is behind, no frame can be shown: the game's time stands still, so that nothing flies unseen.
    bool const behind{chip.behind([self clock])};
    [self noteChip];
    if(behind) return;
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
        centre.level([self clock]);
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
        auto const chosen{stepper.tap([self sensitivity], CACurrentMediaTime())};
        if(!chosen) {
          [pad announce:@"TAP AGAIN: TILT OFF" for:corncob::ios::tilt_steps::asks_for];
          break;
        }
        [NSUserDefaults.standardUserDefaults setDouble:*chosen forKey:sensitivity_setting];
        if(session) session->line("setting", "tilt={:.2f}", *chosen);
        [pad announce:[self sensitivityLabel] for:2.5];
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
      case pad_button::telemetry:
        if(session) {
          [self stopSession];
        } else {
          [self startSession];
        }
        [NSUserDefaults.standardUserDefaults setBool:session != nullptr forKey:telemetry_setting];
        pad.recording = session ? @"LOG ON" : @"LOG OFF";
        [self updateSending];
        break;
      case pad_button::sending:
        [NSUserDefaults.standardUserDefaults setBool:![self sendsSessions] forKey:sending_setting];
        [self updateSending];
        break;
      case pad_button::more:
      case pad_button::throttle:
      case pad_button::rudder:
        break;
      }
    }
    held.touched = [pad heldControls];
    auto const slides{[pad slides]};
    held.throttle = slides.throttle;
    held.brakes = slides.brakes;
    held.slid_rudder = slides.rudder;
    // The walking hand holds the pad's buttons where a finger would.
    if(char const *const label{game->hand_button()}) {
      if(auto const under{[pad controlUnder:label]}) held.touched.set(static_cast<std::size_t>(*under));
    }
    double const read_at{[self clock]};
    held.tilt = centre.read([self gravity], [self tiltScreen], [self sensitivity], read_at);
    held.centres = centre.taken();
    [self controller:held flying:was_flying];
    corncob::ios::shown_frame shown;
    double const now{CACurrentMediaTime()};
    if(options.crash_at >= 0 && now - started >= options.crash_at) {
      std::cout << "Crashing, as --crash-at asks" << std::endl;
      volatile int *const nowhere{nullptr};
      *nowhere = 1;
    }
    if(options.stall_at >= 0 && !stalled && now - started >= options.stall_at) [self stallChip];
    CGSize const whole{self.view.bounds.size};
    game->set_menu_screen(corncob::ios::fill_screen(whole.width, whole.height, [self menuArea]));
    if(!game->frame(now, held, shown)) {
      // The game ended: --seconds, a scene's end or Quit. An app may not close itself for good, but this one is done; a
      // still asked for and not yet made fails the run.
      bool const missed{!options.capture.empty() && !captured};
      if(missed) std::cout << "Could not capture " << options.capture << ": the run ended first" << std::endl;
      [self exitWith:missed ? EXIT_FAILURE : EXIT_SUCCESS];
      return;
    }
    centre.shown({.started{shown.flight_started}, .flying{shown.flying && !shown.halted}, .radio{shown.radio}, .stepped_out{shown.stepped_out}, .boarded{shown.boarded}},
                 read_at);
    was_flying = shown.flying;
    shown_beside = !shown.flying && !shown.radio;                              // A radio message shows over the flight's last frame.
    shown_filling = shown.fills;
    shown_places = shown.places;
    for(auto const &note : centre.take_notes()) {
      if(session) session->write("tilt", note);
    }
    if(shown.dropped) return;
    naming = shown.naming;
    if(!shown.menu_text && typing.isFirstResponder) {
      [typing resignFirstResponder];
      [self becomeFirstResponder];
    }
    [pad show:[self padScene:shown]];
    [pad read:shown.readings];
    CGRect const area{[self frameArea]};
    shown_now = presenter->present(shown.pixels, (__bridge id<MTLTexture>)shown.texture, shown.texture_size, shown.readout, area, shown.fills);
    if(!shown_now) {
      game->drop_frame_timing();
      game->menu_unseen();
    } else {
      game->frame_seen(CACurrentMediaTime());
      shown_size = shown.size;
      shown_area = area;
      if(!presented) std::cout << "presented: the first frame" << std::endl;
      presented = true;
    }
    if(!options.capture.empty() && !captured && game->ready_to_capture(now - started)) {
      captured = true;
      game->end_frame_timing();
      NSURL *const url{[documents URLByAppendingPathComponent:[NSString stringWithUTF8String:options.capture.c_str()]]};
      auto const *const still{game->captured()};
      bool const written{still && write_png(*still, url)};
      std::cout << (written ? "Captured " : "Could not capture ") << url.path.UTF8String << std::endl;
      // A still is all a capture without --seconds is for; a capture that failed fails the run at once.
      if(options.seconds <= 0 || !written) {
        [self exitWith:written ? EXIT_SUCCESS : EXIT_FAILURE];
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
