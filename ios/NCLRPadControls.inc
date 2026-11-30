// Included only by the ARC native manager. GameController objects stay on main;
// Rust may read the latest complete sample from any thread.
#import <GameController/GameController.h>
#import <UIKit/UIKit.h>
#import <os/lock.h>
#include <math.h>
#include <stdint.h>
#include <string.h>

typedef struct {
    uint32_t mask;
    float axes[6]; // LX, LY, RX, RY (GC: up is positive), L2, R2
} NCLRPadSnapshot;

static os_unfair_lock nclr_pad_lock = OS_UNFAIR_LOCK_INIT;
static NCLRPadSnapshot nclr_pad_latest;
static void nclr_pad_publish(NCLRPadSnapshot s) {
    os_unfair_lock_lock(&nclr_pad_lock);
    nclr_pad_latest = s;
    os_unfair_lock_unlock(&nclr_pad_lock);
}

uint32_t nclr_ds_read_pad(float *axes) {
    os_unfair_lock_lock(&nclr_pad_lock);
    NCLRPadSnapshot s = nclr_pad_latest;
    os_unfair_lock_unlock(&nclr_pad_lock);
    if (axes) memcpy(axes, s.axes, sizeof s.axes);
    return s.mask;
}

// The following state is main-thread-only. Never hold the snapshot lock while
// calling UIKit, GameController, the run loop, or engine code.
static GCController *nclr_pad_owner;
static NSTimer *nclr_pad_timer;
static BOOL nclr_pad_armed;
static NSMapTable<GCControllerElement *, NSNumber *> *nclr_pad_gestures;

static void nclr_pad_unbind(GCController *c) {
    NSCAssert(NSThread.isMainThread, @"Bind/unbind on main");
    if (c && c != nclr_pad_owner) return;
    nclr_pad_publish((NCLRPadSnapshot){0});
    [nclr_pad_timer invalidate];
    nclr_pad_timer = nil;
    nclr_pad_armed = NO;
    for (GCControllerElement *e in nclr_pad_gestures) {
        if (e.preferredSystemGestureState == GCSystemGestureStateDisabled)
            e.preferredSystemGestureState = [nclr_pad_gestures objectForKey:e].integerValue;
    }
    nclr_pad_gestures = nil;
    nclr_pad_owner = nil;
}

static void nclr_pad_poll(NSTimer *timer) {
    if (timer != nclr_pad_timer) return;
    GCExtendedGamepad *p = nclr_pad_owner.extendedGamepad;
    if (!p || UIApplication.sharedApplication.applicationState != UIApplicationStateActive) {
        nclr_pad_armed = NO;
        nclr_pad_publish((NCLRPadSnapshot){0});
        return;
    }
    GCControllerButtonInput *const b[] = {
        p.buttonA, p.buttonB, p.buttonX, p.buttonY, // Cross, Circle, Square, Triangle
        p.leftShoulder, p.rightShoulder, p.leftTrigger, p.rightTrigger,
        p.buttonOptions, p.buttonMenu, // Create/Share, Options on DualSense
        p.leftThumbstickButton, p.rightThumbstickButton,
        p.dpad.up, p.dpad.down, p.dpad.left, p.dpad.right
    };
    const uint32_t connected = UINT32_C(1) << 31;
    NCLRPadSnapshot s = {connected, {p.leftThumbstick.xAxis.value, p.leftThumbstick.yAxis.value,
        p.rightThumbstick.xAxis.value, p.rightThumbstick.yAxis.value,
        p.leftTrigger.value, p.rightTrigger.value}};
    for (unsigned i = 0; i < sizeof b / sizeof b[0]; ++i)
        if (b[i].isPressed) s.mask |= UINT32_C(1) << i;
    if (!nclr_pad_armed) {
        // Report presence, but never replay controls held across a rebind/resume.
        nclr_pad_armed = s.mask == connected && hypotf(s.axes[0], s.axes[1]) <= 0.16f &&
            hypotf(s.axes[2], s.axes[3]) <= 0.16f && s.axes[4] <= 0.05f && s.axes[5] <= 0.05f;
        s = (NCLRPadSnapshot){connected, {0}};
    }
    nclr_pad_publish(s);
}

static void nclr_pad_bind(GCController *c) {
    NSCAssert(NSThread.isMainThread, @"Bind/unbind on main");
    if (c && c == nclr_pad_owner) return;
    nclr_pad_unbind(nil);
    if (!c.extendedGamepad) return;
    nclr_pad_owner = c;
    nclr_pad_gestures = [NSMapTable strongToStrongObjectsMapTable];
    for (GCControllerElement *e in c.extendedGamepad.allButtons) {
        if (!e.isBoundToSystemGesture) continue;
        [nclr_pad_gestures setObject:@(e.preferredSystemGestureState) forKey:e];
        e.preferredSystemGestureState = GCSystemGestureStateDisabled;
    }
    nclr_pad_timer = [NSTimer timerWithTimeInterval:1.0 / 60.0 repeats:YES
        block:^(NSTimer *t) { nclr_pad_poll(t); }];
    [NSRunLoop.mainRunLoop addTimer:nclr_pad_timer forMode:NSRunLoopCommonModes];
    nclr_pad_poll(nclr_pad_timer);
}
