/**
 * Settings persistence: mk4.ini in place of the Windows registry.
 *
 * The original keeps every setting in one 588-byte block at 0x543928 and
 * stores it as a REG_BINARY value: ValidateInstall (0x4ad270) loads it at
 * boot and Config_SaveToRegistry (0x4ad410) writes it back from AppShutdown.
 * The port has no registry, so the same block is written as a text file next
 * to the game. Values are stored by value, not as raw bytes, so the file does
 * not depend on the host byte order.
 *
 * Unlike the original, the file is also rewritten shortly after a setting
 * changes: a machine that is switched off or hangs keeps the player's
 * controls.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "platform/pal.h"
#include "platform/video_mode.h"
#include "portable/mem_model.h"

extern void Config_SnapshotGlobals(void);
extern void Helper_RendererPostInit(int gamma);

#define CFG_INT(va)       (*MK4_VA(int, (va)))
#define CFG_U32(va)       (*MK4_VA(unsigned int, (va)))

/* raised by Config_RestoreGlobals once the saved block is the live one */
#define CFG_GSM_FLAG      0x543930u
#define CFG_KEYMAP        0x543ab8u    /* 13 actions x 2 players */
#define CFG_JOY_DEVICE    0x543b68u    /* per player, -1 = none */
#define CFG_PAD_COUNTS    0x007b0188u  /* buttons per device, 0 = absent */
#define CFG_GAMMA         0x543a94u

typedef struct {
    const char *name;
    unsigned int va;
    int min, max;
} CfgValue;

/* the ranges are the ones the options screens can produce */
static const CfgValue cfg_values[] = {
    { "cd_on",        0x543a84u, 0, 1 },
    { "cd_volume",    0x543a88u, 0, 100 },
    { "sfx_on",       0x543a8cu, 0, 1 },
    { "sfx_volume",   0x543a90u, 0, 100 },
    { "gamma",        CFG_GAMMA, 0, 100 },
    { "fatalities",   0x543a98u, 0, 1 },
    { "difficulty",   0x543a9cu, 0, 5 },
    { "continues",    0x543aa0u, 0, 9 },
    { "display",      0x543aa4u, 1, 5 },
    { "lighting",     0x543aa8u, 0, 1 },
    { "vs_screen",    0x543aacu, 0, 1 },
    { "rounds",       0x543ab0u, 1, 9 },
    { "blood",        0x543ab4u, 0, 1 },
};
#define CFG_NVALUES (sizeof cfg_values / sizeof cfg_values[0])

/* key map slot order, see kb_action_slot in game/helper_gsm_vs.c */
static const char *const cfg_actions[13] = {
    "up", "down", "left", "right",
    "high_kick", "low_kick", "high_punch", "low_punch",
    "block", "step_in", "step_out", "run", "start"
};

/* pad button assignments, 0x543b20..0x543b64 */
#define CFG_PAD_FIRST   0x543b20u
#define CFG_PAD_WORDS   18

/* The rest of what Config_SnapshotGlobals saves: 0x543934..0x543a80. These
 * are engine values with no names yet, kept as hex words. */
#define CFG_STATE_FIRST 0x543934u
#define CFG_STATE_WORDS 84

/* State words that hold byte fields (0x543a24, 0x543a3c and the 21 bytes at
 * 0x543a6c). They are written in memory byte order, so the file means the same
 * on both byte orders. */
static int cfg_state_is_bytes(unsigned int i)
{
    return i == 60 || i == 66 || i >= 78;
}

static unsigned int cfg_state_get(unsigned int i)
{
    const unsigned char *b = MK4_VA(unsigned char, CFG_STATE_FIRST + i * 4u);

    if (!cfg_state_is_bytes(i))
        return CFG_U32(CFG_STATE_FIRST + i * 4u);
    return ((unsigned int)b[0] << 24) | ((unsigned int)b[1] << 16)
         | ((unsigned int)b[2] << 8) | b[3];
}

static void cfg_state_set(unsigned int i, unsigned int w)
{
    unsigned char *b = MK4_VA(unsigned char, CFG_STATE_FIRST + i * 4u);

    if (!cfg_state_is_bytes(i)) {
        CFG_U32(CFG_STATE_FIRST + i * 4u) = w;
        return;
    }
    b[0] = (unsigned char)(w >> 24);
    b[1] = (unsigned char)(w >> 16);
    b[2] = (unsigned char)(w >> 8);
    b[3] = (unsigned char)w;
}

/* the device the joystick publish gives a player: pad n if present */
static int cfg_default_pad(unsigned int player)
{
    return *MK4_VA(unsigned char, CFG_PAD_COUNTS + player) ? (int)player : -1;
}

/* last line of a complete file */
#define CFG_END_MARK      "; end\n"

/* the words watched for changes */
#define CFG_WATCH_FIRST 0x543a84u
#define CFG_WATCH_WORDS ((0x543b70u - CFG_WATCH_FIRST) / 4u)

static unsigned int s_written[CFG_WATCH_WORDS];
static int s_armed;

static void cfg_path(char *out, size_t size, const char *name)
{
    const char *dir = MK4_PalDataDir();
    size_t n = dir ? strlen(dir) : 0;
    const char *sep = "";

    if (n && dir[n - 1] != '/' && dir[n - 1] != ':' && dir[n - 1] != '\\')
        sep = "/";
    snprintf(out, size, "%s%s%s", n ? dir : "", sep, name);
}

/* A save interrupted between removing mk4.ini and renaming the new file
 * leaves only mk4.ini.new; use it if it was written to the end. */
static FILE *cfg_open_unfinished(void)
{
    char path[1100], line[128];
    int complete = 0;
    FILE *f;

    cfg_path(path, sizeof path, "mk4.ini.new");
    f = fopen(path, "r");
    if (f == NULL)
        return NULL;
    while (fgets(line, sizeof line, f) != NULL)
        complete = strcmp(line, CFG_END_MARK) == 0;
    if (!complete) {
        fclose(f);
        return NULL;
    }
    rewind(f);
    return f;
}

static void cfg_remember(void)
{
    unsigned int i;

    for (i = 0; i < CFG_WATCH_WORDS; i++)
        s_written[i] = CFG_U32(CFG_WATCH_FIRST + i * 4u);
}

static int cfg_changed(void)
{
    unsigned int i;

    for (i = 0; i < CFG_WATCH_WORDS; i++)
        if (s_written[i] != CFG_U32(CFG_WATCH_FIRST + i * 4u))
            return 1;
    return 0;
}

/* "p1_up" -> the key map cell, 0 if the name is not a key */
static unsigned int cfg_key_va(const char *name)
{
    int a, player;

    if (name[0] != 'p' || (name[1] != '1' && name[1] != '2') || name[2] != '_')
        return 0;
    player = name[1] - '1';
    for (a = 0; a < 13; a++)
        if (strcmp(name + 3, cfg_actions[a]) == 0)
            return CFG_KEYMAP + (unsigned int)(a * 2 + player) * 4u;
    return 0;
}

/* Apply mk4.ini over the defaults. Call once, after ResetConfigToDefaults and
 * the joystick publish. A missing file, or a missing or bad line, leaves the
 * default in place. */
void MK4_ConfigLoad(void)
{
    unsigned int state[CFG_STATE_WORDS];
    unsigned char seen[CFG_STATE_WORDS];
    unsigned int nstate = 0, i;
    int pad[2];
    char path[1100], line[128];
    FILE *f;

    s_armed = 1;
    cfg_path(path, sizeof path, "mk4.ini");
    f = fopen(path, "r");
    if (f == NULL)
        f = cfg_open_unfinished();
    if (f == NULL) {
        cfg_remember();
        return;
    }
    memset(seen, 0, sizeof seen);
    pad[0] = CFG_INT(CFG_JOY_DEVICE);
    pad[1] = CFG_INT(CFG_JOY_DEVICE + 4u);
    while (fgets(line, sizeof line, f) != NULL) {
        char *eq = strchr(line, '=');
        char *end;
        long v;
        unsigned int va, idx;

        if (line[0] == ';' || line[0] == '[' || eq == NULL)
            continue;
        *eq = 0;

        if (strncmp(line, "state_", 6) == 0) {
            unsigned long w;

            idx = (unsigned int)strtoul(line + 6, &end, 10);
            if (end == line + 6 || *end != 0 || idx >= CFG_STATE_WORDS)
                continue;
            w = strtoul(eq + 1, &end, 16);
            if (end == eq + 1)
                continue;
            state[idx] = (unsigned int)w;
            if (!seen[idx]) {
                seen[idx] = 1;
                nstate++;
            }
            continue;
        }

        v = strtol(eq + 1, &end, 10);
        if (end == eq + 1)
            continue;

        for (i = 0; i < CFG_NVALUES; i++)
            if (strcmp(line, cfg_values[i].name) == 0)
                break;
        if (i < CFG_NVALUES) {
            if (v >= cfg_values[i].min && v <= cfg_values[i].max)
                CFG_INT(cfg_values[i].va) = (int)v;
            continue;
        }

        va = cfg_key_va(line);
        if (va != 0) {
            if (v >= 0 && v <= 255)
                CFG_INT(va) = (int)v;
            continue;
        }

        if (strncmp(line, "pad_button_", 11) == 0) {
            idx = (unsigned int)strtoul(line + 11, &end, 10);
            if (end != line + 11 && *end == 0 && idx < CFG_PAD_WORDS
                && v >= 0 && v <= 31)
                CFG_INT(CFG_PAD_FIRST + idx * 4u) = (int)v;
            continue;
        }

        /* a saved pad is taken back only while that device is plugged in */
        if (strcmp(line, "p1_pad") == 0 || strcmp(line, "p2_pad") == 0) {
            if (v == -1 || (v >= 0 && v < 16
                    && *MK4_VA(unsigned char, CFG_PAD_COUNTS + (unsigned int)v)))
                pad[line[1] - '1'] = (int)v;
        }
    }
    fclose(f);

    /* like the CONTROLLER row, never give both players the same device */
    if (pad[0] < 0 || pad[0] != pad[1]) {
        CFG_INT(CFG_JOY_DEVICE) = pad[0];
        CFG_INT(CFG_JOY_DEVICE + 4u) = pad[1];
    }

    /* With the flag up, the first Config_RestoreGlobals copies this block to
     * the live globals instead of overwriting it with them. */
    if (nstate == CFG_STATE_WORDS) {
        for (i = 0; i < CFG_STATE_WORDS; i++)
            cfg_state_set(i, state[i]);
        CFG_U32(CFG_GSM_FLAG) = 1;
    }
    /* MK4_GAMMA is the SDL build's per-run override; leave it in place */
    if (getenv("MK4_GAMMA") == NULL)
        Helper_RendererPostInit(CFG_INT(CFG_GAMMA));
    cfg_remember();
}

void MK4_ConfigSave(void)
{
    char path[1100], tmp[1100];
    unsigned int i, player;
    FILE *f;
    int bad;

    if (!s_armed)
        return;
    Config_SnapshotGlobals();   /* does nothing before the first restore */

    cfg_path(path, sizeof path, "mk4.ini");
    cfg_path(tmp, sizeof tmp, "mk4.ini.new");
    /* remember first: a read-only folder must not retry every second */
    cfg_remember();
    f = fopen(tmp, "w");
    if (f == NULL) {
        fprintf(stderr, "config: cannot write %s\n", tmp);
        return;
    }

    fprintf(f, "; Mortal Kombat 4 settings. Delete this file to restore the defaults.\n");
    fprintf(f, "\n[options]\n");
    for (i = 0; i < CFG_NVALUES; i++)
        fprintf(f, "%s=%d\n", cfg_values[i].name, CFG_INT(cfg_values[i].va));

    {
        int vw, vh, vws;

        MK4_VideoGetIniValues(&vw, &vh, &vws);
        fprintf(f, "\n; width=0, height=0 use the default size; widescreen=1 enables Hor+ widescreen\n[video]\n");
        fprintf(f, "width=%d\nheight=%d\nwidescreen=%d\n", vw, vh, vws);
    }

    fprintf(f, "\n; Windows virtual-key codes, 0 = not bound\n[keys]\n");
    for (player = 0; player < 2; player++)
        for (i = 0; i < 13; i++)
            fprintf(f, "p%u_%s=%d\n", player + 1, cfg_actions[i],
                    CFG_INT(CFG_KEYMAP + (i * 2 + player) * 4u));

    fprintf(f, "\n[joystick]\n");
    /* only a choice that differs from the automatic one is kept, so that a
     * pad plugged in later is still picked up */
    for (player = 0; player < 2; player++) {
        int dev = CFG_INT(CFG_JOY_DEVICE + player * 4u);

        if (dev != cfg_default_pad(player))
            fprintf(f, "p%u_pad=%d\n", player + 1, dev);
    }
    for (i = 0; i < CFG_PAD_WORDS; i++)
        fprintf(f, "pad_button_%u=%d\n", i, CFG_INT(CFG_PAD_FIRST + i * 4u));

    if (CFG_U32(CFG_GSM_FLAG) != 0) {
        fprintf(f, "\n; internal game state, do not edit\n[state]\n");
        for (i = 0; i < CFG_STATE_WORDS; i++)
            fprintf(f, "state_%u=%08x\n", i, cfg_state_get(i));
    }
    fputs(CFG_END_MARK, f);

    bad = ferror(f);
    if (fclose(f) != 0 || bad) {
        fprintf(stderr, "config: write error on %s\n", tmp);
        remove(tmp);
        return;
    }
    /* AmigaDOS does not rename over an existing file */
    if (rename(tmp, path) != 0) {
        remove(path);
        if (rename(tmp, path) != 0)
            fprintf(stderr, "config: cannot replace %s\n", path);
    }
}

/* Once per frame: save about a second after a setting changed. */
void MK4_ConfigTick(void)
{
    static unsigned int frames;

    if (!s_armed || ++frames < 60)
        return;
    frames = 0;
    if (cfg_changed())
        MK4_ConfigSave();
}

/* AppShutdown's save step (EXIT GAME). The name is the original's. */
void Config_SaveToRegistry(void)
{
    MK4_ConfigSave();
}
