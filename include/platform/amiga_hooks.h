/**
 * Fork-first hooks for the Amiga build.
 *
 * What is left here is asset-loader glue (AGENTS.md section 6). The
 * byte-order fixes that used to be hooks (Q12 identities, the strip winding
 * test, the sheet key, the shade bytes, the record flag byte) are now
 * byte-order-neutral C in the engine itself (WP 7.57).
 */
#ifndef MK4_PLATFORM_AMIGA_HOOKS_H
#define MK4_PLATFORM_AMIGA_HOOKS_H

typedef struct mk4_platform_hooks {
    /* Fix the loaded GEO texture-slot table after LoadGeoAsset_Textures. */
    void (*after_geo_load)(unsigned int blk);
} mk4_platform_hooks;

extern mk4_platform_hooks *g_mk4PlatformHooks;

/* Called once from the Amiga platform init, before the engine loads assets. */
void MK4_AmigaInstallHooks(void);

#endif /* MK4_PLATFORM_AMIGA_HOOKS_H */
