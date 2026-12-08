/**
 * Backend-neutral log seam for generated platform tables.
 *
 * The generated VA tables are shared by every NON_MATCHING backend, so they
 * must not pull in one backend's logging header. `TARGET_SDL` maps to SDL_Log;
 * every other target supplies `MK4_PlatformLog` in its platform layer.
 */
#ifndef MK4_PORTABLE_LOG_H
#define MK4_PORTABLE_LOG_H

#if defined(TARGET_SDL)
#include <SDL2/SDL_log.h>
#define MK4_LOG(...) SDL_Log(__VA_ARGS__)
#else
#ifdef __cplusplus
extern "C" {
#endif
void MK4_PlatformLog(const char *fmt, ...);
#ifdef __cplusplus
}
#endif
#define MK4_LOG(...) MK4_PlatformLog(__VA_ARGS__)
#endif

#endif /* MK4_PORTABLE_LOG_H */
