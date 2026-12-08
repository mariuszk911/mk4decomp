/* Shared renderer/present geometry (single source of truth). */
#ifndef MK4_AMIGA_VIDEO_COMMON_H
#define MK4_AMIGA_VIDEO_COMMON_H

#define MK4_VIDEO_FB_VA    0x01000000u
#define MK4_VIDEO_FB_W     640
#define MK4_VIDEO_FB_H     480
#define MK4_VIDEO_FB_PITCH (MK4_VIDEO_FB_W * 2)

#define MK4_VIDEO_SW_W     MK4_VIDEO_FB_W
#define MK4_VIDEO_SW_H     MK4_VIDEO_FB_H

#endif /* MK4_AMIGA_VIDEO_COMMON_H */
