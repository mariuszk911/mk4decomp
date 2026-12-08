/**
 * AmigaOS/m68k entry point (TARGET=amiga) - build-closure skeleton.
 *
 * WP1.1 replaces the placeholder lifecycle with the real Intuition window,
 * IDCMP loop and close path; WP1.2 replaces the timer stubs; WP1.4 installs
 * the engine frame driver. Until then this file exists so the full portable
 * closure links and `MK4_CodePtrSelfTest` can be run.
 */
#include <exec/types.h>
#include <intuition/intuition.h>
#include <proto/exec.h>
#include <proto/intuition.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "endian_loader.h"
#include "platform/pal.h"
#include "portable/arena.h"
#include "portable/log.h"
#include "portable/mem_model.h"

#ifdef MK4_NATIVE_FULL
extern void MK4_NativeGlobalsInit(void);
extern void MK4_CodePtrSelfTest(void);
#endif

/* libnix's startup checks this symbol against the stack it was launched with
 * and switches to a larger one before main(). The engine's scene walk plus
 * the 1 KB buffers need far more than the Shell's default 4 KB, and
 * ogles2.library runs on the caller's stack: creating a context and
 * compiling or linking shaders needs a very large one. 16 MB, taken from
 * fast RAM once at startup. */
unsigned long __stack = 16u * 1024u * 1024u;

/* Strong definitions live in engine_frame_amiga.c. Keeping a weak body in
 * this TU would bind main()'s calls to the no-op, not the engine. */
extern int  MK4_GameInit(int argc, char **argv);
extern void MK4_GameFrame(void);
extern void MK4_GameShutdown(void);
extern unsigned MK4_NativeVideoArenaReserve(void);
extern int MK4_AmigaSmoke;

/* A Workbench start has no Shell for messages: tell the user in a
 * requester why the game cannot start. */
static void show_requester(const char *text)
{
    struct Library *ib = OpenLibrary((CONST_STRPTR)"intuition.library", 36);
    struct EasyStruct es;

    if (ib == 0)
        return;
    es.es_StructSize = sizeof es;
    es.es_Flags = 0;
    es.es_Title = (UBYTE *)"Mortal Kombat 4";
    es.es_TextFormat = (UBYTE *)text;
    es.es_GadgetFormat = (UBYTE *)"OK";
    {
        struct Library *IntuitionBase = ib;
        EasyRequestArgs(0, &es, 0, 0);
    }
    CloseLibrary(ib);
}

int main(int argc, char **argv)
{
    mk4_pal_config cfg;
    const char *arena = "arena.bin";
    int be_arena = 0;
    int arena_set = 0;
    int argi;

    MK4_LOG("main: start argc=%d argv=%p", argc, (void *)argv);
    if (argv == 0)
        argc = 0;

    for (argi = 1; argi < argc; argi++) {
        const char *arg = argv[argi];

        if (arg == 0 || *arg == 0)
            continue;
        if (strcmp(arg, "--be-arena") == 0) {
            be_arena = 1;
            continue;
        }
        if (strcmp(arg, "--smoke") == 0) {
            MK4_AmigaSmoke = 1;
            continue;
        }
        if (arg[0] == '-') {
            MK4_LOG("unknown option '%s'", arg);
            return 1;
        }
        if (arena_set) {
            MK4_LOG("multiple arena paths");
            return 1;
        }
        arena = arg;
        arena_set = 1;
    }

    /* The generator drops a .be marker next to a converted image; honour it
     * so a pre-converted arena is never swapped twice. --be-arena is the
     * explicit override. */
    if (!be_arena) {
        char marker[512];

        if (strlen(arena) + 4u < sizeof marker) {
            FILE *mf;

            sprintf(marker, "%s.be", arena);
            mf = fopen(marker, "rb");
            if (mf != 0) {
                fclose(mf);
                be_arena = 1;
            }
        }
    }

    cfg.width = 640;
    cfg.height = 480;
    cfg.fullscreen = 0;
    cfg.title = "Mortal Kombat 4 (Amiga/m68k)";

    MK4_BE_Init();

    /* MK4_PalInit sets the process directory to the program directory, so
     * "arena.bin" resolves next to the executable even when launched from a
     * shell with a different cwd. */
    MK4_LOG("main: pal init");
    if (MK4_PalInit(&cfg) != 0) {
        MK4_LOG("MK4_PalInit failed");
        return 1;
    }
    MK4_LOG("main: pal ok");

    /* The GUI launcher may not pass a usable argv; smoke.flag next to the
     * executable is the robust bring-up switch. */
    {
        FILE *sf = fopen("smoke.flag", "rb");

        if (sf != 0) {
            fclose(sf);
            MK4_AmigaSmoke = 1;
            remove("smoke.flag");   /* one-shot bring-up switch */
        }
    }

    MK4_LOG("main: arena load '%s'", arena);
    if (!MK4_ArenaInitFromFileReserve(arena, MK4_NativeVideoArenaReserve())) {
        /* A release ships without arena.bin: build the same image from the
         * user's MK4.EXE in the program drawer. An explicit path must load. */
        if (arena_set || be_arena ||
            !MK4_ArenaInitFromExeReserve("MK4.EXE",
                                         MK4_NativeVideoArenaReserve())) {
            MK4_LOG("arena not loaded from '%s'%s", arena,
                    (arena_set || be_arena) ? "" : " or MK4.EXE");
            MK4_PalShutdown();
            show_requester("MK4 needs MK4.EXE from your Mortal Kombat 4\n"
                           "PC install (or a prepared arena.bin)\n"
                           "in the same drawer as the MK4 program.");
            return 1;
        }
        MK4_LOG("main: arena built from MK4.EXE");
    }
    MK4_LOG("main: arena loaded %u at %p", (unsigned)g_mk4ArenaSize, (void *)g_mk4Arena);

    /* WP2.7: raw arena.bin is LE; convert the typed static data before
     * anything reads it. --be-arena selects a file already produced by
     * tools/amiga/endian/gen_be_arena.py. */
    MK4_LOG("main: BE arena=%d", be_arena);
    if (!be_arena && !MK4_BE_Arena(g_mk4Arena, g_mk4ArenaSize)) {
        MK4_LOG("arena is too small for the BE fixups");
        MK4_PalShutdown();
        return 1;
    }
#ifdef MK4_NATIVE_FULL
    MK4_LOG("main: globals init");
    MK4_NativeGlobalsInit();
    MK4_LOG("main: codeptr test");
    MK4_CodePtrSelfTest();
    MK4_LOG("main: codeptr done");
#endif

    if (MK4_GameInit(argc, argv) != 0) {
        MK4_LOG("MK4_GameInit failed");
        MK4_PalShutdown();
        return 1;
    }

    while (MK4_PalPumpEvents())
        MK4_GameFrame();

    MK4_GameShutdown();
    MK4_PalShutdown();
    return 0;
}
