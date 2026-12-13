// SPDX-License-Identifier: GPL-3.0-or-later
// iPadOS cannot write through Qt's save dialog (the picked location is
// security-scoped and QSaveFile writes a temporary sibling), so exports go
// through the share sheet instead.
#include "IosShare.hpp"
#import <UIKit/UIKit.h>

namespace shdigi::ios {
namespace {
UIViewController* topController() {
  UIWindow* window = nil;
  for (UIScene* scene in UIApplication.sharedApplication.connectedScenes) {
    if (![scene isKindOfClass:UIWindowScene.class]) continue;
    for (UIWindow* candidate in static_cast<UIWindowScene*>(scene).windows)
      if (candidate.isKeyWindow) { window = candidate; break; }
    if (window) break;
  }
  UIViewController* top = window.rootViewController;
  while (top.presentedViewController) top = top.presentedViewController;
  return top;
}
} // namespace

bool shareFile(const QString& path, QString& error) {
  @autoreleasepool {
    UIViewController* top = topController();
    if (!top) { error = QStringLiteral("No window to present the share sheet"); return false; }
    NSURL* url = [NSURL fileURLWithPath:path.toNSString()];
    auto* sheet = [[UIActivityViewController alloc] initWithActivityItems:@[url] applicationActivities:nil];
    // iPad presents the sheet as a popover, which needs an anchor.
    if (UIPopoverPresentationController* popover = sheet.popoverPresentationController) {
      popover.sourceView = top.view;
      popover.sourceRect = CGRectMake(CGRectGetMidX(top.view.bounds), CGRectGetMidY(top.view.bounds), 1, 1);
      popover.permittedArrowDirections = 0;
    }
    [top presentViewController:sheet animated:YES completion:nil];
    return true;
  }
}
} // namespace shdigi::ios
