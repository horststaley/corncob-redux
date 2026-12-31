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
#include <string>
#include <vector>
#include <os/proc.h>
#include <sys/sysctl.h>
#include "controller.h"
#include "hid_keys.h"
#include "metal/chip_watch.h"
#include "metal_presenter.h"
#include "phone_app.h"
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
using corncob::platform::key_action;

// Whether finished sessions are sent to the build's receiver, if it names one, on unless turned off.
NSString *const sending_setting{@"sendSessions"};
// Seconds away from the app after which the play so far is closed and sent, as the app may never run again. A shorter
// absence leaves the session whole. iOS gives an app that leaves about 30 seconds, and the rest are for the sending.
NSTimeInterval constexpr brief_absence{10};

namespace telemetry = corncob::ios::telemetry;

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
// For the game: what of the phone's it asks for, as phone_system has it.
- (corncob::ios::phone_screen)screen;
- (std::optional<corncob::ios::motion_sample>)motion;
- (bool)measuresTilt;
- (bool)present:(corncob::ios::shown_frame const &)shown in:(corncob::ios::frame_area const &)area;
- (CorncobTouchPad *)pad;
- (bool)isTyping;
- (void)showKeyboard:(bool)shown;
- (bool)sends;
- (void)changeSending;
- (void)updateSending;
- (void)describe:(telemetry::recorder &)session;
- (void)describeState:(telemetry::recorder &)session;
- (void)stallChip:(double)seconds inOne:(bool)inOne;
- (void *)renewGraphics;
- (void)stoppedFor:(std::string const &)reason;
- (void)exitWith:(int)status;
@end

namespace {

// UIKit's side of the game's app.
class uikit_system final : public corncob::ios::phone_system {
private:
  __weak CorncobGameController *controller;

public:
  explicit uikit_system(CorncobGameController *const controller) : controller{controller} {}

  double time() override {return CACurrentMediaTime();}
  // CACurrentMediaTime's clock stops while the device sleeps: Apple's steady_clock reads CLOCK_MONOTONIC_RAW, chosen in
  // libc++ as it doesn't.
  double long_time() override {return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();}
  corncob::ios::phone_screen screen() override {return [controller screen];}
  std::optional<corncob::ios::motion_sample> motion() override {return [controller motion];}
  bool measures_tilt() override {return [controller measuresTilt];}
  bool hardware_keyboard() override {return GCKeyboard.coalescedKeyboard != nil;}
  // The first extended gamepad.
  std::optional<corncob::ios::controller_state> gamepad() override {
    GCExtendedGamepad *const now{GCController.current.extendedGamepad};
    if(!now) return std::nullopt;
    return corncob::ios::controller_state{
      .stick_x{now.leftThumbstick.xAxis.value},
      .stick_y{-now.leftThumbstick.yAxis.value},
      .rudder{now.rightThumbstick.xAxis.value},
      .throttle_up{now.rightTrigger.pressed == YES},
      .throttle_down{now.leftTrigger.pressed == YES},
      .a{now.buttonA.pressed == YES},
      .b{now.buttonB.pressed == YES},
      .x{now.buttonX.pressed == YES},
      .y{now.buttonY.pressed == YES},
      .menu{now.buttonMenu.pressed == YES},
      .up{now.dpad.up.pressed == YES},
      .down{now.dpad.down.pressed == YES},
      .left{now.dpad.left.pressed == YES},
      .right{now.dpad.right.pressed == YES},
    };
  }
  bool present(corncob::ios::shown_frame const &frame, corncob::ios::frame_area const &area) override {return [controller present:frame in:area];}
  void draw_pad() override {[[controller pad] drawPad];}
  void announce(std::string const &words, double const seconds) override {[[controller pad] announce:[NSString stringWithUTF8String:words.c_str()] for:seconds];}
  bool typing() override {return [controller isTyping];}
  void show_keyboard(bool const shown) override {[controller showKeyboard:shown];}
  std::optional<double> setting(std::string_view const name) override {
    NSNumber *const saved{[NSUserDefaults.standardUserDefaults objectForKey:[NSString stringWithUTF8String:std::string{name}.c_str()]]};
    return saved ? std::optional{saved.doubleValue} : std::nullopt;
  }
  void keep(std::string_view const name, double const value) override {
    [NSUserDefaults.standardUserDefaults setDouble:value forKey:[NSString stringWithUTF8String:std::string{name}.c_str()]];
  }
  std::optional<bool> flag(std::string_view const name) override {
    NSNumber *const saved{[NSUserDefaults.standardUserDefaults objectForKey:[NSString stringWithUTF8String:std::string{name}.c_str()]]};
    return saved ? std::optional<bool>{saved.boolValue == YES} : std::nullopt;
  }
  void keep_flag(std::string_view const name, bool const on) override {
    [NSUserDefaults.standardUserDefaults setBool:on forKey:[NSString stringWithUTF8String:std::string{name}.c_str()]];
  }
  bool sends() override {return [controller sends];}
  void change_sending() override {[controller changeSending];}
  void recording_changed() override {[controller updateSending];}
  void describe(telemetry::recorder &session) override {[controller describe:session];}
  void describe_state(telemetry::recorder &session) override {[controller describeState:session];}
  bool write_still(corncob::render::framebuffer const &frame, std::filesystem::path const &file) override {
    return write_png(frame, [NSURL fileURLWithPath:[NSString stringWithUTF8String:file.c_str()]]);
  }
  void stall_gpu(double const seconds, bool const in_one) override {[controller stallChip:seconds inOne:in_one];}
  void *renew_graphics() override {return [controller renewGraphics];}
  void stopped(std::string const &reason) override {[controller stoppedFor:reason];}
  void leave(int const status) override {[controller exitWith:status];}
};

} // anonymous namespace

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
  std::unique_ptr<uikit_system> system;
  std::unique_ptr<corncob::ios::metal_presenter> presenter;
  corncob::ios::launch_options options;
  id<MTLDevice> device;
  id<MTLCommandQueue> queue;
  CAMetalLayer *layer;                                                         // The view's own, or a later one over it.
  id<MTLTexture> given;                                                        // The last frame's, which the app may give again.
  CADisplayLink *link;
  CorncobTouchPad *pad;
  // The game's app, which uses the pad and the system and so goes before them.
  std::unique_ptr<corncob::ios::phone_app> app;
  CorncobTyping *typing;
  UILabel *problem;
  CMMotionManager *motion;
  NSURL *documents;
  NSString *reported;                                                          // The screen as last printed.
  bool away;                                                                   // Whether the app is in the background,
  NSTimer *parting;                                                            // the wait for the absence to be a long one, and the time
  UIBackgroundTaskIdentifier held_open;                                        // asked of the system to wait and send in.
  CorncobSessionSender *sender;                                                // Nil where the build names no receiver.
  std::string layout_noted;                                                    // The layout as last recorded.
  bool unbacked;                                                               // The sessions' folder is kept out of backups.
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
  pad = [[CorncobTouchPad alloc] initWithFrame:self.view.bounds];
  pad.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
  try {
    options = corncob::ios::parse_launch_options(arguments);
    device = MTLCreateSystemDefaultDevice();
    if(!device) throw std::runtime_error{"this device has no Metal GPU"};
    queue = [device newCommandQueue];
    if(!queue) throw std::runtime_error{"the Metal GPU gave no command queue"};
    layer = static_cast<CAMetalLayer *>(self.view.layer);
    presenter = std::make_unique<corncob::ios::metal_presenter>(device, queue, layer, &chip);
    system = std::make_unique<uikit_system>(self);
    app = std::make_unique<corncob::ios::phone_app>(*system, [pad model], options, std::filesystem::path{documents.path.UTF8String}, (__bridge void *)device,
                                                    (__bridge void *)queue, &chip);
  } catch(std::exception const &error) {
    [self showProblem:error.what() heading:@"Corncob Redux cannot start"];
    return;
  }
  pad.hidden = options.no_controls;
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
  app->start();
  link = [CADisplayLink displayLinkWithTarget:self selector:@selector(tick:)];
  link.preferredFrameRateRange = CAFrameRateRangeMake(60, 60, 60);
  [link addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
}

- (corncob::ios::phone_screen)screen {
  CGSize const size{self.view.bounds.size};
  CGSize const native{(self.view.window.screen ?: UIScreen.mainScreen).nativeBounds.size};
  CGRect const area{UIEdgeInsetsInsetRect(self.view.bounds, self.view.safeAreaInsets)};
  corncob::ios::menu_place const clear{area.origin.x, area.origin.y, area.size.width, area.size.height};
  UIInterfaceOrientation const turned{self.view.window.windowScene.interfaceOrientation};
  return {
    .width{size.width},
    .height{size.height},
    .clear{clear},
    .reach{clear},
    .scale{[self scale]},
    .tilt{
      .orientation{turned == UIInterfaceOrientationLandscapeLeft ? TILT_LANDSCAPE_LEFT : TILT_LANDSCAPE_RIGHT},
      // Once the scene has settled into landscape, which way up the screen is is known rather than taken.
      .settled{turned == UIInterfaceOrientationLandscapeLeft || turned == UIInterfaceOrientationLandscapeRight},
      // The unfolded iPhone Duo's screen is the only one turned.
      .quarters{[self turnableScreen] ? corncob::ios::duo_quarters : 0},
      .width{native.width},
      .height{native.height},
    },
  };
}

- (CorncobTouchPad *)pad {
  return pad;
}

// What a session begins with that the system knows: the app, the device and its screen.
- (void)describe:(telemetry::recorder &)session {
  // The folder, made by the recorder, stays out of iCloud and computer backups, so that its sessions leave the device
  // only when shared; the Files app still shows them. A folder the flag can't be set on is said in the session.
  NSURL *const folder{[documents URLByAppendingPathComponent:@"telemetry" isDirectory:YES]};
  NSError *problem_setting{nil};
  unbacked = [folder setResourceValue:@YES forKey:NSURLIsExcludedFromBackupKey error:&problem_setting] == YES;
  if(!unbacked) std::cerr << "WARNING: the sessions' folder may be backed up: " << problem_setting.localizedDescription.UTF8String << std::endl;
  NSBundle *const bundle{NSBundle.mainBundle};
  session.line("app", "version={} build={} uuid={}", text_of([bundle objectForInfoDictionaryKey:@"CFBundleShortVersionString"]),
               text_of([bundle objectForInfoDictionaryKey:@"CFBundleVersion"]), executable_uuid());
  UIDevice *const used{UIDevice.currentDevice};
  session.line("device", "model={} kind={} os={} version={} simulator={:d}", device_model(), text_of(used.model), text_of(used.systemName), text_of(used.systemVersion),
               NSProcessInfo.processInfo.environment[@"SIMULATOR_MODEL_IDENTIFIER"] != nil);
  UIScreen *const screen{UIScreen.mainScreen};
  session.line("display", "points={:.0f}x{:.0f} pixels={:.0f}x{:.0f} scale={:.2f} max_fps={}", screen.bounds.size.width, screen.bounds.size.height,
               screen.nativeBounds.size.width, screen.nativeBounds.size.height, screen.nativeScale, screen.maximumFramesPerSecond);
}

// And how the device is as it begins.
- (void)describeState:(telemetry::recorder &)session {
  session.line("storage", "backed_up={:d}", !unbacked);
  [self noteThermal];
  [self notePower];
  for(GCController *controller in GCController.controllers) [self noteController:controller connected:YES];
  layout_noted.clear();
  // Before the view is in its window its layout is no layout yet: the first real one is recorded as it comes.
  if(self.view.window) [self noteLayout];
}

// The play session being recorded, or null.
- (telemetry::recorder *)session {
  return app ? app->session() : nullptr;
}

- (bool)sendsSessions {
  NSNumber *const saved{[NSUserDefaults.standardUserDefaults objectForKey:sending_setting]};
  return saved ? saved.boolValue : true;
}

- (bool)sends {
  return sender != nil;
}

- (void)changeSending {
  [NSUserDefaults.standardUserDefaults setBool:![self sendsSessions] forKey:sending_setting];
  [self updateSending];
}

// Sessions are sent while LOG and SEND are both on. SEND shows only where there is a receiver to send to.
- (void)updateSending {
  if(!sender) return;
  bool const on{[self sendsSessions]};
  [pad model].label_sending(on ? "SEND ON" : "SEND OFF", CACurrentMediaTime());
  [pad drawPad];
  [sender allow:app->logs() && on];
}

- (void)noteThermal {
  if(auto *const session{[self session]}) session->line("thermal", "state={}", thermal_name(NSProcessInfo.processInfo.thermalState));
}

- (void)notePower {
  if(auto *const session{[self session]}) session->line("power", "low={:d}", NSProcessInfo.processInfo.lowPowerModeEnabled);
}

- (void)noteController:(GCController *)controller connected:(BOOL)connected {
  if(auto *const session{[self session]}) {
    session->line("controller", "state={} category={} extended={:d}", connected ? "connected" : "disconnected", text_of(controller.productCategory),
                  controller.extendedGamepad != nil);
  }
}

- (void)noteApp:(NSString *)state {
  if(!app) return;
  app->break_frames();                                                         // The time away isn't a frame's.
  if([state isEqualToString:@"foreground"]) [self comeBack];
  auto *const session{[self session]};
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
  if(held_open != UIBackgroundTaskInvalid || !app->logs() || !sender || ![self sendsSessions]) return;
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
  if(![self session]) {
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
  if(!away || ![self session]) return;
  app->part();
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
  app->rejoin();
  // The network may be another by now.
  [sender tryNow];
}

// A queue, a layer and a presenter in place of those the graphics chip is stuck with: the new queue, or null if there is
// none to be had, and the old stay. The old presenter is never freed, and keeps its queue and layer, all of whose pictures
// the chip may hold.
- (void *)renewGraphics {
  id<MTLCommandQueue> const fresh{[device newCommandQueue]};
  if(!fresh) return nullptr;
  auto *const over{[CAMetalLayer layer]};
  try {
    auto made{std::make_unique<corncob::ios::metal_presenter>(device, fresh, over, &chip)};
    static_cast<void>(presenter.release());
    presenter = std::move(made);
  } catch(std::exception const &error) {
    std::cerr << "WARNING: the graphics could not be set up again: " << error.what() << std::endl;
    return nullptr;
  }
  [self fit:over];
  // Under the pad and over the last one, whose picture stays in sight until this one has its first.
  if(layer == self.view.layer) {
    [self.view.layer insertSublayer:over atIndex:0];
  } else {
    [self.view.layer insertSublayer:over above:layer];
  }
  layer = over;
  queue = fresh;
  return (__bridge void *)queue;
}

// Work the graphics chip can't finish until these seconds are up, nor any of the app's after it. Metal ends a wait after 5
// seconds, with a time-out error, on GitHub's Macs, so it is a row of short ones, or in one to see that happen.
- (void)stallChip:(double)seconds inOne:(bool)inOne {
  id<MTLSharedEvent> const event{[device newSharedEvent]};
  auto const pieces{inOne ? 1u : static_cast<unsigned int>(std::ceil(seconds / 2))};
  auto const began{std::chrono::steady_clock::now()};
  for(unsigned int number{1}; number <= pieces; ++number) {
    id<MTLCommandBuffer> const commands{event ? [queue commandBuffer] : nil};
    if(!commands) {
      std::cout << "Could not stall the graphics chip" << std::endl;
      return;
    }
    [commands encodeWaitForEvent:event value:number];
    [commands addCompletedHandler:^(id<MTLCommandBuffer> const done) {
      if(number != pieces && done.status != MTLCommandBufferStatusError) return;
      double const after{std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count()};
      std::string const how{done.status == MTLCommandBufferStatusError ? std::format("by the system, error {}", done.error.code) : std::string{"as asked"}};
      std::cout << std::format("The graphics chip's stall ended {} after {:.1f} s\n", how, after) << std::flush;
    }];
    [commands commit];
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, static_cast<std::int64_t>(seconds * number / pieces * NSEC_PER_SEC)), dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
      event.signaledValue = number;
    });
  }
  std::cout << "Stalling the graphics chip, as --stall-chip asks" << std::endl;
}

// The game has ended, and its session with it: the app ends itself, where there is a receiver after up to 3 seconds to send
// that session, which is sent when the app next starts if it wasn't by then.
- (void)exitWith:(int)status {
  if(!sender) exit(status);
  [link invalidate];
  link = nil;
  [sender finishWithin:3 then:^{exit(status);}];
}

// The screen as laid out: its size changes as a foldable folds or unfolds, and the view's as it turns, and the unfolded
// iPhone Duo's inner screen may be turned from the body.
- (void)noteLayout {
  auto *const session{[self session]};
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
  if(auto *const session{[self session]}) session->line("memory", "warning=1 available_mb={}", os_proc_available_memory() / (1024 * 1024));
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

- (CGFloat)scale {
  return self.view.window.screen.nativeScale > 0 ? self.view.window.screen.nativeScale : UIScreen.mainScreen.nativeScale;
}

// Sizes a layer the game is shown in to the view, at once rather than gradually.
- (void)fit:(CAMetalLayer *)shown {
  CGFloat const scale{[self scale]};
  CGSize const size{self.view.bounds.size};
  [CATransaction begin];
  CATransaction.disableActions = YES;
  if(shown != self.view.layer) shown.frame = self.view.bounds;
  // Those beneath too: the last picture stays in sight there until the newest layer has its first.
  for(CALayer *each in self.view.layer.sublayers) {
    if([each isKindOfClass:CAMetalLayer.class]) each.frame = self.view.bounds;
  }
  shown.contentsScale = scale;
  shown.drawableSize = CGSizeMake(size.width * scale, size.height * scale);
  [CATransaction commit];
}

- (void)viewDidLayoutSubviews {
  [super viewDidLayoutSubviews];
  [self noteLayout];
  [self fit:layer];
  if(app) app->resized();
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

- (bool)measuresTilt {
  return motion.deviceMotionAvailable;
}

// Core Motion's latest sample.
- (std::optional<corncob::ios::motion_sample>)motion {
  CMDeviceMotion *const now{motion.deviceMotion};
  if(!now) return std::nullopt;
  return corncob::ios::motion_sample{{now.gravity.x, now.gravity.y, now.gravity.z}, now.timestamp, {now.rotationRate.x, now.rotationRate.y, now.rotationRate.z}};
}

// Whether the screen may be mounted turned from the device's body, in whose axes Core Motion measures: a phone's screen
// wider across than any single-screen phone's, as the unfolded iPhone Duo's inner one is. An iPad's screen, and a phone's
// that is its only one, are mounted as their bodies are.
- (bool)turnableScreen {
  UIScreen *const screen{self.view.window.screen ?: UIScreen.mainScreen};
  CGSize const native{screen.nativeBounds.size};
  return UIDevice.currentDevice.userInterfaceIdiom == UIUserInterfaceIdiomPhone && std::min(native.width, native.height) > 1600;
}

- (void)stoppedFor:(std::string const &)reason {
  [link invalidate];
  link = nil;
  [self showProblem:reason.c_str() heading:@"Corncob Redux has stopped"];
}

- (void)typeText:(NSString *)text {
  for(NSUInteger at{0}; app && at < text.length;) {
    NSRange const range{[text rangeOfComposedCharacterSequenceAtIndex:at]};
    NSString *const character{[text substringWithRange:range]};
    at = NSMaxRange(range);
    // Names are typed in capitals, as on the original's keyboard. Other pages take keys as typed, as the briefing tells
    // j from J.
    NSString *const typed{app->wants_capitals() ? character.uppercaseString : character};
    UTF32Char codepoint{0};
    if([typed getBytes:&codepoint maxLength:sizeof(codepoint) usedLength:nullptr encoding:NSUTF32LittleEndianStringEncoding options:0
                 range:NSMakeRange(0, typed.length) remainingRange:nullptr]) {
      app->type(codepoint);
    }
  }
}

- (void)typeBackspace {
  if(app) app->press(keys::backspace);
}

- (bool)isTyping {
  return typing.isFirstResponder;
}

- (void)showKeyboard:(bool)shown {
  if(shown) {
    [typing becomeFirstResponder];
  } else {
    [typing resignFirstResponder];
    [self becomeFirstResponder];
  }
}

- (void)leave {
  if(app) app->leave();
}

// A hardware keyboard's keys, as GLFW codes, with the characters they type.
- (BOOL)keysOf:(NSSet<UIPress *> *)presses change:(key_action)change {
  if(!app || !app->runs()) return NO;
  BOOL handled{NO};
  for(UIPress *press in presses) {
    UIKey *const key{press.key};
    if(!key) continue;
    char32_t const typed{key.characters.length == 1 ? [key.characters characterAtIndex:0] : U'\0'};
    if(app->key(corncob::ios::glfw_key(key.keyCode), change, modifiers_of(key.modifierFlags), typed, typing.isFirstResponder)) handled = YES;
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

// Touches off the pad's buttons come here, and work the menus.
- (void)touchesBegan:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
  UITouch *const touch{touches.anyObject};
  CGPoint const at{[touch locationInView:self.view]};
  if(app) app->touch(number_of(touch), at.x, at.y, touch.timestamp);
}

- (void)touchesMoved:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
  for(UITouch *touch in touches) {
    CGPoint const at{[touch locationInView:self.view]};
    if(app) app->move(number_of(touch), at.x, at.y);
  }
}

- (void)touchesEnded:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
  for(UITouch *touch in touches) {
    CGPoint const at{[touch locationInView:self.view]};
    if(app) app->lift(number_of(touch), at.x, at.y, touch.timestamp);
  }
}

- (void)touchesCancelled:(NSSet<UITouch *> *)touches withEvent:(UIEvent *)event {
  for(UITouch *touch in touches) {
    if(app) app->cancel(number_of(touch));
  }
}

- (bool)present:(corncob::ios::shown_frame const &)shown in:(corncob::ios::frame_area const &)area {
  given = (__bridge id<MTLTexture>)shown.texture;
  return presenter->present(shown.pixels, given, shown.texture_size, shown.readout, area, shown.fills);
}

- (void)tick:(CADisplayLink *)sender {
  // The game's pictures and uploads are let go of each frame.
  @autoreleasepool {
    app->refresh(sender.timestamp, sender.targetTimestamp - sender.timestamp);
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
