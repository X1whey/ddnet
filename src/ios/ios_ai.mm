#import <UIKit/UIKit.h>
#import <Foundation/Foundation.h>
#import <Speech/Speech.h>
#import <AVFoundation/AVFoundation.h>
#include "ios_ai.h"

#include <mutex>
#include <string>
#include <vector>

static std::mutex gCmdMutex;
static std::vector<std::string> gPendingCommands;

static void AiEnqueueCommand(NSString *pCmd)
{
	if(pCmd == nil || pCmd.length == 0)
		return;
	std::lock_guard<std::mutex> Lock(gCmdMutex);
	gPendingCommands.push_back(std::string(pCmd.UTF8String));
}

extern "C" void IosAiProcessCommands(void (*pExec)(const char *pCmd, void *pUser), void *pUser)
{
	std::vector<std::string> vCommands;
	{
		std::lock_guard<std::mutex> Lock(gCmdMutex);
		if(gPendingCommands.empty())
			return;
		vCommands.swap(gPendingCommands);
	}
	for(auto &Cmd : vCommands)
		pExec(Cmd.c_str(), pUser);
}

// ---------------------------------------------------------------------------
// Provider definitions (OpenAI-compatible endpoints)
// ---------------------------------------------------------------------------

static NSString *const kDefProvider = @"ai.provider";
static NSString *const kDefVoice = @"ai.voice";
static NSString *const kDefFabX = @"ai.fabx";
static NSString *const kDefFabY = @"ai.faby";
static NSString *const kDefFreeOnly = @"ai.freeonly";
static NSString *const kDefAvoidFreeze = @"ai.avoidfreeze";
static NSString *const kDefMainAvoidFreeze = @"ai.avoidfreeze.main";
static NSString *const kDefFastCommands = @"ai.fastcommands";
static NSString *const kDefLang = @"ai.lang";

static NSArray *AiProviders(void)
{
	return @[
		@{@"name": @"OpenRouter", @"base": @"https://openrouter.ai/api/v1", @"needsKey": @YES, @"freeOnly": @YES},
		@{@"name": @"Groq", @"base": @"https://api.groq.com/openai/v1", @"needsKey": @YES, @"freeOnly": @NO},
		@{@"name": @"Cerebras", @"base": @"https://api.cerebras.ai/v1", @"needsKey": @YES, @"freeOnly": @NO},
		@{@"name": @"Google Gemini", @"base": @"https://generativelanguage.googleapis.com/v1beta/openai", @"needsKey": @YES, @"freeOnly": @NO},
		@{@"name": @"Mistral", @"base": @"https://api.mistral.ai/v1", @"needsKey": @YES, @"freeOnly": @NO},
		@{@"name": @"DeepSeek", @"base": @"https://api.deepseek.com/v1", @"needsKey": @YES, @"freeOnly": @NO},
		@{@"name": @"Custom", @"base": @"", @"needsKey": @NO, @"freeOnly": @NO},
	];
}

static NSDictionary *AiProviderNamed(NSString *pName)
{
	for(NSDictionary *p in AiProviders())
		if([p[@"name"] isEqualToString:pName])
			return p;
	return AiProviders().firstObject;
}

static NSString *AiProviderDefaultBase(NSString *pName)
{
	return AiProviderNamed(pName)[@"base"];
}

static NSString *AiTrim(NSString *pStr)
{
	return [(pStr ?: @"") stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
}

static NSString *AiBaseUrl(NSString *pBase)
{
	NSString *p = AiTrim(pBase);
	while([p hasSuffix:@"/"])
		p = [p substringToIndex:p.length - 1];
	if([p hasSuffix:@"/chat/completions"])
		p = [p substringToIndex:p.length - 17];
	else if([p hasSuffix:@"/models"])
		p = [p substringToIndex:p.length - 7];
	return p;
}

@interface AiOverlay : UIView <UITableViewDataSource, UITableViewDelegate, UITextFieldDelegate, SFSpeechRecognizerDelegate>
@property(nonatomic, weak) UIWindow *aiWindow;
@property(nonatomic, strong) UIButton *fab;
@property(nonatomic, assign) BOOL fabPlaced;

@property(nonatomic, strong) UIView *panel;
@property(nonatomic, strong) UISegmentedControl *tabs;
@property(nonatomic, strong) UIView *chatPage;
@property(nonatomic, strong) UIView *settingsPage;
@property(nonatomic, strong) UITextView *chatLog;
@property(nonatomic, strong) UITextField *inputField;
@property(nonatomic, strong) UIButton *micBtn;
@property(nonatomic, strong) UITableView *settingsTable;

@property(nonatomic, strong) NSMutableArray *messages;
@property(nonatomic, strong) NSArray *modelIds;
@property(nonatomic, strong) NSArray *allModelIds;
@property(nonatomic, strong) NSString *modelStatus;
@property(nonatomic, assign) BOOL loadingModels;
@property(nonatomic, strong) NSMutableDictionary *modelsCache;

@property(nonatomic, strong) SFSpeechRecognizer *recognizer;
@property(nonatomic, strong) AVAudioEngine *audioEngine;
@property(nonatomic, strong) SFSpeechAudioBufferRecognitionRequest *speechRequest;
@property(nonatomic, strong) SFSpeechRecognitionTask *speechTask;
@property(nonatomic, assign) BOOL listening;
@property(nonatomic, strong) AVSpeechSynthesizer *speaker;
@property(nonatomic, assign) CGFloat keyboardHeight;
@property(nonatomic, weak) UITextField *activeField;
@end

@implementation AiOverlay

- (instancetype)initWithFrame:(CGRect)frame
{
	self = [super initWithFrame:frame];
	if(self == nil)
		return nil;
	self.backgroundColor = [UIColor clearColor];
	self.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
	[[NSUserDefaults standardUserDefaults] registerDefaults:@{kDefFreeOnly: @YES, kDefAvoidFreeze: @NO, kDefMainAvoidFreeze: @NO, kDefFastCommands: @YES, @"ai.avoid.hook": @YES, @"ai.avoid.lasers": @YES, @"ai.bot": @NO, @"ai.bot.main": @NO, @"ai.bot.gun": @NO, @"ai.bot.target": @"", kDefLang: @0}];
	self.messages = [NSMutableArray array];
	self.modelsCache = [NSMutableDictionary dictionary];
	self.modelIds = @[];
	self.modelStatus = @"";
	self.speaker = [[AVSpeechSynthesizer alloc] init];
	[self buildFab];
	[[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(onKeyboard:) name:UIKeyboardWillShowNotification object:nil];
	[[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(onKeyboard:) name:UIKeyboardWillHideNotification object:nil];
	return self;
}

- (UIView *)hitTest:(CGPoint)point withEvent:(UIEvent *)event
{
	UIView *pView = [super hitTest:point withEvent:event];
	return pView == self ? nil : pView;
}

// ------------------------------ floating button ---------------------------

- (void)buildFab
{
	self.fab = [UIButton buttonWithType:UIButtonTypeCustom];
	self.fab.frame = CGRectMake(0, 0, 48, 48);
	self.fab.backgroundColor = [UIColor colorWithRed:0.0 green:0.478 blue:1.0 alpha:0.92];
	self.fab.layer.cornerRadius = 24.0;
	self.fab.layer.borderWidth = 1.5;
	self.fab.layer.borderColor = [UIColor colorWithWhite:1.0 alpha:0.8].CGColor;
	self.fab.layer.shadowColor = [UIColor blackColor].CGColor;
	self.fab.layer.shadowOpacity = 0.4;
	self.fab.layer.shadowRadius = 4.0;
	self.fab.layer.shadowOffset = CGSizeMake(0, 2);
	self.fab.titleLabel.font = [UIFont boldSystemFontOfSize:16];
	[self.fab setTitle:@"AI" forState:UIControlStateNormal];
	[self.fab setTitleColor:[UIColor whiteColor] forState:UIControlStateNormal];
	[self.fab addTarget:self action:@selector(onFabTap) forControlEvents:UIControlEventTouchUpInside];
	UIPanGestureRecognizer *pPan = [[UIPanGestureRecognizer alloc] initWithTarget:self action:@selector(onFabPan:)];
	[self.fab addGestureRecognizer:pPan];
	[self addSubview:self.fab];
}

- (void)onFabPan:(UIPanGestureRecognizer *)pPan
{
	CGPoint t = [pPan translationInView:self];
	CGPoint c = self.fab.center;
	c.x += t.x;
	c.y += t.y;
	[self clampFabCenter:&c];
	self.fab.center = c;
	[pPan setTranslation:CGPointZero inView:self];
	if(pPan.state == UIGestureRecognizerStateEnded || pPan.state == UIGestureRecognizerStateCancelled)
	{
		NSUserDefaults *d = [NSUserDefaults standardUserDefaults];
		[d setDouble:c.x forKey:kDefFabX];
		[d setDouble:c.y forKey:kDefFabY];
		self.fabPlaced = YES;
	}
}

- (void)clampFabCenter:(CGPoint *)pC
{
	CGFloat hw = 24.0;
	CGFloat MaxX = self.bounds.size.width - hw;
	CGFloat MaxY = self.bounds.size.height - hw;
	if(MaxX < hw)
		MaxX = hw;
	if(MaxY < hw)
		MaxY = hw;
	pC->x = MIN(MAX(pC->x, hw), MaxX);
	pC->y = MIN(MAX(pC->y, hw), MaxY);
}

- (void)openPanelProgrammatically
{
	if(self.panel == nil)
		[self buildPanel];
	self.panel.hidden = NO;
	[self bringSubviewToFront:self.panel];
	[self bringSubviewToFront:self.fab];
	[self reloadSettings];
}

- (void)onFabTap
{
	if(self.panel == nil)
		[self buildPanel];
	self.panel.hidden = !self.panel.hidden;
	if(!self.panel.hidden)
	{
		[self bringSubviewToFront:self.panel];
		[self bringSubviewToFront:self.fab];
		[self reloadSettings];
	}
	else
	{
		[self endEditing:YES];
	}
}

// ---------------------------------- panel ---------------------------------

- (void)buildPanel
{
	self.panel = [[UIView alloc] initWithFrame:CGRectZero];
	self.panel.backgroundColor = [UIColor colorWithWhite:0.07 alpha:0.97];
	self.panel.layer.cornerRadius = 16.0;
	self.panel.layer.borderWidth = 1.0;
	self.panel.layer.borderColor = [UIColor colorWithWhite:1.0 alpha:0.16].CGColor;
	self.panel.clipsToBounds = YES;
	[self addSubview:self.panel];
	[self bringSubviewToFront:self.fab];

	UILabel *pTitle = [[UILabel alloc] init];
	pTitle.text = @"ИИ";
	pTitle.font = [UIFont boldSystemFontOfSize:18];
	pTitle.textColor = [UIColor whiteColor];
	pTitle.tag = 1;
	[self.panel addSubview:pTitle];

	UIButton *pClose = [UIButton buttonWithType:UIButtonTypeCustom];
	[pClose setTitle:@"×" forState:UIControlStateNormal];
	[pClose setTitleColor:[UIColor whiteColor] forState:UIControlStateNormal];
	pClose.titleLabel.font = [UIFont systemFontOfSize:26];
	pClose.tag = 2;
	[pClose addTarget:self action:@selector(onCloseTap) forControlEvents:UIControlEventTouchUpInside];
	[self.panel addSubview:pClose];

	self.tabs = [[UISegmentedControl alloc] initWithItems:@[@"Чат", @"Настройки"]];
	self.tabs.selectedSegmentIndex = 0;
	self.tabs.backgroundColor = [UIColor colorWithWhite:1.0 alpha:0.08];
	self.tabs.selectedSegmentTintColor = [UIColor colorWithRed:0.0 green:0.478 blue:1.0 alpha:1.0];
	[self.tabs setTitleTextAttributes:@{NSForegroundColorAttributeName: [UIColor whiteColor]} forState:UIControlStateNormal];
	[self.tabs setTitleTextAttributes:@{NSForegroundColorAttributeName: [UIColor whiteColor]} forState:UIControlStateSelected];
	self.tabs.tag = 3;
	[self.tabs addTarget:self action:@selector(onTabChanged) forControlEvents:UIControlEventValueChanged];
	[self.panel addSubview:self.tabs];

	[self buildChatPage];
	[self buildSettingsPage];
	[self onTabChanged];
	[self setNeedsLayout];
	[self layoutIfNeeded];
}

- (void)onCloseTap
{
	self.panel.hidden = YES;
	self.activeField = nil;
	self.keyboardHeight = 0.0;
	[self endEditing:YES];
	[self setNeedsLayout];
}

- (void)onTabChanged
{
	BOOL Chat = self.tabs.selectedSegmentIndex == 0;
	self.chatPage.hidden = !Chat;
	self.settingsPage.hidden = Chat;
	[self endEditing:YES];
	if(!Chat)
		[self reloadSettings];
}

- (void)buildChatPage
{
	self.chatPage = [[UIView alloc] initWithFrame:CGRectZero];
	self.chatPage.tag = 10;
	[self.panel addSubview:self.chatPage];

	self.chatLog = [[UITextView alloc] initWithFrame:CGRectZero];
	self.chatLog.editable = NO;
	self.chatLog.selectable = YES;
	self.chatLog.backgroundColor = [UIColor colorWithWhite:1.0 alpha:0.05];
	self.chatLog.textColor = [UIColor whiteColor];
	self.chatLog.font = [UIFont systemFontOfSize:13];
	self.chatLog.layer.cornerRadius = 10.0;
	self.chatLog.textContainerInset = UIEdgeInsetsMake(8, 6, 8, 6);
	self.chatLog.tag = 11;
	[self.chatPage addSubview:self.chatLog];

	self.inputField = [[UITextField alloc] initWithFrame:CGRectZero];
	self.inputField.backgroundColor = [UIColor colorWithWhite:1.0 alpha:0.12];
	self.inputField.textColor = [UIColor whiteColor];
	self.inputField.tintColor = [UIColor whiteColor];
	self.inputField.font = [UIFont systemFontOfSize:14];
	self.inputField.attributedPlaceholder = [[NSAttributedString alloc] initWithString:@"Напиши или скажи..." attributes:@{NSForegroundColorAttributeName: [UIColor colorWithWhite:1.0 alpha:0.45]}];
	self.inputField.returnKeyType = UIReturnKeySend;
	self.inputField.delegate = self;
	self.inputField.layer.cornerRadius = 8.0;
	self.inputField.leftView = [[UIView alloc] initWithFrame:CGRectMake(0, 0, 8, 1)];
	self.inputField.leftViewMode = UITextFieldViewModeAlways;
	self.inputField.tag = 12;
	[self.chatPage addSubview:self.inputField];

	UIButton *pSend = [UIButton buttonWithType:UIButtonTypeSystem];
	pSend.backgroundColor = [UIColor colorWithRed:0.0 green:0.478 blue:1.0 alpha:1.0];
	[pSend setTitle:@"➤" forState:UIControlStateNormal];
	[pSend setTitleColor:[UIColor whiteColor] forState:UIControlStateNormal];
	pSend.layer.cornerRadius = 22.0;
	pSend.tag = 13;
	[pSend addTarget:self action:@selector(onSendTap) forControlEvents:UIControlEventTouchUpInside];
	[self.chatPage addSubview:pSend];

	self.micBtn = [UIButton buttonWithType:UIButtonTypeCustom];
	self.micBtn.backgroundColor = [UIColor colorWithWhite:1.0 alpha:0.12];
	[self.micBtn setTitle:@"🎤" forState:UIControlStateNormal];
	self.micBtn.layer.cornerRadius = 22.0;
	self.micBtn.tag = 14;
	[self.micBtn addTarget:self action:@selector(onMicTap) forControlEvents:UIControlEventTouchUpInside];
	[self.chatPage addSubview:self.micBtn];

	[self appendChatLine:@"ИИ готов. Напиши сообщение или нажми 🎤."];
}

- (void)buildSettingsPage
{
	self.settingsPage = [[UIView alloc] initWithFrame:CGRectZero];
	self.settingsPage.tag = 20;
	self.settingsPage.hidden = YES;
	[self.panel addSubview:self.settingsPage];

	self.settingsTable = [[UITableView alloc] initWithFrame:CGRectZero style:UITableViewStyleInsetGrouped];
	self.settingsTable.backgroundColor = [UIColor clearColor];
	self.settingsTable.dataSource = self;
	self.settingsTable.delegate = self;
	self.settingsTable.keyboardDismissMode = UIScrollViewKeyboardDismissModeOnDrag;
	if(@available(iOS 13.0, *))
		self.settingsTable.backgroundColor = [UIColor clearColor];
	self.settingsTable.tag = 21;
	[self.settingsPage addSubview:self.settingsTable];
}

- (void)layoutSubviews
{
	[super layoutSubviews];
	CGFloat W = self.bounds.size.width;
	CGFloat H = self.bounds.size.height;
	if(W <= 0 || H <= 0)
		return;

	if(!self.fabPlaced)
	{
		NSUserDefaults *d = [NSUserDefaults standardUserDefaults];
		double sx = [d doubleForKey:kDefFabX];
		double sy = [d doubleForKey:kDefFabY];
		if(sx > 0 && sy > 0)
		{
			self.fab.center = CGPointMake(sx, sy);
			self.fabPlaced = YES;
		}
		else
		{
			self.fab.center = CGPointMake(W - 40.0, 40.0);
		}
	}
	CGPoint c = self.fab.center;
	[self clampFabCenter:&c];
	self.fab.center = c;

	if(self.panel != nil)
	{
		CGFloat UsableH = H - self.keyboardHeight - 12.0;
		if(UsableH < 200.0)
			UsableH = 200.0;
		CGFloat PW = MIN(430.0, W - 44.0);
		if(PW < 240.0)
			PW = MAX(200.0, W - 16.0);
		CGFloat PH = MIN(UsableH, 560.0);
		CGFloat PX = 12.0;
		CGFloat PY = MAX(8.0, (UsableH + 12.0 - PH) / 2.0);
		self.panel.frame = CGRectMake(PX, PY, PW, PH);

		CGFloat TitleH = 34.0;
		[(UIView *)[self.panel viewWithTag:1] setFrame:CGRectMake(14, 8, 60, TitleH)];
		[(UIView *)[self.panel viewWithTag:2] setFrame:CGRectMake(PW - 44, 4, 40, 40)];
		self.tabs.frame = CGRectMake(12, 46, PW - 24, 32);
		UILabel *pTitle = (UILabel *)[self.panel viewWithTag:1];
		pTitle.font = [UIFont boldSystemFontOfSize:18];

		CGFloat CY = 86.0;
		CGFloat CH = PH - CY - 10.0;
		self.chatPage.frame = CGRectMake(0, CY, PW, CH);
		self.settingsPage.frame = CGRectMake(0, CY, PW, CH);

		CGFloat RowH = 44.0;
		self.chatLog.frame = CGRectMake(10, 0, PW - 20, CH - RowH - 6);
		self.inputField.frame = CGRectMake(10, CH - RowH, PW - 20 - 44 - 44 - 8, RowH);
		[(UIView *)[self.chatPage viewWithTag:13] setFrame:CGRectMake(PW - 10 - 44, CH - RowH, 44, RowH)];
		self.micBtn.frame = CGRectMake(PW - 10 - 44 - 44 - 6, CH - RowH, 44, RowH);
		self.settingsTable.frame = CGRectMake(0, 0, PW, CH);
		self.settingsTable.contentInset = UIEdgeInsetsMake(0, 0, 12, 0);
		[self scrollChatToBottom];
	}
}

- (void)onKeyboard:(NSNotification *)pNote
{
	if(self.panel == nil || self.panel.hidden)
	{
		self.keyboardHeight = 0.0;
		return;
	}
	if(pNote.name == UIKeyboardWillHideNotification)
	{
		self.keyboardHeight = 0.0;
	}
	else
	{
		CGRect kbd = [self convertRect:[pNote.userInfo[UIKeyboardFrameEndUserInfoKey] CGRectValue] fromView:nil];
		CGFloat Overlap = self.bounds.size.height - CGRectGetMinY(kbd);
		self.keyboardHeight = Overlap > 0 ? Overlap : 0.0;
	}
	[UIView animateWithDuration:0.2 animations:^{
		[self layoutSubviews];
	}];
}

// --------------------------------- chat -----------------------------------

- (void)appendChatLine:(NSString *)pLine
{
	NSString *pOld = self.chatLog.text ?: @"";
	NSString *pNew = pOld.length ? [NSString stringWithFormat:@"%@\n\n%@", pOld, pLine] : pLine;
	self.chatLog.text = pNew;
	[self scrollChatToBottom];
}

- (void)scrollChatToBottom
{
	if(self.chatLog.text.length == 0)
		return;
	NSRange r = NSMakeRange(self.chatLog.text.length - 1, 1);
	[self.chatLog scrollRangeToVisible:r];
}

- (BOOL)textFieldShouldReturn:(UITextField *)pField
{
	if(pField != self.inputField)
	{
		[pField resignFirstResponder];
		return YES;
	}
	[self sendCurrentInput];
	return YES;
}

- (void)onSendTap
{
	[self sendCurrentInput];
}

- (void)sendCurrentInput
{
	NSString *pText = [self.inputField.text stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
	if(pText.length == 0)
		return;
	self.inputField.text = @"";
	[self sendUserText:pText];
}

- (void)sendUserText:(NSString *)pText
{
	[self appendChatLine:[NSString stringWithFormat:@"Ты: %@", pText]];
	if(IosAiFastCommands() && [self tryLocalCommand:pText])
		return;
	[self.messages addObject:@{@"role": @"user", @"content": pText}];
	[self askAi];
}

- (BOOL)tryLocalCommand:(NSString *)pText
{
	NSString *pLow = [[pText lowercaseString] stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
	NSString *pCmd = nil;
	NSString *pReply = nil;
	if([pLow containsString:@"убери дамми"] || [pLow containsString:@"отключи дамми"] || [pLow containsString:@"remove dummy"] || [pLow containsString:@"dummy_disconnect"])
	{
		pCmd = @"dummy_disconnect";
		pReply = @"убираю дамми";
	}
	else if([pLow containsString:@"подключи дамми"] || [pLow containsString:@"connect dummy"] || [pLow containsString:@"dummy_connect"])
	{
		pCmd = @"dummy_connect";
		pReply = @"подключаю дамми";
	}
	else if([pLow containsString:@"управляй дамми"] || [pLow containsString:@"переключи дамми"] || [pLow containsString:@"toggle dummy"])
	{
		pCmd = @"toggle cl_dummy";
		pReply = @"переключаю управление дамми";
	}
	else if([pLow hasPrefix:@"напиши в чат "] || [pLow hasPrefix:@"скажи в чат "])
	{
		NSUInteger Skip = [pLow hasPrefix:@"напиши в чат "] ? 13 : 12;
		NSString *pRest = [pText substringFromIndex:Skip];
		pCmd = [NSString stringWithFormat:@"say %@", pRest];
		pReply = [NSString stringWithFormat:@"пишу в чат: %@", pRest];
	}
	else if([pLow hasPrefix:@"say "] || [pLow hasPrefix:@"скажи "])
	{
		NSUInteger Skip = [pLow hasPrefix:@"say "] ? 4 : 6;
		NSString *pRest = [pText substringFromIndex:Skip];
		pCmd = [NSString stringWithFormat:@"say %@", pRest];
		pReply = [NSString stringWithFormat:@"пишу в чат: %@", pRest];
	}
	else if([pLow isEqualToString:@"пауза"] || [pLow isEqualToString:@"pause"])
	{
		pCmd = @"pause";
		pReply = @"ставлю паузу";
	}
	else if([pLow isEqualToString:@"убей себя"] || [pLow isEqualToString:@"kill"])
	{
		pCmd = @"kill";
		pReply = @"убиваю";
	}
	else if([pLow isEqualToString:@"рестарт"] || [pLow isEqualToString:@"перезапусти"] || [pLow isEqualToString:@"reconnect"])
	{
		pCmd = @"reconnect";
		pReply = @"переподключаюсь";
	}
	else if([pLow isEqualToString:@"отключись"] || [pLow isEqualToString:@"disconnect"])
	{
		pCmd = @"disconnect";
		pReply = @"отключаюсь от сервера";
	}
	else if([pLow isEqualToString:@"бот"] || [pLow isEqualToString:@"бот статус"] || [pLow isEqualToString:@"цели"] || [pLow isEqualToString:@"цель"] || [pLow isEqualToString:@"bot"] || [pLow isEqualToString:@"bot status"] || [pLow isEqualToString:@"targets"])
	{
		NSUserDefaults *pDef = [NSUserDefaults standardUserDefaults];
		NSString *pList = [pDef stringForKey:@"ai.bot.target"] ?: @"";
		NSString *pShow = pList.length > 0 ? pList : @"не заданы";
		NSString *pMsg = [NSString stringWithFormat:@"ИИ: бот основной — %@, бот дама — %@, цели: %@, добивать оружием — %@", [pDef boolForKey:@"ai.bot.main"] ? @"вкл" : @"выкл", [pDef boolForKey:@"ai.bot"] ? @"вкл" : @"выкл", pShow, [pDef boolForKey:@"ai.bot.gun"] ? @"вкл" : @"выкл"];
		[self appendChatLine:pMsg];
		return YES;
	}
	else if([pLow isEqualToString:@"бот выкл"] || [pLow isEqualToString:@"выключи бота"] || [pLow isEqualToString:@"bot off"] || [pLow isEqualToString:@"отключи бота"])
	{
		NSUserDefaults *pDef = [NSUserDefaults standardUserDefaults];
		[pDef setBool:NO forKey:@"ai.bot"];
		[pDef setBool:NO forKey:@"ai.bot.main"];
		[self appendChatLine:@"ИИ: бот выключен"];
		return YES;
	}
	else if([pLow isEqualToString:@"бот вкл"] || [pLow isEqualToString:@"включи бота"] || [pLow isEqualToString:@"bot on"])
	{
		NSUserDefaults *pDef = [NSUserDefaults standardUserDefaults];
		[pDef setBool:YES forKey:@"ai.bot.main"];
		NSString *pList = [pDef stringForKey:@"ai.bot.target"] ?: @"";
		[self appendChatLine:pList.length > 0 ? [NSString stringWithFormat:@"ИИ: бот включён (основной), цели: %@", pList] : @"ИИ: бот включён (основной), но цели не заданы: напиши «цель ник» или «цель все»"];
		return YES;
	}
	else if([pLow isEqualToString:@"бот дама вкл"] || [pLow isEqualToString:@"бот дама выкл"] || [pLow isEqualToString:@"бот основной вкл"] || [pLow isEqualToString:@"бот основной выкл"] || [pLow isEqualToString:@"bot dummy on"] || [pLow isEqualToString:@"bot dummy off"] || [pLow isEqualToString:@"bot main on"] || [pLow isEqualToString:@"bot main off"])
	{
		NSUserDefaults *pDef = [NSUserDefaults standardUserDefaults];
		BOOL bMain = [pLow containsString:@"основной"] || [pLow containsString:@"main"];
		BOOL bOn = [pLow hasSuffix:@" вкл"] || [pLow hasSuffix:@" on"];
		[pDef setBool:bOn forKey:bMain ? @"ai.bot.main" : @"ai.bot"];
		[self appendChatLine:[NSString stringWithFormat:@"ИИ: бот %@ — %@", bMain ? @"основной" : @"дама", bOn ? @"вкл" : @"выкл"]];
		return YES;
	}
	else if([pLow isEqualToString:@"оружие вкл"] || [pLow isEqualToString:@"оружие выкл"] || [pLow isEqualToString:@"gun on"] || [pLow isEqualToString:@"gun off"])
	{
		NSUserDefaults *pDef = [NSUserDefaults standardUserDefaults];
		BOOL bOn = [pLow hasSuffix:@"вкл"] || [pLow hasSuffix:@"on"];
		[pDef setBool:bOn forKey:@"ai.bot.gun"];
		[self appendChatLine:[NSString stringWithFormat:@"ИИ: добивать оружием (дробовик, граната, лазер) — %@", bOn ? @"вкл" : @"выкл"]];
		return YES;
	}
	else if([pLow hasPrefix:@"цель "] || [pLow hasPrefix:@"target "] || [pLow hasPrefix:@"бот "] || [pLow hasPrefix:@"bot "])
	{
		NSUInteger Skip = 5;
		if([pLow hasPrefix:@"цель "]) Skip = 5;
		else if([pLow hasPrefix:@"target "]) Skip = 7;
		else if([pLow hasPrefix:@"бот "]) Skip = 4;
		else if([pLow hasPrefix:@"bot "]) Skip = 4;
		NSString *pRest = [[pText substringFromIndex:Skip] stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
		if([pRest.lowercaseString isEqualToString:@"все"] || [pRest.lowercaseString isEqualToString:@"all"] || [pRest.lowercaseString isEqualToString:@"любой"] || [pRest.lowercaseString isEqualToString:@"any"])
			pRest = @"";
		IosAiSetBotTarget(pRest.length > 0 ? pRest.UTF8String : "all");
		NSUserDefaults *pDef = [NSUserDefaults standardUserDefaults];
		BOOL bMain = [pDef boolForKey:@"ai.bot.main"];
		BOOL bDummy = [pDef boolForKey:@"ai.bot"];
		if(!bMain && !bDummy)
		{
			bMain = YES;
			[pDef setBool:YES forKey:@"ai.bot.main"];
		}
		NSString *pList = [pDef stringForKey:@"ai.bot.target"] ?: @"";
		[self appendChatLine:[NSString stringWithFormat:@"ИИ: цели бота — %@. бот основной — %@, бот дама — %@. ещё: «бот вкл/выкл», «бот основной вкл/выкл», «бот дама вкл/выкл», «оружие вкл/выкл», «бот статус»", pList, bMain ? @"вкл" : @"выкл", bDummy ? @"вкл" : @"выкл"]];
		if([[NSUserDefaults standardUserDefaults] boolForKey:kDefVoice])
		{
			AVSpeechUtterance *pU = [AVSpeechUtterance speechUtteranceWithString:[NSString stringWithFormat:@"Цель бота: %@", pList]];
			pU.voice = [AVSpeechSynthesisVoice voiceWithLanguage:@"ru-RU"];
			pU.rate = 0.5;
			[self.speaker speakUtterance:pU];
		}
		return YES;
	}
	else if([pLow isEqualToString:@"флай"] || [pLow isEqualToString:@"fly"])
	{
		[self appendChatLine:@"ИИ: флая в дднет нет, такого действия пока нет"];
		return YES;
	}
	if(pCmd == nil)
		return NO;
	AiEnqueueCommand(pCmd);
	[self appendChatLine:[NSString stringWithFormat:@"⚙ %@", pCmd]];
	if(pReply.length > 0)
		[self appendChatLine:[NSString stringWithFormat:@"ИИ: %@", pReply]];
	if([[NSUserDefaults standardUserDefaults] boolForKey:kDefVoice] && pReply.length > 0)
	{
		AVSpeechUtterance *pU = [AVSpeechUtterance speechUtteranceWithString:pReply];
		pU.voice = [AVSpeechSynthesisVoice voiceWithLanguage:@"ru-RU"];
		pU.rate = 0.5;
		[self.speaker speakUtterance:pU];
	}
	return YES;
}

- (NSString *)configDirFile
{
	const char *pH = getenv("HOME");
	if(pH == nullptr)
		return nil;
	return [NSString stringWithFormat:@"%s/Documents/settings_ddnet.cfg", pH];
}

- (NSString *)buildSystemPrompt
{
	NSMutableString *pPrompt = [NSMutableString string];
	[pPrompt appendString:@"Ты — помощник внутри игры DDNet на iPhone. Отвечай коротко, по-русски."];
	[pPrompt appendString:@" Если игрок просит что-то сделать в игре (убрать дамми, написать в чат, переключить бинд или настройку, поставить на паузу, сменить сервер), выполни это командами консоли DDNet."];
	[pPrompt appendString:@" Чтобы выполнить действие, напиши отдельной строкой: CMD: <команда>. Можно несколько строк CMD."];
	[pPrompt appendString:@" Других команд и shell не используй."];
	[pPrompt appendString:@" Полезные команды: say <текст>, dummy_disconnect, dummy_connect, toggle cl_dummy, kill, pause, spectate <id>, disconnect, reconnect, bind <клавиша> \"<команда>\", unbind <клавиша>, toggle <настройка>, exec <файл>."];
	[pPrompt appendString:@" Бот и уклонение (эти фразы понимаются сразу, без CMD): «бот статус», «бот вкл», «бот выкл», «бот основной вкл/выкл», «бот дама вкл/выкл», «цель ник» или «цель ник1, ник2», «цель все», «оружие вкл/выкл» (добивать дробовиком, гранатой, лазером). «цель» задаёт ники, которых бот атакует, и включает бота."];
	NSString *pCfg = [self configDirFile];
	if(pCfg != nil)
	{
		NSString *pData = [NSString stringWithContentsOfFile:pCfg encoding:NSUTF8StringEncoding error:nil];
		if(pData != nil)
		{
			NSMutableArray *pBinds = [NSMutableArray array];
			NSUInteger Total = 0;
			for(NSString *pLine in [pData componentsSeparatedByString:@"\n"])
			{
				NSString *pT = [pLine stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
				if([pT hasPrefix:@"bind "])
				{
					[pBinds addObject:pT];
					Total += pT.length + 1;
					if(Total > 3000 || pBinds.count >= 120)
						break;
				}
			}
			if(pBinds.count > 0)
			{
				[pPrompt appendString:@"\nБинды игрока (settings_ddnet.cfg):\n"];
				[pPrompt appendString:[pBinds componentsJoinedByString:@"\n"]];
			}
		}
	}
	return pPrompt;
}

- (NSString *)currentProvider
{
	NSString *pName = [[NSUserDefaults standardUserDefaults] stringForKey:kDefProvider];
	return pName.length ? pName : @"OpenRouter";
}

- (NSString *)defaultsKey:(NSString *)pPrefix provider:(NSString *)pProvider
{
	return [NSString stringWithFormat:@"%@.%@", pPrefix, pProvider];
}

- (NSString *)baseUrlForProvider:(NSString *)pProvider
{
	NSUserDefaults *d = [NSUserDefaults standardUserDefaults];
	NSString *pOver = [d stringForKey:[self defaultsKey:@"ai.base" provider:pProvider]];
	if(pOver != nil && AiBaseUrl(pOver).length > 0)
		return AiBaseUrl(pOver);
	return AiProviderDefaultBase(pProvider);
}

- (NSString *)keyForProvider:(NSString *)pProvider
{
	NSString *pKey = [[NSUserDefaults standardUserDefaults] stringForKey:[self defaultsKey:@"ai.key" provider:pProvider]];
	return AiTrim(pKey);
}

- (NSString *)modelForProvider:(NSString *)pProvider
{
	NSString *pModel = [[NSUserDefaults standardUserDefaults] stringForKey:[self defaultsKey:@"ai.model" provider:pProvider]];
	return pModel ?: @"";
}

- (void)askAi
{
	NSString *pProvider = [self currentProvider];
	NSString *pBase = [self baseUrlForProvider:pProvider];
	NSString *pKey = [self keyForProvider:pProvider];
	NSString *pModel = [self modelForProvider:pProvider];
	if(pBase.length == 0)
	{
		[self appendChatLine:@"Открой «Настройки», выбери провайдера и адрес API."];
		return;
	}
	if(pModel.length == 0)
	{
		pModel = self.modelIds.count > 0 ? self.modelIds.firstObject : @"";
		[[NSUserDefaults standardUserDefaults] setObject:pModel forKey:[self defaultsKey:@"ai.model" provider:pProvider]];
	}
	if(pModel.length == 0)
	{
		[self appendChatLine:@"Не выбрана модель. Открой «Настройки», нажми «Обновить список моделей» и выбери модель."];
		return;
	}
	NSMutableArray *pMsgs = [NSMutableArray array];
	[pMsgs addObject:@{@"role": @"system", @"content": [self buildSystemPrompt]}];
	NSUInteger Start = 0;
	if(self.messages.count > 12)
		Start = self.messages.count - 12;
	for(NSUInteger i = Start; i < self.messages.count; i++)
		[pMsgs addObject:self.messages[i]];

	NSDictionary *pBody = @{@"model": pModel, @"messages": pMsgs, @"temperature": @0.4, @"stream": @NO};
	if([AiProviderNamed(pProvider)[@"needsKey"] boolValue] && pKey.length == 0)
	{
		[self appendChatLine:@"Вставь API ключ в «Настройки» → «Ключ и адрес API»."];
		return;
	}
	NSString *pUrl = [pBase stringByAppendingString:@"/chat/completions"];
	NSMutableURLRequest *pReq = [NSMutableURLRequest requestWithURL:[NSURL URLWithString:pUrl]];
	pReq.HTTPMethod = @"POST";
	pReq.timeoutInterval = 60.0;
	[pReq setValue:@"application/json" forHTTPHeaderField:@"Content-Type"];
	if(pKey.length > 0)
		[pReq setValue:[NSString stringWithFormat:@"Bearer %@", pKey] forHTTPHeaderField:@"Authorization"];
	pReq.HTTPBody = [NSJSONSerialization dataWithJSONObject:pBody options:0 error:nil];
	[self appendChatLine:@"ИИ думает..."];

	__weak __typeof__(self) weakSelf = self;
	[[[NSURLSession sharedSession] dataTaskWithRequest:pReq completionHandler:^(NSData *pData, NSURLResponse *pResp, NSError *pErr) {
		__strong __typeof__(weakSelf) strongSelf = weakSelf;
		if(strongSelf == nil)
			return;
		NSString *pReply = nil;
		NSString *pErrMsg = nil;
		if(pErr != nil)
		{
			pErrMsg = pErr.localizedDescription;
		}
		else if(pData != nil)
		{
			id pJson = [NSJSONSerialization JSONObjectWithData:pData options:0 error:nil];
			if([pJson isKindOfClass:[NSDictionary class]])
			{
				NSArray *pChoices = pJson[@"choices"];
				if([pChoices isKindOfClass:[NSArray class]] && pChoices.count > 0)
				{
					NSDictionary *pMsg = pChoices[0][@"message"];
					if([pMsg isKindOfClass:[NSDictionary class]] && [pMsg[@"content"] isKindOfClass:[NSString class]])
						pReply = pMsg[@"content"];
				}
				if(pReply == nil)
				{
					NSDictionary *pError = pJson[@"error"];
					if([pError isKindOfClass:[NSDictionary class]] && [pError[@"message"] isKindOfClass:[NSString class]])
						pErrMsg = pError[@"message"];
				}
			}
		}
		dispatch_async(dispatch_get_main_queue(), ^{
			if(pReply == nil)
			{
				// remove the "thinking" placeholder line
				NSString *pLog = strongSelf.chatLog.text ?: @"";
				NSString *pThink = @"\n\nИИ думает...";
				if([pLog hasSuffix:pThink])
					strongSelf.chatLog.text = [pLog substringToIndex:pLog.length - pThink.length];
				[strongSelf appendChatLine:[NSString stringWithFormat:@"Ошибка: %@", pErrMsg ?: @"пустой ответ"]];
				return;
			}
			[strongSelf handleAiReply:pReply];
		});
	}] resume];
}

- (void)handleAiReply:(NSString *)pReply
{
	NSString *pLog = self.chatLog.text ?: @"";
	NSString *pThink = @"\n\nИИ думает...";
	if([pLog hasSuffix:pThink])
	{
		self.chatLog.text = [pLog substringToIndex:pLog.length - pThink.length];
	}
	NSMutableArray *pSay = [NSMutableArray array];
	NSMutableArray *pCmds = [NSMutableArray array];
	for(NSString *pRaw in [pReply componentsSeparatedByString:@"\n"])
	{
		NSString *pLine = [pRaw stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
		if(pLine.length == 0)
			continue;
		NSString *pUpper = [pLine uppercaseString];
		if([pUpper hasPrefix:@"CMD:"])
		{
			NSString *pCmd = [[pLine substringFromIndex:4] stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
			if(pCmd.length > 0)
				[pCmds addObject:pCmd];
		}
		else if([pLine hasPrefix:@"```"] || [pLine isEqualToString:@"```"])
		{
			continue;
		}
		else
		{
			[pSay addObject:pLine];
		}
	}
	NSString *pText = [pSay componentsJoinedByString:@"\n"];
	if(pText.length > 0)
		[self appendChatLine:[NSString stringWithFormat:@"ИИ: %@", pText]];
	for(NSString *pCmd in pCmds)
	{
		AiEnqueueCommand(pCmd);
		[self appendChatLine:[NSString stringWithFormat:@"⚙ %@", pCmd]];
	}
	if(pText.length == 0 && pCmds.count == 0)
		pText = pReply;
	[self.messages addObject:@{@"role": @"assistant", @"content": pReply}];
	if(pText.length > 0 && [[NSUserDefaults standardUserDefaults] boolForKey:kDefVoice])
	{
		AVSpeechUtterance *pU = [AVSpeechUtterance speechUtteranceWithString:pText];
		pU.voice = [AVSpeechSynthesisVoice voiceWithLanguage:@"ru-RU"];
		pU.rate = 0.5;
		if(self.speaker.isSpeaking)
			[self.speaker stopSpeakingAtBoundary:AVSpeechBoundaryImmediate];
		[self.speaker speakUtterance:pU];
	}
}

// --------------------------------- voice ----------------------------------

- (void)onMicTap
{
	if(self.listening)
	{
		[self stopListening];
		return;
	}
	[self startListening];
}

- (void)setMicActive:(BOOL)bActive
{
	self.listening = bActive;
	self.micBtn.backgroundColor = bActive ? [UIColor colorWithRed:0.9 green:0.2 blue:0.2 alpha:1.0] : [UIColor colorWithWhite:1.0 alpha:0.12];
}

- (void)startListening
{
	__weak __typeof__(self) weakSelf = self;
	[self.speaker stopSpeakingAtBoundary:AVSpeechBoundaryImmediate];
	[SFSpeechRecognizer requestAuthorization:^(SFSpeechRecognizerAuthorizationStatus status) {
		dispatch_async(dispatch_get_main_queue(), ^{
			__strong __typeof__(weakSelf) strongSelf = weakSelf;
			if(strongSelf == nil)
				return;
			if(status != SFSpeechRecognizerAuthorizationStatusAuthorized)
			{
				[strongSelf appendChatLine:@"Нет доступа к распознаванию речи. Включи его в настройках iPhone."];
				return;
			}
			[strongSelf beginAudioCapture];
		});
	}];
}

- (void)beginAudioCapture
{
	AVAudioSession *pSession = [AVAudioSession sharedInstance];
	NSError *pErr = nil;
	[pSession setCategory:AVAudioSessionCategoryPlayAndRecord withOptions:AVAudioSessionCategoryOptionDefaultToSpeaker | AVAudioSessionCategoryOptionAllowBluetooth error:&pErr];
	[pSession setActive:YES error:&pErr];
	if(pErr != nil)
	{
		[self appendChatLine:[NSString stringWithFormat:@"Микрофон: %@", pErr.localizedDescription]];
		return;
	}
	[pSession requestRecordPermission:^(BOOL granted) {
		dispatch_async(dispatch_get_main_queue(), ^{
			if(!granted)
			{
				[self appendChatLine:@"Нет доступа к микрофону. Включи его в настройках iPhone."];
				return;
			}
			[self startRecognition];
		});
	}];
}

- (void)startRecognition
{
	[self stopRecognitionEngine];
	if(self.recognizer == nil)
	{
		self.recognizer = [[SFSpeechRecognizer alloc] initWithLocale:[[NSLocale alloc] initWithLocaleIdentifier:@"ru-RU"]];
		self.recognizer.delegate = self;
	}
	if(self.recognizer == nil || !self.recognizer.isAvailable)
	{
		[self appendChatLine:@"Распознавание речи сейчас недоступно."];
		return;
	}
	self.speechRequest = [[SFSpeechAudioBufferRecognitionRequest alloc] init];
	self.speechRequest.shouldReportPartialResults = YES;
	self.audioEngine = [[AVAudioEngine alloc] init];
	AVAudioInputNode *pNode = self.audioEngine.inputNode;
	AVAudioFormat *pFmt = [pNode outputFormatForBus:0];
	__weak __typeof__(self) weakSelf = self;
	[pNode installTapOnBus:0 bufferSize:1024 format:pFmt block:^(AVAudioPCMBuffer *pBuf, AVAudioTime *pWhen) {
		__strong __typeof__(weakSelf) strongSelf = weakSelf;
		if(strongSelf != nil && strongSelf.speechRequest != nil)
			[strongSelf.speechRequest appendAudioPCMBuffer:pBuf];
	}];
	[self.audioEngine prepare];
	NSError *pErr = nil;
	[self.audioEngine startAndReturnError:&pErr];
	if(pErr != nil)
	{
		[self appendChatLine:[NSString stringWithFormat:@"Микрофон: %@", pErr.localizedDescription]];
		return;
	}
	[self setMicActive:YES];
	self.speechTask = [self.recognizer recognitionTaskWithRequest:self.speechRequest resultHandler:^(SFSpeechRecognitionResult *pResult, NSError *pErr) {
		dispatch_async(dispatch_get_main_queue(), ^{
			__strong __typeof__(weakSelf) strongSelf = weakSelf;
			if(strongSelf == nil)
				return;
			if(pResult != nil)
			{
				NSString *pText = pResult.bestTranscription.formattedString;
				if(pText.length > 0)
					strongSelf.inputField.text = pText;
				if(pResult.isFinal)
				{
					[strongSelf stopListening];
					[strongSelf sendCurrentInput];
				}
			}
			else if(pErr != nil)
			{
				[strongSelf stopListening];
			}
		});
	}];
}

- (void)stopRecognitionEngine
{
	if(self.audioEngine != nil)
	{
		@try
		{
			[self.audioEngine.inputNode removeTapOnBus:0];
		}
		@catch(NSException *e)
		{
		}
		[self.audioEngine stop];
		self.audioEngine = nil;
	}
	if(self.speechRequest != nil)
	{
		[self.speechRequest endAudio];
		self.speechRequest = nil;
	}
	if(self.speechTask != nil)
	{
		[self.speechTask cancel];
		self.speechTask = nil;
	}
}

- (void)stopListening
{
	[self stopRecognitionEngine];
	[self setMicActive:NO];
	AVAudioSession *pSession = [AVAudioSession sharedInstance];
	[pSession setActive:NO withOptions:AVAudioSessionSetActiveOptionNotifyOthersOnDeactivation error:nil];
}

// ------------------------------- settings UI ------------------------------

- (NSArray *)visibleModelsForProvider:(NSString *)pProvider
{
	id pEntry = self.modelsCache[pProvider];
	if(![pEntry isKindOfClass:[NSDictionary class]])
		return @[];
	BOOL bFreeOnly = [[NSUserDefaults standardUserDefaults] boolForKey:kDefFreeOnly];
	NSArray *pList = pEntry[bFreeOnly ? @"free" : @"all"];
	if(![pList isKindOfClass:[NSArray class]])
		return @[];
	if(bFreeOnly && pList.count == 0)
	{
		NSArray *pAll = pEntry[@"all"];
		return [pAll isKindOfClass:[NSArray class]] ? pAll : @[];
	}
	return pList;
}

- (void)reloadSettings
{
	if(self.settingsTable == nil)
		return;
	NSString *pProvider = [self currentProvider];
	id pEntry = self.modelsCache[pProvider];
	if([pEntry isKindOfClass:[NSDictionary class]])
	{
		self.allModelIds = pEntry[@"all"] ?: @[];
		self.modelIds = [self visibleModelsForProvider:pProvider];
	}
	else
	{
		self.allModelIds = @[];
		self.modelIds = @[];
	}
	[self.settingsTable reloadData];
}

- (NSInteger)numberOfSectionsInTableView:(UITableView *)pTable
{
	return 6;
}

- (NSInteger)tableView:(UITableView *)pTable numberOfRowsInSection:(NSInteger)section
{
	if(section == 0)
		return AiProviders().count;
	if(section == 1)
		return 1 + (self.modelIds.count > 0 ? self.modelIds.count : 1);
	if(section == 2)
		return 2;
	if(section == 3)
		return 2;
	if(section == 4)
		return 1;
	return 3;
}

- (CGFloat)tableView:(UITableView *)pTable heightForRowAtIndexPath:(NSIndexPath *)pIdx
{
	if(pIdx.section == 2 && pIdx.row == 0)
		return 50.0;
	return 44.0;
}

- (NSString *)tableView:(UITableView *)pTable titleForHeaderInSection:(NSInteger)section
{
	if(section == 0)
		return @"Провайдер";
	if(section == 1)
		return @"Модель (список подтягивается в реальном времени)";
	if(section == 2)
		return @"Ключ и адрес API";
	if(section == 3)
		return @"Голос";
	if(section == 4)
		return @"Список моделей";
	return @"Клиент";
}

- (UITableViewCell *)makeCell:(NSString *)pId
{
	UITableViewCell *pCell = [self.settingsTable dequeueReusableCellWithIdentifier:pId];
	if(pCell == nil)
		pCell = [[UITableViewCell alloc] initWithStyle:UITableViewCellStyleDefault reuseIdentifier:pId];
	pCell.backgroundColor = [UIColor colorWithWhite:1.0 alpha:0.06];
	pCell.textLabel.textColor = [UIColor whiteColor];
	pCell.textLabel.font = [UIFont systemFontOfSize:14];
	pCell.textLabel.numberOfLines = 1;
	pCell.selectionStyle = UITableViewCellSelectionStyleNone;
	return pCell;
}

- (void)addFieldToCell:(UITableViewCell *)pCell tag:(NSInteger)tag placeholder:(NSString *)pPlaceholder secure:(BOOL)bSecure value:(NSString *)pValue
{
	for(UIView *pSub in [pCell.contentView.subviews copy])
	{
		if([pSub isKindOfClass:[UITextField class]] || pSub.tag == 103)
			[pSub removeFromSuperview];
	}
	UITextField *pField = [[UITextField alloc] initWithFrame:CGRectMake(14, 4, pCell.contentView.bounds.size.width - 28 - (tag == 101 ? 88 : 0), 36)];
	pField.delegate = self;
	pField.tag = tag;
	pField.placeholder = pPlaceholder;
	pField.secureTextEntry = bSecure;
	pField.autocapitalizationType = UITextAutocapitalizationTypeNone;
	pField.autocorrectionType = UITextAutocorrectionTypeNo;
	pField.textColor = [UIColor whiteColor];
	pField.tintColor = [UIColor whiteColor];
	pField.font = [UIFont systemFontOfSize:13];
	pField.text = pValue;
	pField.autoresizingMask = UIViewAutoresizingFlexibleWidth;
	pField.returnKeyType = UIReturnKeyDone;
	[pField addTarget:self action:@selector(onFieldEdited:) forControlEvents:UIControlEventEditingChanged];
	[pCell.contentView addSubview:pField];
}

- (UITableViewCell *)tableView:(UITableView *)pTable cellForRowAtIndexPath:(NSIndexPath *)pIdx
{
	NSString *pProvider = [self currentProvider];
	if(pIdx.section == 0)
	{
		UITableViewCell *pCell = [self makeCell:@"prov"];
		NSDictionary *pInfo = AiProviders()[pIdx.row];
		NSString *pName = pInfo[@"name"];
		pCell.textLabel.text = [pInfo[@"needsKey"] boolValue] ? [NSString stringWithFormat:@"%@ (нужен ключ)", pName] : pName;
		pCell.textLabel.textColor = [pName isEqualToString:pProvider] ? [UIColor colorWithRed:0.3 green:0.65 blue:1.0 alpha:1.0] : [UIColor whiteColor];
		pCell.accessoryType = [pName isEqualToString:pProvider] ? UITableViewCellAccessoryCheckmark : UITableViewCellAccessoryNone;
		return pCell;
	}
	if(pIdx.section == 1)
	{
		UITableViewCell *pCell = [self makeCell:@"model"];
		if(pIdx.row == 0)
		{
			pCell.textLabel.text = self.loadingModels ? @"Загрузка моделей..." : @"↻ Обновить список моделей";
			pCell.textLabel.textColor = [UIColor colorWithRed:0.3 green:0.65 blue:1.0 alpha:1.0];
			return pCell;
		}
		if(self.modelIds.count == 0)
		{
			pCell.textLabel.text = self.modelStatus.length ? self.modelStatus : @"Список пуст";
			pCell.textLabel.textColor = [UIColor colorWithWhite:1.0 alpha:0.6];
			return pCell;
		}
		NSString *pModel = self.modelIds[pIdx.row - 1];
		NSString *pSelected = [self modelForProvider:pProvider];
		pCell.textLabel.text = pModel;
		pCell.textLabel.textColor = [pModel isEqualToString:pSelected] ? [UIColor colorWithRed:0.3 green:0.65 blue:1.0 alpha:1.0] : [UIColor whiteColor];
		pCell.accessoryType = [pModel isEqualToString:pSelected] ? UITableViewCellAccessoryCheckmark : UITableViewCellAccessoryNone;
		return pCell;
	}
	if(pIdx.section == 2)
	{
		UITableViewCell *pCell = [self makeCell:pIdx.row == 0 ? @"keyfield" : @"basefield"];
		if(pIdx.row == 0)
		{
			[self addFieldToCell:pCell tag:101 placeholder:@"API ключ" secure:NO value:[self keyForProvider:pProvider]];
			UIButton *pPaste = [UIButton buttonWithType:UIButtonTypeSystem];
			pPaste.tag = 103;
			pPaste.frame = CGRectMake(pCell.contentView.bounds.size.width - 92, 4, 84, 36);
			[pPaste setTitle:@"Вставить" forState:UIControlStateNormal];
			[pPaste setTitleColor:[UIColor colorWithRed:0.3 green:0.65 blue:1.0 alpha:1.0] forState:UIControlStateNormal];
			pPaste.titleLabel.font = [UIFont systemFontOfSize:13];
			pPaste.autoresizingMask = UIViewAutoresizingFlexibleLeftMargin;
			[pPaste addTarget:self action:@selector(onPasteKey:) forControlEvents:UIControlEventTouchUpInside];
			[pCell.contentView addSubview:pPaste];
		}
		else
			[self addFieldToCell:pCell tag:102 placeholder:@"Адрес API" secure:NO value:[self baseUrlForProvider:pProvider]];
		return pCell;
	}
	if(pIdx.section == 3)
	{
		UITableViewCell *pCell = [self makeCell:@"voice"];
		if(pIdx.row == 0)
		{
			pCell.textLabel.text = @"Озвучивать ответы";
			UISwitch *pSw = [[UISwitch alloc] init];
			pSw.on = [[NSUserDefaults standardUserDefaults] boolForKey:kDefVoice];
			pSw.onTintColor = [UIColor colorWithRed:0.0 green:0.478 blue:1.0 alpha:1.0];
			[pSw addTarget:self action:@selector(onVoiceSwitch:) forControlEvents:UIControlEventValueChanged];
			pCell.accessoryView = pSw;
		}
		else
		{
			pCell.textLabel.text = @"Язык распознавания: русский";
			pCell.textLabel.textColor = [UIColor colorWithWhite:1.0 alpha:0.6];
		}
		return pCell;
	}
	if(pIdx.section == 4)
	{
		UITableViewCell *pCell = [self makeCell:@"freeonly"];
		pCell.textLabel.text = @"Только бесплатные модели";
		UISwitch *pSw = [[UISwitch alloc] init];
		pSw.on = [[NSUserDefaults standardUserDefaults] boolForKey:kDefFreeOnly];
		pSw.onTintColor = [UIColor colorWithRed:0.0 green:0.478 blue:1.0 alpha:1.0];
		[pSw addTarget:self action:@selector(onFreeOnlySwitch:) forControlEvents:UIControlEventValueChanged];
		pCell.accessoryView = pSw;
		return pCell;
	}
	UITableViewCell *pCell = [self makeCell:@"client"];
	UISwitch *pSw = [[UISwitch alloc] init];
	pSw.onTintColor = [UIColor colorWithRed:0.0 green:0.478 blue:1.0 alpha:1.0];
	if(pIdx.row == 0)
	{
		pCell.textLabel.text = @"Быстрые команды без ИИ";
		pSw.on = [[NSUserDefaults standardUserDefaults] boolForKey:kDefFastCommands];
		[pSw addTarget:self action:@selector(onFastCommandsSwitch:) forControlEvents:UIControlEventValueChanged];
	}
	else if(pIdx.row == 1)
	{
		pCell.textLabel.text = @"Дамми сам уходит от фриза";
		pSw.on = [[NSUserDefaults standardUserDefaults] boolForKey:kDefAvoidFreeze];
		[pSw addTarget:self action:@selector(onAvoidFreezeSwitch:) forControlEvents:UIControlEventValueChanged];
	}
	else
	{
		pCell.textLabel.text = @"Основная тишка сама уходит от фриза";
		pSw.on = [[NSUserDefaults standardUserDefaults] boolForKey:kDefMainAvoidFreeze];
		[pSw addTarget:self action:@selector(onMainAvoidFreezeSwitch:) forControlEvents:UIControlEventValueChanged];
	}
	pCell.accessoryView = pSw;
	return pCell;
}

- (void)onAvoidFreezeSwitch:(UISwitch *)pSw
{
	[[NSUserDefaults standardUserDefaults] setBool:pSw.on forKey:kDefAvoidFreeze];
}

- (void)onMainAvoidFreezeSwitch:(UISwitch *)pSw
{
	[[NSUserDefaults standardUserDefaults] setBool:pSw.on forKey:kDefMainAvoidFreeze];
}

- (void)onFastCommandsSwitch:(UISwitch *)pSw
{
	[[NSUserDefaults standardUserDefaults] setBool:pSw.on forKey:kDefFastCommands];
}

- (void)onFreeOnlySwitch:(UISwitch *)pSw
{
	[[NSUserDefaults standardUserDefaults] setBool:pSw.on forKey:kDefFreeOnly];
	[self reloadSettings];
}

- (void)onVoiceSwitch:(UISwitch *)pSw
{
	[[NSUserDefaults standardUserDefaults] setBool:pSw.on forKey:kDefVoice];
}

- (void)onPasteKey:(UIButton *)pBtn
{
	UIView *pCell = pBtn.superview;
	UITextField *pField = nil;
	for(UIView *pSub in pCell.subviews)
	{
		if([pSub isKindOfClass:[UITextField class]] && pSub.tag == 101)
			pField = (UITextField *)pSub;
	}
	if(pField == nil)
		return;
	NSString *pPaste = [UIPasteboard generalPasteboard].string;
	if(pPaste.length == 0)
		return;
	pField.text = [pPaste stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceAndNewlineCharacterSet]];
	[self onFieldEdited:pField];
}

- (void)textFieldDidBeginEditing:(UITextField *)pField
{
	self.activeField = pField;
}

- (void)textFieldDidEndEditing:(UITextField *)pField
{
	if(self.activeField == pField)
		self.activeField = nil;
}

- (void)onFieldEdited:(UITextField *)pField
{
	NSString *pProvider = [self currentProvider];
	if(pField.tag == 101)
	{
		[[NSUserDefaults standardUserDefaults] setObject:AiTrim(pField.text) forKey:[self defaultsKey:@"ai.key" provider:pProvider]];
	}
	else if(pField.tag == 102)
	{
		NSString *pBase = AiBaseUrl(pField.text);
		[[NSUserDefaults standardUserDefaults] setObject:pBase forKey:[self defaultsKey:@"ai.base" provider:pProvider]];
	}
}

- (void)tableView:(UITableView *)pTable didSelectRowAtIndexPath:(NSIndexPath *)pIdx
{
	NSString *pProvider = [self currentProvider];
	if(pIdx.section == 0)
	{
		NSString *pName = AiProviders()[pIdx.row][@"name"];
		[[NSUserDefaults standardUserDefaults] setObject:pName forKey:kDefProvider];
		[self endEditing:YES];
		[self reloadSettings];
		[self fetchModels];
		return;
	}
	if(pIdx.section == 1)
	{
		if(pIdx.row == 0)
		{
			[self endEditing:YES];
			[self fetchModels];
			return;
		}
		if(self.modelIds.count > 0)
		{
			NSString *pModel = self.modelIds[pIdx.row - 1];
			[[NSUserDefaults standardUserDefaults] setObject:pModel forKey:[self defaultsKey:@"ai.model" provider:pProvider]];
			[self reloadSettings];
		}
	}
}

- (void)fetchModels
{
	NSString *pProvider = [self currentProvider];
	NSDictionary *pInfo = AiProviderNamed(pProvider);
	NSString *pBase = [self baseUrlForProvider:pProvider];
	NSString *pKey = [self keyForProvider:pProvider];
	if(pBase.length == 0)
	{
		self.modelStatus = @"Укажи адрес API";
		[self reloadSettings];
		return;
	}
	if([pInfo[@"needsKey"] boolValue] && pKey.length == 0)
	{
		self.modelStatus = @"Сначала вставь API ключ";
		[self reloadSettings];
		return;
	}
	self.loadingModels = YES;
	self.modelStatus = @"Загрузка моделей...";
	[self reloadSettings];

	NSString *pUrl = [pBase stringByAppendingString:@"/models"];
	NSMutableURLRequest *pReq = [NSMutableURLRequest requestWithURL:[NSURL URLWithString:pUrl]];
	pReq.HTTPMethod = @"GET";
	pReq.timeoutInterval = 20.0;
	if(pKey.length > 0)
		[pReq setValue:[NSString stringWithFormat:@"Bearer %@", pKey] forHTTPHeaderField:@"Authorization"];
	__weak __typeof__(self) weakSelf = self;
	[[[NSURLSession sharedSession] dataTaskWithRequest:pReq completionHandler:^(NSData *pData, NSURLResponse *pResp, NSError *pErr) {
		__strong __typeof__(weakSelf) strongSelf = weakSelf;
		if(strongSelf == nil)
			return;
		NSMutableArray *pAll = [NSMutableArray array];
		NSMutableArray *pFree = [NSMutableArray array];
		NSString *pErrText = nil;
		if(pErr != nil)
		{
			pErrText = pErr.localizedDescription;
		}
		else if(pData != nil)
		{
			id pJson = [NSJSONSerialization JSONObjectWithData:pData options:0 error:nil];
			if([pJson isKindOfClass:[NSDictionary class]])
			{
				NSArray *pDataArr = pJson[@"data"];
				if([pDataArr isKindOfClass:[NSArray class]])
				{
					for(id pItem in pDataArr)
					{
						if(![pItem isKindOfClass:[NSDictionary class]])
							continue;
						NSDictionary *pDict = (NSDictionary *)pItem;
						NSString *pId = pDict[@"id"];
						if(![pId isKindOfClass:[NSString class]])
							continue;
						BOOL bFree = NO;
						id pPricing = pDict[@"pricing"];
						if([pPricing isKindOfClass:[NSDictionary class]])
						{
							id pPrompt = pPricing[@"prompt"];
							id pCompletion = pPricing[@"completion"];
							double pr = [pPrompt respondsToSelector:@selector(doubleValue)] ? [pPrompt doubleValue] : 1.0;
							double pc = [pCompletion respondsToSelector:@selector(doubleValue)] ? [pCompletion doubleValue] : 1.0;
							bFree = (pr == 0.0 && pc == 0.0);
						}
						if([pId rangeOfString:@":free"].location != NSNotFound)
							bFree = YES;
						[pAll addObject:pId];
						if(bFree)
							[pFree addObject:pId];
					}
				}
				else
				{
					NSDictionary *pError = pJson[@"error"];
					if([pError isKindOfClass:[NSDictionary class]] && [pError[@"message"] isKindOfClass:[NSString class]])
						pErrText = pError[@"message"];
				}
			}
		}
		NSComparator pCmp = ^NSComparisonResult(NSString *a, NSString *b) {
			return [a caseInsensitiveCompare:b];
		};
		[pAll sortUsingComparator:pCmp];
		[pFree sortUsingComparator:pCmp];
		NSDictionary *pEntry = @{@"all": pAll, @"free": pFree};
		dispatch_async(dispatch_get_main_queue(), ^{
			strongSelf.loadingModels = NO;
			strongSelf.modelsCache[pProvider] = pEntry;
			if(![strongSelf.currentProvider isEqualToString:pProvider])
				return;
			[strongSelf reloadSettings];
			NSArray *pVisible = strongSelf.modelIds;
			if(pVisible.count == 0)
				strongSelf.modelStatus = pErrText ? [NSString stringWithFormat:@"Ошибка: %@", pErrText] : @"Модели не найдены";
			else
				strongSelf.modelStatus = @"";
			if([[strongSelf modelForProvider:pProvider] length] == 0 && pVisible.count > 0)
				[[NSUserDefaults standardUserDefaults] setObject:pVisible.firstObject forKey:[strongSelf defaultsKey:@"ai.model" provider:pProvider]];
			[strongSelf reloadSettings];
		});
	}] resume];
}

@end

// ---------------------------------------------------------------------------
// Overlay installation
// ---------------------------------------------------------------------------

static AiOverlay *gAiOverlay = nil;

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

extern "C" int IosAiDummyAvoidFreeze(void)
{
	return [[NSUserDefaults standardUserDefaults] boolForKey:kDefAvoidFreeze] ? 1 : 0;
}

extern "C" int IosAiMainAvoidFreeze(void)
{
	return [[NSUserDefaults standardUserDefaults] boolForKey:kDefMainAvoidFreeze] ? 1 : 0;
}

extern "C" int IosAiFastCommands(void)
{
	return [[NSUserDefaults standardUserDefaults] boolForKey:kDefFastCommands] ? 1 : 0;
}

static void AiInstallOnMain(UIWindow *pWindow)
{
	if(pWindow == nil)
		return;
	if(gAiOverlay != nil && gAiOverlay.aiWindow == pWindow && gAiOverlay.superview == pWindow)
		return;
	if(gAiOverlay != nil)
	{
		[gAiOverlay removeFromSuperview];
		gAiOverlay = nil;
	}
	gAiOverlay = [[AiOverlay alloc] initWithFrame:pWindow.bounds];
	gAiOverlay.aiWindow = pWindow;
	[pWindow addSubview:gAiOverlay];
}

extern "C" void IosAiAttach(void *pWindow)
{
	if(pWindow == nullptr)
		return;
	UIWindow *pWin = (__bridge UIWindow *)pWindow;
	if(gAiOverlay != nil && gAiOverlay.aiWindow == pWin && gAiOverlay.superview == pWin)
		return;
	dispatch_async(dispatch_get_main_queue(), ^{
		AiInstallOnMain(pWin);
	});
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

extern "C" void IosAiOpenPanel(void)
{
	if(gAiOverlay != nil)
		[gAiOverlay openPanelProgrammatically];
}

extern "C" void IosAiSetFlag(int Flag, int Value)
{
	NSUserDefaults *pDefaults = [NSUserDefaults standardUserDefaults];
	NSString *pKey = nil;
	if(Flag == 0) pKey = kDefAvoidFreeze;
	else if(Flag == 1) pKey = kDefMainAvoidFreeze;
	else if(Flag == 2) pKey = kDefFreeOnly;
	else if(Flag == 3) pKey = kDefFastCommands;
	else if(Flag == 4) pKey = @"ai.avoid.hook";
	else if(Flag == 5) pKey = @"ai.avoid.lasers";
	else if(Flag == 6) pKey = @"ai.avoid.projectiles";
	else if(Flag == 7) pKey = @"ai.bot";
	else if(Flag == 8) pKey = @"ai.bot.main";
	else if(Flag == 9) pKey = @"ai.bot.gun";
	if(pKey != nil)
		[pDefaults setBool:Value != 0 forKey:pKey];
}

extern "C" int IosAiGetFlag(int Flag)
{
	NSUserDefaults *pDefaults = [NSUserDefaults standardUserDefaults];
	NSString *pKey = nil;
	if(Flag == 0) pKey = kDefAvoidFreeze;
	else if(Flag == 1) pKey = kDefMainAvoidFreeze;
	else if(Flag == 2) pKey = kDefFreeOnly;
	else if(Flag == 3) pKey = kDefFastCommands;
	else if(Flag == 4) pKey = @"ai.avoid.hook";
	else if(Flag == 5) pKey = @"ai.avoid.lasers";
	else if(Flag == 6) pKey = @"ai.avoid.projectiles";
	else if(Flag == 7) pKey = @"ai.bot";
	else if(Flag == 8) pKey = @"ai.bot.main";
	else if(Flag == 9) pKey = @"ai.bot.gun";
	if(pKey == nil)
		return 0;
	return [pDefaults boolForKey:pKey] ? 1 : 0;
}

extern "C" int IosAiGetInt(int Index)
{
	NSUserDefaults *pDefaults = [NSUserDefaults standardUserDefaults];
	if(Index == 0)
	{
		NSInteger Value = [pDefaults integerForKey:@"ai.avoid.horizon"];
		if(Value < 8 || Value > 20)
			Value = 14;
		return (int)Value;
	}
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
	if(Index == 3)
	{
		// Avoid engine: 0 = planner, 1 = Kinetix, 2 = KRX Ultra.
		NSInteger Value = [pDefaults integerForKey:@"ai.avoid.mode"];
		if(Value < 0 || Value > 2)
			Value = 1;
		return (int)Value;
	}
	return 0;
}

extern "C" void IosAiSetInt(int Index, int Value)
{
	NSUserDefaults *pDefaults = [NSUserDefaults standardUserDefaults];
	if(Index == 0)
		[pDefaults setInteger:Value forKey:@"ai.avoid.horizon"];
	else if(Index == 1)
	{
		if(Value < 0 || Value > 2)
			Value = 0;
		[pDefaults setInteger:Value forKey:kDefLang];
	}
	else if(Index == 3)
	{
		if(Value < 0 || Value > 2)
			Value = 0;
		[pDefaults setInteger:Value forKey:@"ai.avoid.mode"];
	}
}
