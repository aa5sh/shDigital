// SPDX-License-Identifier: GPL-3.0-or-later
// Keeps the iPad screen awake while a radio is connected: decoding and timed
// transmissions stop when iPadOS locks the screen.
#include "IosIdleTimer.hpp"
#import <UIKit/UIKit.h>

namespace shdigi::ios {
void setIdleTimerDisabled(bool disabled) {
  dispatch_async(dispatch_get_main_queue(), ^{
    [UIApplication sharedApplication].idleTimerDisabled = disabled ? YES : NO;
  });
}
} // namespace shdigi::ios
