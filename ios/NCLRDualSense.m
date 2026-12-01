// iOS 15+, ARC. Controller selection and all mutable state belong to the main queue.
#import <UIKit/UIKit.h>
#import <GameController/GameController.h>
#import <CoreHaptics/CoreHaptics.h>
#import <QuartzCore/QuartzCore.h>
#import <math.h>

extern void horizon_ios_add_motion(double dx, double dy);
void nclr_dualsense_look(double dx, double dy) { horizon_ios_add_motion(dx, dy); }
#include "NCLRPadControls.inc"

static GCController *dsPad;
static GCMotion *dsMotion;
static NSUInteger dsMotionGeneration;
static double dsLastSample, dsSensitivity = 1, dsStrength = 1;
static BOOL dsActive, dsAim, dsInGame;
static CHHapticEngine *dsEngine;
static id<CHHapticPatternPlayer> dsPlayer;
static BOOL dsStarting, dsReady;
static float dsIntensity;
static double dsPendingSeconds;

static void dsMain(dispatch_block_t block) {
    if (NSThread.isMainThread) block();
    else dispatch_async(dispatch_get_main_queue(), block);
}

static void dsStopPulse(void) {
    dsPendingSeconds = 0;
    [dsPlayer stopAtTime:CHHapticTimeImmediate error:nil];
    dsPlayer = nil;
}

static void dsReleaseEngine(void) {
    dsStopPulse();
    CHHapticEngine *old = dsEngine;
    dsEngine = nil; // Drop ownership before stop; late callbacks are identity-checked.
    [old stopWithCompletionHandler:nil];
    dsStarting = dsReady = NO;
}

static void dsConfigureMotion(void) {
    GCMotion *next = dsActive && dsInGame && dsAim ? dsPad.motion : nil;
    if (!next.hasRotationRate) next = nil;
    if (next == dsMotion) return;
    dsMotion.valueChangedHandler = nil;
    if (dsMotion.sensorsRequireManualActivation) dsMotion.sensorsActive = NO;
    dsMotion = next;
    dsLastSample = 0;
    const NSUInteger generation = ++dsMotionGeneration;
    if (!next) return;
    next.valueChangedHandler = ^(GCMotion *motion) {
        // Do not change handlerQueue: other controller clients may share it.
        GCRotationRate r = motion.rotationRate;
        double t = CACurrentMediaTime();
        dsMain(^{
            if (generation != dsMotionGeneration || motion != dsMotion) return;
            double dt = t - dsLastSample;
            if (t <= dsLastSample) return;
            dsLastSample = t;
            if (dt > 0.1 || CACurrentMediaTime() - t > 0.1 || !isfinite(r.y) || !isfinite(r.x)) return;
            // Y = yaw, X = pitch. Mouse positive axes point right/down.
            double scale = dt * dsSensitivity * (180.0 / (M_PI * 0.15));
            double dx = fabs(r.y) < 0.006 ? 0 : -r.y * scale;
            double dy = fabs(r.x) < 0.006 ? 0 : -r.x * scale;
            if (dx || dy) nclr_dualsense_look(fmax(-24, fmin(24, dx)), fmax(-24, fmin(24, dy)));
        });
    };
    if (next.sensorsRequireManualActivation) next.sensorsActive = YES;
}

static void dsSelect(GCController *next) {
    if (dsPad == next) return;
    GCController *old = dsPad;
    dsPad = nil;
    dsConfigureMotion();
    dsReleaseEngine();
    if (old) nclr_pad_unbind(old);
    dsPad = next;
    if (next && dsInGame) nclr_pad_bind(next);
    dsConfigureMotion();
}

void nclr_dualsense_game_active(BOOL active) {
    NSCAssert(NSThread.isMainThread, @"Game entry is on the UIKit thread");
    dsInGame = active;
    if (active && dsActive && dsPad) nclr_pad_bind(dsPad);
    else nclr_pad_unbind(nil);
    dsConfigureMotion();
}

static void dsScan(GCController *excluding) {
    NSArray<GCController *> *all = GCController.controllers;
    if (dsActive && dsPad && dsPad != excluding && [all containsObject:dsPad]) return;
    if (dsActive) for (GCController *pad in all) {
        if (pad != excluding && [pad.extendedGamepad isKindOfClass:GCDualSenseGamepad.class]) {
            dsSelect(pad);
            return;
        }
    }
    dsSelect(nil);
}

static void dsReadSettings(void) {
    NSUserDefaults *d = NSUserDefaults.standardUserDefaults;
    dsAim = [d boolForKey:@"NCLRGyroAim"];
    double s = [d doubleForKey:@"NCLRGyroSensitivity"], h = [d doubleForKey:@"NCLRRumbleStrength"];
    dsSensitivity = isfinite(s) ? fmax(0, fmin(3, s)) : 1;
    dsStrength = isfinite(h) ? fmax(0, fmin(1, h)) : 1;
    if (!dsStrength) dsStopPulse();
    dsConfigureMotion();
}

void nclr_dualsense_start(void) {
    dsMain(^{
        static dispatch_once_t once;
        dispatch_once(&once, ^{
            [NSUserDefaults.standardUserDefaults registerDefaults:@{@"NCLRGyroAim": @NO,
                @"NCLRGyroSensitivity": @1, @"NCLRRumbleStrength": @1}];
            NSNotificationCenter *nc = NSNotificationCenter.defaultCenter;
            for (NSString *name in @[GCControllerDidConnectNotification, GCControllerDidDisconnectNotification,
                UIApplicationWillResignActiveNotification, UIApplicationDidEnterBackgroundNotification,
                UIApplicationDidBecomeActiveNotification, NSUserDefaultsDidChangeNotification]) {
                // Process-lifetime observers. Snapshot/rescan also covers already-connected pads.
                [nc addObserverForName:name object:nil queue:NSOperationQueue.mainQueue usingBlock:^(NSNotification *n) {
                    if ([n.name isEqual:NSUserDefaultsDidChangeNotification]) { dsReadSettings(); return; }
                    if ([n.name isEqual:UIApplicationDidBecomeActiveNotification]) dsActive = YES;
                    else if ([n.name isEqual:UIApplicationWillResignActiveNotification] ||
                             [n.name isEqual:UIApplicationDidEnterBackgroundNotification]) dsActive = NO;
                    dsScan([n.name isEqual:GCControllerDidDisconnectNotification] ? n.object : nil);
                }];
            }
            dsActive = UIApplication.sharedApplication.applicationState == UIApplicationStateActive;
            dsReadSettings();
            dsScan(nil);
        });
    });
}

static void dsPlay(float amplitude, double seconds) {
    CHHapticEventParameter *p = [[CHHapticEventParameter alloc] initWithParameterID:CHHapticEventParameterIDHapticIntensity value:amplitude];
    CHHapticEvent *event = [[CHHapticEvent alloc] initWithEventType:CHHapticEventTypeHapticContinuous
        parameters:@[p] relativeTime:0 duration:seconds];
    CHHapticPattern *pattern = [[CHHapticPattern alloc] initWithEvents:@[event] parameters:@[] error:nil];
    dsPlayer = pattern ? [dsEngine createPlayerWithPattern:pattern error:nil] : nil;
    if (![dsPlayer startAtTime:CHHapticTimeImmediate error:nil]) dsReleaseEngine();
}

static void dsPlayPending(void) {
    double duration = dsPendingSeconds;
    dsPendingSeconds = 0;
    if (duration > 0) dsPlay(dsIntensity, duration);
}

void nclr_dualsense_rumble(float intensity, float seconds) {
    dsMain(^{
        dsStopPulse(); // Latest request wins, including explicit zero/stop.
        if (!dsActive || !dsPad.haptics || !isfinite(intensity) || !isfinite(seconds) ||
            intensity <= 0 || seconds <= 0 || dsStrength <= 0) return;
        if (!dsEngine) {
            dsEngine = [dsPad.haptics createEngineWithLocality:GCHapticsLocalityDefault];
            if (!dsEngine) return; // Never use the phone's haptic engine.
            __weak CHHapticEngine *owner = dsEngine;
            dispatch_block_t invalidated = ^{
                dsMain(^{ if (dsEngine && dsEngine == owner) dsReleaseEngine(); });
            };
            dsEngine.resetHandler = invalidated;
            dsEngine.stoppedHandler = ^(CHHapticEngineStoppedReason reason) { (void)reason; invalidated(); };
        }
        dsIntensity = (float)(fmin(1, intensity) * dsStrength);
        dsPendingSeconds = fmin(30, seconds);
        if (dsReady) { dsPlayPending(); return; }
        if (dsStarting) return;
        dsStarting = YES;
        __weak CHHapticEngine *owner = dsEngine;
        [dsEngine startWithCompletionHandler:^(NSError *error) {
            dsMain(^{
                if (!dsEngine || dsEngine != owner) return;
                dsStarting = NO;
                if (error) { dsReleaseEngine(); return; }
                dsReady = YES;
                dsPlayPending();
            });
        }];
    });
}

// Intended for main-thread settings UI; report OS-exposed capabilities, not transport.
NSString *nclr_dualsense_status(void) {
    NSCAssert(NSThread.isMainThread, @"Query DualSense status on the main thread");
    if (!dsPad) return @"未检测到活动的 DualSense 手柄。";
    return [NSString stringWithFormat:@"DualSense 已连接（手柄测试版 3 · 自动隐藏触屏按键）\n按键与摇杆：iOS 已识别；具体动作由游戏内绑定决定\n陀螺仪：%@\n手柄震动：%@",
        dsPad.motion.hasRotationRate ? (dsAim ? @"可用，瞄准已开启" : @"可用，瞄准已关闭") : @"系统未提供",
        dsPad.haptics ? @"系统已提供" : @"系统未提供"];
}
