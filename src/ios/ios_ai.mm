#import <UIKit/UIKit.h>
#import <Foundation/Foundation.h>
#include "ios_ai.h"

static NSString *const kDefLang = @"ai.lang";

extern "C" void IosAiBotTargetName(char *pBuf, int Size)
{
	if(pBuf == nullptr || Size <= 0)
		return;
	pBuf[0] = 0;
	NSString *pName = [[NSUserDefaults standardUserDefaults] stringForKey:@"ai.bot.target"];
	if(pName.length == 0)
		return;
	[pName getCString:pBuf maxLength:(NSUInteger)Size encoding:NSUTF8StringEncoding];
}

extern "C" void IosAiSetBotTarget(const char *pName)
{
	NSString *pStr = pName != nullptr ? [NSString stringWithUTF8String:pName] : @"";
	if(pStr == nil)
		pStr = @"";
	[[NSUserDefaults standardUserDefaults] setObject:pStr forKey:@"ai.bot.target"];
}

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

extern "C" void IosAiSetFlag(int Flag, int Value)
{
	NSUserDefaults *pDefaults = [NSUserDefaults standardUserDefaults];
	NSString *pKey = nil;
	if(Flag == 7) pKey = @"ai.bot";
	else if(Flag == 8) pKey = @"ai.bot.main";
	else if(Flag == 9) pKey = @"ai.bot.gun";
	if(pKey != nil)
		[pDefaults setBool:Value != 0 forKey:pKey];
}

extern "C" int IosAiGetFlag(int Flag)
{
	NSUserDefaults *pDefaults = [NSUserDefaults standardUserDefaults];
	NSString *pKey = nil;
	if(Flag == 7) pKey = @"ai.bot";
	else if(Flag == 8) pKey = @"ai.bot.main";
	else if(Flag == 9) pKey = @"ai.bot.gun";
	if(pKey == nil)
		return 0;
	return [pDefaults boolForKey:pKey] ? 1 : 0;
}

extern "C" int IosAiGetInt(int Index)
{
	NSUserDefaults *pDefaults = [NSUserDefaults standardUserDefaults];
	if(Index == 1)
	{
		// Resolved language: 1 = Russian, 2 = English. 0 = auto by device language.
		NSInteger Value = [pDefaults integerForKey:kDefLang];
		if(Value == 1 || Value == 2)
			return (int)Value;
		NSString *pLang = [[NSLocale preferredLanguages] firstObject];
		return [pLang hasPrefix:@"ru"] ? 1 : 2;
	}
	if(Index == 2)
	{
		// Raw language choice: 0 = auto, 1 = Russian, 2 = English.
		NSInteger Value = [pDefaults integerForKey:kDefLang];
		if(Value < 0 || Value > 2)
			Value = 0;
		return (int)Value;
	}
	return 0;
}

extern "C" void IosAiSetInt(int Index, int Value)
{
	NSUserDefaults *pDefaults = [NSUserDefaults standardUserDefaults];
	if(Index == 1)
	{
		if(Value < 0 || Value > 2)
			Value = 0;
		[pDefaults setInteger:Value forKey:kDefLang];
	}
}
