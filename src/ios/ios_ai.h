#ifndef IOS_IOS_AI_H
#define IOS_IOS_AI_H

#include <base/detect.h>

#if defined(CONF_PLATFORM_IOS)

#ifdef __cplusplus
extern "C" {
#endif

/** Attaches the iOS helpers to the given UIWindow. Safe to call repeatedly. */
void IosAiAttach(void *pWindow);

/** Reads or writes one of the bot switches (7 dummy bot, 8 main bot, 9 bot guns). */
void IosAiSetFlag(int Flag, int Value);
int IosAiGetFlag(int Flag);

/**
 * Integer settings:
 * 1 = resolved language: 1 = Russian, 2 = English.
 * 2 = language choice as stored: 0 = auto, 1 = Russian, 2 = English.
 */
int IosAiGetInt(int Index);
void IosAiSetInt(int Index, int Value);

/** Copies the bot target nick (empty = nearest enemy) into pBuf. */
void IosAiBotTargetName(char *pBuf, int Size);
/** Sets the bot target nick (empty = nearest enemy). */
void IosAiSetBotTarget(const char *pName);

#ifdef __cplusplus
}
#endif

#endif // CONF_PLATFORM_IOS

#endif // IOS_IOS_AI_H
