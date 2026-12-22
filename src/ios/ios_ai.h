#ifndef IOS_IOS_AI_H
#define IOS_IOS_AI_H

#include <base/detect.h>

#if defined(CONF_PLATFORM_IOS)

#ifdef __cplusplus
extern "C" {
void IosAiOpenPanel(void);
void IosAiSetFlag(int Flag, int Value);
int IosAiGetFlag(int Flag);

#endif

/** Attaches the floating AI assistant overlay to the given UIWindow. Safe to call repeatedly. */
void IosAiAttach(void *pWindow);

/** Executes all queued AI console commands by calling pExec for each of them. Call from the game thread. */
void IosAiProcessCommands(void (*pExec)(const char *pCmd, void *pUser), void *pUser);

/** Returns non-zero when the dummy auto freeze avoidance is enabled. */
int IosAiDummyAvoidFreeze(void);

/** Returns non-zero when the main tee auto freeze avoidance is enabled. */
int IosAiMainAvoidFreeze(void);

/** Returns non-zero when instant local commands without AI are enabled. */
int IosAiFastCommands(void);

#ifdef __cplusplus
}
void IosAiOpenPanel(void);
void IosAiSetFlag(int Flag, int Value);
int IosAiGetFlag(int Flag);

#endif

void IosAiOpenPanel(void);
void IosAiSetFlag(int Flag, int Value);
int IosAiGetFlag(int Flag);

#endif // CONF_PLATFORM_IOS

void IosAiOpenPanel(void);
void IosAiSetFlag(int Flag, int Value);
int IosAiGetFlag(int Flag);

#endif // IOS_IOS_AI_H
