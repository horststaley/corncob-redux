#import "session_sender.h"
#import <UIKit/UIKit.h>
#include <atomic>
#include <chrono>
#include <iostream>
#include <memory>
#include <string>
#include "outbox.h"

namespace {

namespace telemetry = corncob::ios::telemetry;

// The Info.plist's name for the receiver's address, empty unless CORNCOB_IOS_RECEIVER is given to the build. It is
// private: it's never printed, nor is an error's text, which could hold it, but only its domain and number.
NSString *const address_key{@"CorncobSessionReceiver"};

} // anonymous namespace

@interface CorncobSessionSender () <NSURLSessionTaskDelegate>
@end

// All but init runs on the queue.
@implementation CorncobSessionSender {
  dispatch_queue_t queue;
  NSURLSession *network;
  NSURL *address;
  UIApplication *application;
  std::unique_ptr<telemetry::outbox> outbox;
  std::atomic<bool> allowed;                                                   // Set on any thread, so that nothing starts once it is off.
  NSURLSessionUploadTask *sending;                                             // The session being sent, if one is,
  BOOL stopped;                                                                // and whether it was stopped, as no longer allowed.
  unsigned long attempts;                                                      // Counted so that a wait overtaken by an attempt ends.
  dispatch_block_t finished;
}

- (instancetype)initWithFolder:(NSURL *)folder {
  if(!(self = [super init])) return nil;
  NSString *const named{[NSBundle.mainBundle objectForInfoDictionaryKey:address_key]};
  NSURL *const receiver{named.length > 0 ? [NSURL URLWithString:named] : nil};
  if(receiver.host.length == 0) return nil;
  address = [receiver URLByAppendingPathComponent:@"session"];
  application = UIApplication.sharedApplication;
  NSURL *const support{[NSFileManager.defaultManager URLsForDirectory:NSApplicationSupportDirectory inDomains:NSUserDomainMask].firstObject};
  [NSFileManager.defaultManager createDirectoryAtURL:support withIntermediateDirectories:YES attributes:nil error:nil];
  outbox = std::make_unique<telemetry::outbox>(folder.path.UTF8String, [support URLByAppendingPathComponent:@"sent-sessions"].path.UTF8String);
  queue = dispatch_queue_create("session sender", dispatch_queue_attr_make_with_qos_class(DISPATCH_QUEUE_SERIAL, QOS_CLASS_UTILITY, 0));
  NSOperationQueue *const answers{[NSOperationQueue new]};
  answers.underlyingQueue = queue;
  // Nothing of the exchange, such as a cookie, is kept.
  NSURLSessionConfiguration *const configuration{NSURLSessionConfiguration.ephemeralSessionConfiguration};
  configuration.timeoutIntervalForRequest = 30;
  configuration.timeoutIntervalForResource = 600;
  network = [NSURLSession sessionWithConfiguration:configuration delegate:self delegateQueue:answers];
  return self;
}

- (void)allow:(BOOL)now {
  allowed = now;
  dispatch_async(queue, ^{
    if(!now && self->sending) {
      self->stopped = YES;
      [self->sending cancel];
    }
    [self sendNext];
  });
}

- (void)tryNow {
  dispatch_async(queue, ^{[self sendNext];});
}

- (void)finishWithin:(NSTimeInterval)seconds then:(dispatch_block_t)done {
  // Whichever comes first, the end of the sending or of the time, both on the main thread, is the only one to say so.
  __block BOOL said{NO};
  dispatch_block_t const once{^{
    if(said) return;
    said = YES;
    done();
  }};
  dispatch_async(queue, ^{
    self->finished = once;
    [self sendNext];
  });
  dispatch_after(dispatch_time(DISPATCH_TIME_NOW, static_cast<int64_t>(seconds * NSEC_PER_SEC)), dispatch_get_main_queue(), once);
}

// Nothing more is sent for now.
- (void)rest {
  if(finished) dispatch_async(dispatch_get_main_queue(), finished);
  finished = nil;
}

- (void)sendNext {
  if(sending) return;
  auto const session{allowed ? outbox->next() : std::nullopt};
  if(!session) {
    [self rest];
    return;
  }
  ++attempts;
  NSMutableURLRequest *const request{[NSMutableURLRequest requestWithURL:address]};
  request.HTTPMethod = @"POST";
  [request setValue:@"text/plain" forHTTPHeaderField:@"Content-Type"];
  [request setValue:@(session->stem().c_str()) forHTTPHeaderField:@"X-Corncob-Session"];
  // The app may be suspended as this is sent: the system is asked for the time to finish, and when it gives no more, the
  // sending is given up until later.
  __block UIBackgroundTaskIdentifier kept_running{UIBackgroundTaskInvalid};
  __block bool given_up{false};
  dispatch_block_t const let_rest{^{
    if(kept_running != UIBackgroundTaskInvalid) [self->application endBackgroundTask:kept_running];
    kept_running = UIBackgroundTaskInvalid;
  }};
  kept_running = [application beginBackgroundTaskWithName:@"session" expirationHandler:^{
    dispatch_sync(self->queue, ^{
      if(kept_running != UIBackgroundTaskInvalid) {
        given_up = true;
        [self->sending cancel];
      }
      let_rest();
    });
  }];
  // Turned off since the session was looked for, nothing starts.
  if(!allowed) {
    let_rest();
    [self rest];
    return;
  }
  std::filesystem::path const file{*session};
  sending = [network uploadTaskWithRequest:request fromFile:[NSURL fileURLWithPath:@(file.c_str())]
                         completionHandler:^(NSData *, NSURLResponse *const response, NSError *const error) {
    bool const answered{!error && [response isKindOfClass:NSHTTPURLResponse.class]};
    std::string problem;
    if(error) {
      problem = std::string{", "} + error.domain.UTF8String + ' ' + std::to_string(error.code);
      // One that had ended by itself just before has an error of its own.
      if(given_up && error.code == NSURLErrorCancelled) problem += ", given up as its background time ran out";
    }
    [self sent:file status:answered ? static_cast<int>(static_cast<NSHTTPURLResponse *>(response).statusCode) : 0 problem:problem];
    // Only now, when the next, if there is one, has asked for its own time.
    let_rest();
  }];
  [sending resume];
}

// PROBLEM is what to print after the status, if there was an error.
- (void)sent:(std::filesystem::path const &)file status:(int)status problem:(std::string const &)problem {
  bool const was_stopped{stopped && status == 0};
  sending = nil;
  stopped = NO;
  if(was_stopped) {
    // No failure of the receiver's; and if sessions may be sent again by now, this one goes first.
    [self sendNext];
  } else {
    auto const result{outbox->answered(file, status)};
    std::cout << "session sending: " << file.stem().string() << ' '
              << (result == telemetry::send_result::sent ? "sent" : result == telemetry::send_result::refused ? "refused" : "failed") << ", status " << status << problem << std::endl;
    if(result == telemetry::send_result::failed) {
      [self rest];
      auto const attempt{attempts};
      dispatch_after(dispatch_time(DISPATCH_TIME_NOW, std::chrono::nanoseconds{outbox->wait()}.count()), queue, ^{
        if(self->attempts == attempt) [self sendNext];
      });
    } else {
      [self sendNext];
    }
  }
}

// A session goes to the receiver alone, wherever that says to send it instead.
- (void)URLSession:(NSURLSession *)session task:(NSURLSessionTask *)task willPerformHTTPRedirection:(NSHTTPURLResponse *)response
        newRequest:(NSURLRequest *)request completionHandler:(void (^)(NSURLRequest *))completionHandler {
  completionHandler(nil);
}

@end
