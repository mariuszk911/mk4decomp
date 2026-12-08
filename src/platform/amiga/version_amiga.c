/**
 * Amiga version string, read by the Version command and Workbench
 * Information. The Makefile passes MK4_VERSION (default 0.9.0, override with
 * MK4_VERSION=x.y.z) and the build date (dd.mm.yyyy).
 */
#ifndef MK4_VERSION
#define MK4_VERSION "0.9.0"
#endif
#ifndef MK4_VERDATE
#define MK4_VERDATE "01.01.2026"
#endif

const char mk4_amiga_version[] __attribute__((used)) =
    "$VER: MK4 " MK4_VERSION " (" MK4_VERDATE ")";
