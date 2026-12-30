#import <Foundation/Foundation.h>

static id playbackActivity;

__attribute__((constructor)) static void BeginActivity(void) {
  @autoreleasepool {
    playbackActivity = [NSProcessInfo.processInfo
        beginActivityWithOptions:NSActivityUserInitiatedAllowingIdleSystemSleep | NSActivityLatencyCritical
                          reason:@"Measure media playback timing"];
  }
}
