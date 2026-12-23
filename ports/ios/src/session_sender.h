#pragma once

#import <Foundation/Foundation.h>

// Sends each finished play session once to the developer's receiver (tools/session-receiver), on a queue of its own: the
// session's file, over HTTPS, one at a time, oldest first. A session stays unsent until the receiver says it is safely
// kept, so one whose sending was cut off, by the app being suspended or ended or by the network, is sent again later.
// The file stays on the device either way.
@interface CorncobSessionSender : NSObject
// For the sessions in the folder; nil if the build names no receiver, as every build does unless told one. Made on the
// main thread.
- (instancetype)initWithFolder:(NSURL *)folder;
// Whether sessions may be sent, and the file of the one still being recorded, which isn't sent, or nil. Allowed, those
// waiting are sent now; no longer allowed, the one being sent is stopped.
- (void)allow:(BOOL)allowed recording:(NSString *)recording;
// Sends those waiting now, rather than when the wait after a failure is over.
- (void)tryNow;
// Calls done on the main thread once nothing more can be sent for now, or after so many seconds.
- (void)finishWithin:(NSTimeInterval)seconds then:(dispatch_block_t)done;
@end
