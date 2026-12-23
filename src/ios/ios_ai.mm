#import <UIKit/UIKit.h>
#import <Foundation/Foundation.h>
#include "ios_ai.h"

extern "C" void IosAiAttach(void *pWindow)
{
	(void)pWindow;
}

// iOS 27 requires the UIScene lifecycle. SDL creates its own UIWindow in the
// app delegate; this scene delegate re-parents SDL's root view controller into
// a scene-backed window so the game shows up.
@interface DdnetSceneDelegate : UIResponder <UIWindowSceneDelegate>
@property(strong, nonatomic) UIWindow *window;
@end
@implementation DdnetSceneDelegate
- (void)scene:(UIScene *)scene willConnectToSession:(UISceneSession *)session options:(UISceneConnectionOptions *)pOptions
{
	if(![scene isKindOfClass:[UIWindowScene class]])
		return;
	UIWindow *pNew = [[UIWindow alloc] initWithWindowScene:(UIWindowScene *)scene];
	self.window = pNew;
	id<UIApplicationDelegate> pDelegate = [UIApplication sharedApplication].delegate;
	if([pDelegate respondsToSelector:NSSelectorFromString(@"window")])
	{
		UIWindow *pOld = (UIWindow *)[(NSObject *)pDelegate valueForKey:@"window"];
		if([pOld isKindOfClass:[UIWindow class]] && pOld.rootViewController != nil)
			pNew.rootViewController = pOld.rootViewController;
	}
	[pNew makeKeyAndVisible];
}
@end
