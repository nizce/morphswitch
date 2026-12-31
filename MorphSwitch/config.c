/*
 * config.c -- key=value prefs in ENV:/ENVARC:MorphSwitch.prefs
 *
 * ENV: is read first (the live copy), then ENVARC:. Saving writes both
 * ("Save"), or only ENV: ("Use"), which is the usual AmigaOS prefs
 * convention. Missing or unreadable files leave the defaults in place;
 * a missing file is created so the user has something to edit.
 *
 * Shared with MorphSwitchPrefs, so the file format has one source.
 */

#include <exec/types.h>
#include <dos/dos.h>

#include <proto/dos.h>

#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#include "MorphSwitch.h"

#define LINE_LEN 128

void Config_Defaults(struct MorphConfig *cfg)
{
    memset(cfg, 0, sizeof(*cfg));
    strcpy(cfg->ip,           DEF_IP);
    strcpy(cfg->hotkeyRTG,    DEF_HOTKEY_RTG);
    strcpy(cfg->hotkeyNative, DEF_HOTKEY_NATIVE);
    strcpy(cfg->hotkeyShow,   DEF_HOTKEY_SHOW);
    cfg->autoSwitch = DEF_AUTO;
    cfg->debounce   = DEF_DEBOUNCE;
    cfg->timeout    = DEF_TIMEOUT;
    cfg->repeat     = DEF_REPEAT;
    cfg->reassert   = DEF_REASSERT;
    cfg->nativePort = DEF_NATIVE_PORT;
    cfg->nativeType = DEF_NATIVE_TYPE;
    cfg->rtgPort    = DEF_RTG_PORT;
    cfg->rtgType    = DEF_RTG_TYPE;
}

/* Remove leading/trailing blanks and line endings in place */
static char *Trim(char *s)
{
    char *end;

    while (*s == ' ' || *s == '\t')
        s++;
    end = s + strlen(s);
    while (end > s && (end[-1] == ' ' || end[-1] == '\t' ||
                       end[-1] == '\n' || end[-1] == '\r'))
        *--end = '\0';
    return s;
}

static void SetString(char *dst, LONG dstlen, const char *src)
{
    strncpy(dst, src, dstlen - 1);
    dst[dstlen - 1] = '\0';
}

static BOOL LoadFrom(struct MorphConfig *cfg, const char *path)
{
    BPTR  fh;
    char  line[LINE_LEN];
    char *key, *val;

    fh = Open((STRPTR)path, MODE_OLDFILE);
    if (!fh)
        return FALSE;

    while (FGets(fh, line, sizeof(line)))
    {
        key = Trim(line);
        if (*key == '\0' || *key == ';' || *key == '#')
            continue;

        val = strchr(key, '=');
        if (!val)
            continue;
        *val++ = '\0';
        key = Trim(key);
        val = Trim(val);

        if      (!stricmp(key, "IP"))            SetString(cfg->ip, MAX_IP_LEN, val);
        else if (!stricmp(key, "HOTKEY_RTG"))    SetString(cfg->hotkeyRTG, MAX_HOTKEY_LEN, val);
        else if (!stricmp(key, "HOTKEY_NATIVE")) SetString(cfg->hotkeyNative, MAX_HOTKEY_LEN, val);
        else if (!stricmp(key, "HOTKEY_SHOW"))   SetString(cfg->hotkeyShow, MAX_HOTKEY_LEN, val);
        else if (!stricmp(key, "AUTO"))          cfg->autoSwitch = atoi(val) != 0;
        else if (!stricmp(key, "DEBOUNCE"))      cfg->debounce   = atoi(val);
        else if (!stricmp(key, "TIMEOUT"))       cfg->timeout    = atoi(val);
        else if (!stricmp(key, "REPEAT"))        cfg->repeat     = atoi(val);
        else if (!stricmp(key, "REASSERT"))      cfg->reassert   = atoi(val);
        else if (!stricmp(key, "NATIVE_PORT"))   cfg->nativePort = atoi(val);
        else if (!stricmp(key, "NATIVE_TYPE"))   cfg->nativeType = atoi(val);
        else if (!stricmp(key, "RTG_PORT"))      cfg->rtgPort    = atoi(val);
        else if (!stricmp(key, "RTG_TYPE"))      cfg->rtgType    = atoi(val);
    }

    Close(fh);
    return TRUE;
}

/* Returns FALSE when neither file could be read (defaults are in cfg).
   With `create` the defaults are then written out. */
BOOL Config_LoadEx(struct MorphConfig *cfg, BOOL create)
{
    BOOL found;

    Config_Defaults(cfg);

    found = LoadFrom(cfg, PREFS_ENV) || LoadFrom(cfg, PREFS_ENVARC);
    if (!found && create)
        Config_Save(cfg);

    Config_Clamp(cfg);
    return found;
}

void Config_Load(struct MorphConfig *cfg)
{
    Config_LoadEx(cfg, TRUE);
}

void Config_Clamp(struct MorphConfig *cfg)
{
    /* Keep the values within what the rest of the program expects */
    if (cfg->debounce < 0)  cfg->debounce = 0;
    if (cfg->debounce > 60) cfg->debounce = 60;
    if (cfg->timeout  < 1)  cfg->timeout  = 1;
    if (cfg->timeout  > 60) cfg->timeout  = 60;
    if (cfg->repeat   < 1)  cfg->repeat   = 1;
    if (cfg->repeat   > MAX_REPEAT) cfg->repeat = MAX_REPEAT;
    if (cfg->reassert < 0)    cfg->reassert = 0;
    if (cfg->reassert > 3600) cfg->reassert = 3600;
}

static BOOL SaveTo(const char *path, const char *text)
{
    BPTR fh;
    LONG len = strlen(text);
    BOOL ok;

    fh = Open((STRPTR)path, MODE_NEWFILE);
    if (!fh)
        return FALSE;
    ok = Write(fh, (APTR)text, len) == len;
    Close(fh);
    return ok;
}

BOOL Config_Save(const struct MorphConfig *cfg)
{
    return Config_SaveEx(cfg, TRUE);
}

/* archive = TRUE writes ENVARC: and ENV: ("Save"), FALSE only ENV:
   ("Use": gone after a reboot). */
BOOL Config_SaveEx(const struct MorphConfig *cfg, BOOL archive)
{
    static char buf[LINE_LEN * 16];    /* not on a 4K Workbench stack */
    BOOL ok = TRUE;

    sprintf(buf,
        "; MorphSwitch " MS_VERSTRING " preferences\n"
        "; Edit with SYS:Prefs/MorphSwitchPrefs, or by hand; a running\n"
        "; MorphSwitch picks up a change to the ENV: copy at once.\n"
        "; Hotkeys use commodities syntax, e.g. \"ralt ramiga f1\";\n"
        ";           an empty value means no hotkey.\n"
        "; DEBOUNCE: seconds the front screen must stay RTG/native before\n"
        ";           the Morph4K input is switched (0 = at once).\n"
        "; TIMEOUT:  seconds to wait for the Morph4K per network step.\n"
        "; REPEAT:   how many times each switch request is sent (the\n"
        ";           Morph4K occasionally ignores one). 1 disables this.\n"
        "; REASSERT: seconds between re-sending the wanted input, so the\n"
        ";           Morph4K is corrected if something else changed it\n"
        ";           (a failed MorphCmd, its remote). 0 disables this.\n"
        "IP=%s\n"
        "HOTKEY_RTG=%s\n"
        "HOTKEY_NATIVE=%s\n"
        "HOTKEY_SHOW=%s\n"
        "AUTO=%ld\n"
        "DEBOUNCE=%ld\n"
        "TIMEOUT=%ld\n"
        "REPEAT=%ld\n"
        "REASSERT=%ld\n"
        "NATIVE_PORT=%ld\n"
        "NATIVE_TYPE=%ld\n"
        "RTG_PORT=%ld\n"
        "RTG_TYPE=%ld\n",
        cfg->ip, cfg->hotkeyRTG, cfg->hotkeyNative, cfg->hotkeyShow,
        (long)cfg->autoSwitch, (long)cfg->debounce, (long)cfg->timeout,
        (long)cfg->repeat, (long)cfg->reassert,
        (long)cfg->nativePort, (long)cfg->nativeType,
        (long)cfg->rtgPort, (long)cfg->rtgType);

    if (archive)
        ok = SaveTo(PREFS_ENVARC, buf);
    ok &= SaveTo(PREFS_ENV, buf);
    return ok;
}
