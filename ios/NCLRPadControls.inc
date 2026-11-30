// Include at file scope in the ARC native manager only. Bind the selected
// controller on the main thread; unbind synchronously before engine teardown,
// on disconnect and on UIApplicationWillResignActiveNotification. Rebind after
// becoming active. nil unbinds unconditionally; stale disconnects are ignored.
#import <GameController/GameController.h>
#import <UIKit/UIKit.h>
#import <QuartzCore/QuartzCore.h>
#include <math.h>
#include <stdint.h>

extern void horizon_ios_hardware_key(uint16_t, int, int, uint8_t);
extern void horizon_ios_hardware_mouse_button(int, int);
extern void horizon_ios_add_motion(double, double);

static GCController *nclr_pad_owner;
static NSTimer *nclr_pad_timer;
static unsigned nclr_pad_down;
static BOOL nclr_pad_armed;
static CFTimeInterval nclr_pad_last;

// 0..4: W,S,A,D,Space (USB HID); 5..6: left and right mouse.
static void nclr_pad_apply(unsigned next) {
    static const uint16_t keys[] = {0x1a, 0x16, 0x04, 0x07, 0x2c};
    unsigned changed = nclr_pad_down ^ next;
    nclr_pad_down = next;
    for (unsigned i = 0; i < 7; ++i) {
        if (!(changed & (1u << i))) continue;
        int down = (next >> i) & 1u;
        if (i < 5) horizon_ios_hardware_key(keys[i], down, 0, 0);
        else horizon_ios_hardware_mouse_button((int)i - 5, down);
    }
}

static void nclr_pad_unbind(GCController *c) {
    NSCAssert(NSThread.isMainThread, @"Controller input requires the main thread");
    if (c && c != nclr_pad_owner) return;
    [nclr_pad_timer invalidate];
    nclr_pad_timer = nil;
    nclr_pad_owner = nil;
    nclr_pad_armed = NO;
    nclr_pad_apply(0);
}

static void nclr_pad_poll(NSTimer *timer) {
    if (timer != nclr_pad_timer) return;
    GCExtendedGamepad *p = nclr_pad_owner.extendedGamepad;
    if (!p || UIApplication.sharedApplication.applicationState != UIApplicationStateActive) {
        nclr_pad_armed = NO;
        nclr_pad_apply(0);
        return;
    }
    CFTimeInterval now = CACurrentMediaTime();
    double dt = fmin(1.0 / 30.0, now - nclr_pad_last);
    nclr_pad_last = now;
    float x = p.leftThumbstick.xAxis.value, y = p.leftThumbstick.yAxis.value;
    float axes[] = {y, -y, -x, x};
    unsigned next = 0;
    for (unsigned i = 0; i < 4; ++i) {
        float threshold = (nclr_pad_down & (1u << i)) ? 0.24f : 0.38f;
        if (axes[i] > threshold) next |= 1u << i;
    }
    if (p.buttonA.isPressed) next |= 1u << 4;       // Cross: jump
    if (p.rightTrigger.isPressed) next |= 1u << 5;  // R2: attack / mine
    if (p.leftTrigger.isPressed) next |= 1u << 6;   // L2: use / place
    double rx = p.rightThumbstick.xAxis.value, ry = p.rightThumbstick.yAxis.value;
    double radius = hypot(rx, ry);
    if (!nclr_pad_armed) {
        // Never replay a held trigger/stick when switching pads or resuming.
        nclr_pad_armed = next == 0 && radius <= 0.16;
        return;
    }
    nclr_pad_apply(next);
    if (radius > 0.16) {
        double gain = (fmin(radius, 1.0) - 0.16) / 0.84;
        double scale = gain * gain * 1000.0 * dt / radius;
        // Add camera deltas without changing the cursor, gyro, or mouse presence.
        horizon_ios_add_motion(rx * scale, -ry * scale);
    }
}

static void nclr_pad_bind(GCController *c) {
    NSCAssert(NSThread.isMainThread, @"Controller input requires the main thread");
    if (c && c == nclr_pad_owner) return;
    nclr_pad_unbind(nil);
    if (!c.extendedGamepad) return;
    nclr_pad_owner = c;
    nclr_pad_last = CACurrentMediaTime();
    nclr_pad_timer = [NSTimer timerWithTimeInterval:1.0 / 60.0 repeats:YES
                                              block:^(NSTimer *timer) { nclr_pad_poll(timer); }];
    [NSRunLoop.mainRunLoop addTimer:nclr_pad_timer forMode:NSRunLoopCommonModes];
    nclr_pad_poll(nclr_pad_timer);
}
