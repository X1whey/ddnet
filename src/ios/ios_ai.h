#ifndef IOS_IOS_AI_H
#define IOS_IOS_AI_H

#include <base/detect.h>

#if defined(CONF_PLATFORM_IOS)

#ifdef __cplusplus
extern "C" {
#endif

/** Attaches the iOS helpers to the given UIWindow. Safe to call repeatedly. */
void IosAiAttach(void *pWindow);

#ifdef __cplusplus
}
#endif

#endif // CONF_PLATFORM_IOS

#endif // IOS_IOS_AI_H
