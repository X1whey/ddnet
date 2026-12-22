#ifndef IOS_IOS_AI_H
#define IOS_IOS_AI_H

#include <base/detect.h>

#if defined(CONF_PLATFORM_IOS)

#ifdef __cplusplus
extern "C" {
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

/** Opens the AI overlay panel. */
void IosAiOpenPanel(void);

/** Reads or writes one of the AI feature switches (0 dummy avoid, 1 main avoid, 2 free models only, 3 fast commands). */
void IosAiSetFlag(int Flag, int Value);
int IosAiGetFlag(int Flag);

/**
 * Integer AI settings:
 * 0 = avoid horizon in ticks.
 * 1 = language: input 0 = auto (device language), 1 = Russian, 2 = English; writes store the choice.
 * 2 = language choice as stored: 0 = auto, 1 = Russian, 2 = English.
 */
int IosAiGetInt(int Index);
/** Copies the bot target nick (empty = nearest enemy) into pBuf. */
void IosAiBotTargetName(char *pBuf, int Size);
/** Sets the bot target nick (empty = nearest enemy). */
void IosAiSetBotTarget(const char *pName);
void IosAiSetInt(int Index, int Value);

#ifdef __cplusplus
}
#endif

#endif // CONF_PLATFORM_IOS

#endif // IOS_IOS_AI_H
