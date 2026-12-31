/*
 * prefs.c -- MorphSwitchPrefs: settings editor for MorphSwitch/MorphCmd
 *
 * Edits ENV:/ENVARC:MorphSwitch.prefs through the same config.c that
 * MorphSwitch uses, so there is one definition of the file format.
 * "Save" writes ENVARC: and ENV:, "Use" only ENV: (until the next
 * reboot). A running MorphSwitch watches the ENV: copy and applies a
 * change at once; MorphCmd reads the file every time it runs.
 *
 * The Morph4K inputs are offered by name instead of as the port/type
 * numbers the device's API wants. "Test" asks the device who it is,
 * and the two "Try" buttons send the input selected in the window, so
 * a new setup can be checked before anything is saved.
 *
 * Build: m68k-amigaos-gcc -O2 -m68030 -msoft-float -noixemul
 *        -I../MorphSwitch -o MorphSwitchPrefs prefs.c
 *        ../MorphSwitch/config.c ../MorphSwitch/http.c -lamiga
 */

#include <exec/types.h>
#include <dos/dos.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <intuition/gadgetclass.h>
#include <libraries/gadtools.h>
#include <libraries/commodities.h>

#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <proto/gadtools.h>
#include <proto/commodities.h>

#include <string.h>
#include <stdio.h>

#include "MorphSwitch.h"

static const char verstr[] __attribute__((used)) =
    "$VER: MorphSwitchPrefs " MS_VERSTRING " (" MS_DATE ")";

struct IntuitionBase *IntuitionBase = NULL;
struct GfxBase       *GfxBase       = NULL;
struct Library       *GadToolsBase  = NULL;
struct Library       *CxBase        = NULL;

/* ------------------------------------------------------------------ */
/* The Morph4K's inputs                                                */

/* port/type pairs as the Morph4K lists them itself in the
   "input_options" of /firmware-info (fx-framework 4.1.24): "m" is the
   port (signal group) and "t" the type. Do not invent pairs: the
   device does not validate the combination. */
struct InputDef
{
    const char *name;
    LONG        port;
    LONG        type;
};

static const struct InputDef inputs[] =
{
    { "Port A: RGBHV (TTL sync)",     1, 16 },
    { "Port A: RGBS (75 ohm sync)",   1, 17 },
    { "Port A: RGsB (sync on green)", 1, 18 },
    { "Port A: Component (YPbPr)",    1, 19 },
    { "Port A: Composite on green",   2, 20 },
    { "Port A: Composite on HSYNC",   2, 21 },
    { "Port A: S-Video",              2, 22 },
    { "Port B: RGBHV (TTL sync)",     1, 32 },
    { "Port B: RGBS (75 ohm sync)",   1, 33 },
    { "Port B: RGsB (sync on green)", 1, 34 },
    { "Port B: Component (YPbPr)",    1, 35 },
    { "Port B: Composite on green",   2, 36 },
    { "Port B: Composite on HSYNC",   2, 37 },
    { "Port B: S-Video",              2, 38 },
    { "HDMI",                         3, 48 },
};
#define NUM_INPUTS  ((LONG)(sizeof(inputs) / sizeof(inputs[0])))

/* One cycle gadget's labels. A pair from the prefs file that is not in
   the table is kept as an extra "Custom" entry, so hand-edited values
   survive a trip through this program. */
struct InputChoice
{
    STRPTR  labels[NUM_INPUTS + 2];
    char    custom[32];
    LONG    customPort, customType;
    BOOL    hasCustom;
    LONG    active;
};

static void Choice_Set(struct InputChoice *ch, LONG port, LONG type)
{
    LONG i;

    for (i = 0; i < NUM_INPUTS; i++)
        ch->labels[i] = (STRPTR)inputs[i].name;
    ch->labels[NUM_INPUTS]     = NULL;
    ch->labels[NUM_INPUTS + 1] = NULL;
    ch->hasCustom = FALSE;

    for (i = 0; i < NUM_INPUTS; i++)
    {
        if (inputs[i].port == port && inputs[i].type == type)
        {
            ch->active = i;
            return;
        }
    }

    sprintf(ch->custom, "Custom (%ld,%ld)", (long)port, (long)type);
    ch->customPort = port;
    ch->customType = type;
    ch->hasCustom  = TRUE;
    ch->labels[NUM_INPUTS] = (STRPTR)ch->custom;
    ch->active = NUM_INPUTS;
}

static void Choice_Get(const struct InputChoice *ch, LONG *port, LONG *type)
{
    if (ch->active >= 0 && ch->active < NUM_INPUTS)
    {
        *port = inputs[ch->active].port;
        *type = inputs[ch->active].type;
    }
    else
    {
        *port = ch->customPort;
        *type = ch->customType;
    }
}

static const char *InputNameFor(LONG port, LONG type)
{
    LONG i;

    for (i = 0; i < NUM_INPUTS; i++)
        if (inputs[i].port == port && inputs[i].type == type)
            return inputs[i].name;
    return NULL;
}

/* ------------------------------------------------------------------ */
/* Window                                                              */

enum
{
    GID_IP = 1, GID_TEST, GID_INFO,
    GID_NATIVE, GID_TRY_NATIVE, GID_RTG, GID_TRY_RTG,
    GID_HK_R, GID_HK_N, GID_HK_S,
    GID_AUTOSW, GID_DEBOUNCE, GID_TIMEOUT, GID_REPEAT, GID_REASSERT,
    GID_SAVE, GID_USE, GID_CANCEL
};

enum { MID_DEFAULTS = 1, MID_LASTSAVED, MID_ABOUT, MID_QUIT };

static struct NewMenu newMenu[] =
{
    { NM_TITLE, (STRPTR)"Project",            NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"Reset to defaults",  (STRPTR)"D", 0, 0, (APTR)MID_DEFAULTS },
    { NM_ITEM,  (STRPTR)"Last saved",         (STRPTR)"L", 0, 0, (APTR)MID_LASTSAVED },
    { NM_ITEM,  NM_BARLABEL,                  NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"About...",           (STRPTR)"?", 0, 0, (APTR)MID_ABOUT },
    { NM_ITEM,  NM_BARLABEL,                  NULL, 0, 0, NULL },
    { NM_ITEM,  (STRPTR)"Quit",               (STRPTR)"Q", 0, 0, (APTR)MID_QUIT },
    { NM_END,   NULL,                         NULL, 0, 0, NULL }
};

#define INFO_LEN 96

static struct
{
    struct MorphConfig   cfg;
    struct InputChoice   native, rtg;

    struct Screen       *scr;
    APTR                 vi;
    struct Window       *win;
    struct Gadget       *gadList;
    struct Menu         *menu;

    struct Gadget       *gIP, *gInfo, *gNative, *gRTG;
    struct Gadget       *gHk[3];
    struct Gadget       *gAuto, *gDebounce, *gTimeout, *gRepeat, *gReassert;

    char                 info[INFO_LEN];
    BOOL                 running;
} pr;

static void Message(const char *title, const char *text, const char *arg)
{
    struct EasyStruct es;

    memset(&es, 0, sizeof(es));
    es.es_StructSize   = sizeof(es);
    es.es_Title        = (STRPTR)title;
    es.es_TextFormat   = (STRPTR)text;
    es.es_GadgetFormat = (STRPTR)"OK";
    EasyRequest(pr.win, &es, NULL, (ULONG)arg);
}

static void SetInfo(const char *text)
{
    strncpy(pr.info, text, INFO_LEN - 1);
    pr.info[INFO_LEN - 1] = '\0';
    if (pr.win)
        GT_SetGadgetAttrs(pr.gInfo, pr.win, NULL, GTTX_Text, (ULONG)pr.info, TAG_DONE);
}

static STRPTR StrOf(struct Gadget *g)
{
    return ((struct StringInfo *)g->SpecialInfo)->Buffer;
}

static LONG IntOf(struct Gadget *g)
{
    return ((struct StringInfo *)g->SpecialInfo)->LongInt;
}

/* Remove blanks at both ends, in place */
static char *Trimmed(char *s)
{
    char *end;

    while (*s == ' ' || *s == '\t')
        s++;
    end = s + strlen(s);
    while (end > s && (end[-1] == ' ' || end[-1] == '\t'))
        *--end = '\0';
    return s;
}

static void CopyField(char *dst, LONG dstlen, struct Gadget *g)
{
    char buf[128];

    strncpy(buf, (char *)StrOf(g), sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = '\0';
    strncpy(dst, Trimmed(buf), dstlen - 1);
    dst[dstlen - 1] = '\0';
}

/* Window -> pr.cfg. Nothing is checked here. */
static void ReadGadgets(void)
{
    CopyField(pr.cfg.ip,           MAX_IP_LEN,     pr.gIP);
    CopyField(pr.cfg.hotkeyRTG,    MAX_HOTKEY_LEN, pr.gHk[0]);
    CopyField(pr.cfg.hotkeyNative, MAX_HOTKEY_LEN, pr.gHk[1]);
    CopyField(pr.cfg.hotkeyShow,   MAX_HOTKEY_LEN, pr.gHk[2]);

    Choice_Get(&pr.native, &pr.cfg.nativePort, &pr.cfg.nativeType);
    Choice_Get(&pr.rtg,    &pr.cfg.rtgPort,    &pr.cfg.rtgType);

    pr.cfg.autoSwitch = (pr.gAuto->Flags & GFLG_SELECTED) != 0;
    pr.cfg.debounce   = IntOf(pr.gDebounce);
    pr.cfg.timeout    = IntOf(pr.gTimeout);
    pr.cfg.repeat     = IntOf(pr.gRepeat);
    pr.cfg.reassert   = IntOf(pr.gReassert);
}

/* pr.cfg -> window */
static void WriteGadgets(void)
{
    Choice_Set(&pr.native, pr.cfg.nativePort, pr.cfg.nativeType);
    Choice_Set(&pr.rtg,    pr.cfg.rtgPort,    pr.cfg.rtgType);

    if (!pr.win)
        return;

    GT_SetGadgetAttrs(pr.gIP, pr.win, NULL, GTST_String, (ULONG)pr.cfg.ip, TAG_DONE);
    GT_SetGadgetAttrs(pr.gHk[0], pr.win, NULL, GTST_String, (ULONG)pr.cfg.hotkeyRTG, TAG_DONE);
    GT_SetGadgetAttrs(pr.gHk[1], pr.win, NULL, GTST_String, (ULONG)pr.cfg.hotkeyNative, TAG_DONE);
    GT_SetGadgetAttrs(pr.gHk[2], pr.win, NULL, GTST_String, (ULONG)pr.cfg.hotkeyShow, TAG_DONE);
    GT_SetGadgetAttrs(pr.gNative, pr.win, NULL,
        GTCY_Labels, (ULONG)pr.native.labels, GTCY_Active, pr.native.active, TAG_DONE);
    GT_SetGadgetAttrs(pr.gRTG, pr.win, NULL,
        GTCY_Labels, (ULONG)pr.rtg.labels, GTCY_Active, pr.rtg.active, TAG_DONE);
    GT_SetGadgetAttrs(pr.gAuto, pr.win, NULL, GTCB_Checked, pr.cfg.autoSwitch, TAG_DONE);
    GT_SetGadgetAttrs(pr.gDebounce, pr.win, NULL, GTIN_Number, pr.cfg.debounce, TAG_DONE);
    GT_SetGadgetAttrs(pr.gTimeout,  pr.win, NULL, GTIN_Number, pr.cfg.timeout,  TAG_DONE);
    GT_SetGadgetAttrs(pr.gRepeat,   pr.win, NULL, GTIN_Number, pr.cfg.repeat,   TAG_DONE);
    GT_SetGadgetAttrs(pr.gReassert, pr.win, NULL, GTIN_Number, pr.cfg.reassert, TAG_DONE);
}

/* TRUE if the commodities description is one HotKey() will accept */
static BOOL HotkeyOK(const char *desc)
{
    IX ix;

    if (desc[0] == '\0')
        return TRUE;            /* empty = no hotkey */
    memset(&ix, 0, sizeof(ix));
    ix.ix_Version = IX_VERSION;
    return ParseIX((STRPTR)desc, &ix) == 0;
}

static BOOL AddressOK(void)
{
    if (pr.cfg.ip[0] == '\0' || strchr(pr.cfg.ip, ' '))
    {
        Message("MorphSwitch settings",
                "The Morph4K address is missing or contains a blank.\n\n"
                "Enter its IP address, for instance 192.168.2.6\n"
                "(the Morph4K shows it in its OSD under Network).", NULL);
        ActivateGadget(pr.gIP, pr.win, NULL);
        return FALSE;
    }
    return TRUE;
}

/* Check everything that Save/Use would write. Numbers are clamped
   exactly as MorphSwitch does when it reads the file. */
static BOOL Validate(void)
{
    static const char *what[3] = { "HDMI (RTG)", "Port A (native)", "window" };
    char  *hk[3];
    LONG   i;

    ReadGadgets();
    if (!AddressOK())
        return FALSE;

    hk[0] = pr.cfg.hotkeyRTG;
    hk[1] = pr.cfg.hotkeyNative;
    hk[2] = pr.cfg.hotkeyShow;
    for (i = 0; i < 3; i++)
    {
        if (!HotkeyOK(hk[i]))
        {
            Message("MorphSwitch settings",
                    "The %s hotkey is not a valid key description.\n\n"
                    "Use qualifiers and a key, for instance\n"
                    "\"ralt ramiga f1\" or \"ctrl lalt h\".\n"
                    "Leave the field empty for no hotkey.", what[i]);
            ActivateGadget(pr.gHk[i], pr.win, NULL);
            return FALSE;
        }
    }

    Config_Clamp(&pr.cfg);
    WriteGadgets();             /* show what was clamped */
    return TRUE;
}

static void DoTest(void)
{
    struct MorphInfo  mi;
    char              err[MAX_STATUS_LEN];
    char              line[INFO_LEN];
    const char       *name;

    ReadGadgets();
    if (!AddressOK())
        return;
    Config_Clamp(&pr.cfg);

    SetInfo("Contacting the Morph4K...");
    if (HTTP_GetInfo(&pr.cfg, &mi, err, sizeof(err)) != HTTP_OK)
    {
        SetInfo(err);
        return;
    }

    name = InputNameFor(mi.port, mi.type);
    if (name)
        snprintf(line, sizeof(line), "%s, on %s", mi.firmware, name);
    else
        snprintf(line, sizeof(line), "%s", mi.firmware);
    SetInfo(line);
}

static void DoTry(LONG input)
{
    char err[MAX_STATUS_LEN];

    ReadGadgets();
    if (!AddressOK())
        return;
    Config_Clamp(&pr.cfg);

    SetInfo("Contacting the Morph4K...");
    if (HTTP_SwitchInput(&pr.cfg, input, err, sizeof(err)) == HTTP_OK)
    {
        snprintf(err, sizeof(err), "Selected %s",
                 input == INPUT_RTG ? pr.rtg.labels[pr.rtg.active]
                                    : pr.native.labels[pr.native.active]);
    }
    SetInfo(err);
}

static void DoSave(BOOL archive)
{
    if (!Validate())
        return;
    if (!Config_SaveEx(&pr.cfg, archive))
    {
        Message("MorphSwitch settings",
                "Could not write %s", archive ? PREFS_ENVARC : PREFS_ENV);
        return;
    }
    pr.running = FALSE;
}

static void CloseGUI(void)
{
    if (pr.win)
    {
        ClearMenuStrip(pr.win);
        CloseWindow(pr.win);
        pr.win = NULL;
    }
    if (pr.menu)    { FreeMenus(pr.menu);              pr.menu = NULL; }
    if (pr.gadList) { FreeGadgets(pr.gadList);         pr.gadList = NULL; }
    if (pr.vi)      { FreeVisualInfo(pr.vi);           pr.vi = NULL; }
    if (pr.scr)     { UnlockPubScreen(NULL, pr.scr);   pr.scr = NULL; }
}

static BOOL OpenGUI(void)
{
    struct NewGadget  ng;
    struct Gadget    *gad;
    struct Screen    *scr;
    struct RastPort   rp;
    LONG              fontH, rowH, gadH, top, left, margin, gap;
    LONG              labelW, fieldW, btnW, numW, colW, innerW, winW, winH, w, i;
    static const char *labels[] =
    {
        "Morph4K address:", "Device:", "Native screens:", "RTG screens:",
        "HDMI hotkey:", "Port A hotkey:", "Window hotkey:", "Auto-switch:",
        "Debounce (s):", "Repeat sends:"
    };
    static const char *right[] = { "Timeout (s):", "Reassert (s):" };

    scr = pr.scr = LockPubScreen(NULL);
    if (!scr)
        return FALSE;
    pr.vi = GetVisualInfo(scr, TAG_DONE);
    if (!pr.vi)
        return FALSE;

    /* Measure with the screen font, which may be proportional */
    InitRastPort(&rp);
    SetFont(&rp, scr->RastPort.Font);
    fontH  = scr->RastPort.Font->tf_YSize;
    gadH   = fontH + 6;
    rowH   = gadH + 4;
    margin = 10;
    gap    = 6;

    labelW = 0;
    for (i = 0; i < (LONG)(sizeof(labels) / sizeof(labels[0])); i++)
    {
        w = TextLength(&rp, (STRPTR)labels[i], strlen(labels[i]));
        if (w > labelW) labelW = w;
    }
    labelW += 8;

    /* Wide enough for the longest input name plus the cycle glyph */
    fieldW = 0;
    for (i = 0; i < NUM_INPUTS; i++)
    {
        w = TextLength(&rp, (STRPTR)inputs[i].name, strlen(inputs[i].name));
        if (w > fieldW) fieldW = w;
    }
    fieldW += 44;

    btnW = TextLength(&rp, (STRPTR)"Test", 4);
    w    = TextLength(&rp, (STRPTR)"Try", 3);
    if (w > btnW) btnW = w;
    btnW += 20;

    numW = TextLength(&rp, (STRPTR)"00000", 5) + 16;
    colW = 0;
    for (i = 0; i < 2; i++)
    {
        w = TextLength(&rp, (STRPTR)right[i], strlen(right[i]));
        if (w > colW) colW = w;
    }
    colW += 8;

    innerW = labelW + fieldW + gap + btnW;
    w = labelW + numW + gap * 2 + colW + numW;
    if (w > innerW)
    {
        fieldW += w - innerW;
        innerW  = w;
    }

    left = scr->WBorLeft + margin;
    top  = scr->WBorTop + scr->Font->ta_YSize + 1 + margin;
    winW = left + innerW + margin + scr->WBorRight;

    gad = CreateContext(&pr.gadList);
    if (!gad)
        return FALSE;

    memset(&ng, 0, sizeof(ng));
    ng.ng_TextAttr   = scr->Font;
    ng.ng_VisualInfo = pr.vi;
    ng.ng_Height     = gadH;

    /* Address + Test */
    ng.ng_Flags      = PLACETEXT_LEFT;
    ng.ng_LeftEdge   = left + labelW;
    ng.ng_TopEdge    = top;
    ng.ng_Width      = fieldW;
    ng.ng_GadgetText = (STRPTR)labels[0];
    ng.ng_GadgetID   = GID_IP;
    gad = pr.gIP = CreateGadget(STRING_KIND, gad, &ng,
        GTST_String, (ULONG)pr.cfg.ip, GTST_MaxChars, MAX_IP_LEN - 1, TAG_DONE);

    ng.ng_Flags      = PLACETEXT_IN;
    ng.ng_LeftEdge   = left + labelW + fieldW + gap;
    ng.ng_Width      = btnW;
    ng.ng_GadgetText = (STRPTR)"Test";
    ng.ng_GadgetID   = GID_TEST;
    gad = CreateGadget(BUTTON_KIND, gad, &ng, TAG_DONE);

    /* Result line of Test / Try */
    ng.ng_Flags      = PLACETEXT_LEFT;
    ng.ng_LeftEdge   = left + labelW;
    ng.ng_TopEdge   += rowH;
    ng.ng_Width      = fieldW + gap + btnW;
    ng.ng_GadgetText = (STRPTR)labels[1];
    ng.ng_GadgetID   = GID_INFO;
    gad = pr.gInfo = CreateGadget(TEXT_KIND, gad, &ng,
        GTTX_Text, (ULONG)pr.info, GTTX_Border, TRUE, GTTX_Clipped, TRUE, TAG_DONE);

    /* Inputs */
    ng.ng_TopEdge   += rowH + fontH / 2;
    ng.ng_Width      = fieldW;
    ng.ng_GadgetText = (STRPTR)labels[2];
    ng.ng_GadgetID   = GID_NATIVE;
    gad = pr.gNative = CreateGadget(CYCLE_KIND, gad, &ng,
        GTCY_Labels, (ULONG)pr.native.labels, GTCY_Active, pr.native.active, TAG_DONE);

    ng.ng_Flags      = PLACETEXT_IN;
    ng.ng_LeftEdge   = left + labelW + fieldW + gap;
    ng.ng_Width      = btnW;
    ng.ng_GadgetText = (STRPTR)"Try";
    ng.ng_GadgetID   = GID_TRY_NATIVE;
    gad = CreateGadget(BUTTON_KIND, gad, &ng, TAG_DONE);

    ng.ng_Flags      = PLACETEXT_LEFT;
    ng.ng_LeftEdge   = left + labelW;
    ng.ng_TopEdge   += rowH;
    ng.ng_Width      = fieldW;
    ng.ng_GadgetText = (STRPTR)labels[3];
    ng.ng_GadgetID   = GID_RTG;
    gad = pr.gRTG = CreateGadget(CYCLE_KIND, gad, &ng,
        GTCY_Labels, (ULONG)pr.rtg.labels, GTCY_Active, pr.rtg.active, TAG_DONE);

    ng.ng_Flags      = PLACETEXT_IN;
    ng.ng_LeftEdge   = left + labelW + fieldW + gap;
    ng.ng_Width      = btnW;
    ng.ng_GadgetText = (STRPTR)"Try";
    ng.ng_GadgetID   = GID_TRY_RTG;
    gad = CreateGadget(BUTTON_KIND, gad, &ng, TAG_DONE);

    /* Hotkeys */
    ng.ng_Flags      = PLACETEXT_LEFT;
    ng.ng_LeftEdge   = left + labelW;
    ng.ng_Width      = fieldW + gap + btnW;
    ng.ng_TopEdge   += rowH + fontH / 2;
    ng.ng_GadgetText = (STRPTR)labels[4];
    ng.ng_GadgetID   = GID_HK_R;
    gad = pr.gHk[0] = CreateGadget(STRING_KIND, gad, &ng,
        GTST_String, (ULONG)pr.cfg.hotkeyRTG, GTST_MaxChars, MAX_HOTKEY_LEN - 1, TAG_DONE);

    ng.ng_TopEdge   += rowH;
    ng.ng_GadgetText = (STRPTR)labels[5];
    ng.ng_GadgetID   = GID_HK_N;
    gad = pr.gHk[1] = CreateGadget(STRING_KIND, gad, &ng,
        GTST_String, (ULONG)pr.cfg.hotkeyNative, GTST_MaxChars, MAX_HOTKEY_LEN - 1, TAG_DONE);

    ng.ng_TopEdge   += rowH;
    ng.ng_GadgetText = (STRPTR)labels[6];
    ng.ng_GadgetID   = GID_HK_S;
    gad = pr.gHk[2] = CreateGadget(STRING_KIND, gad, &ng,
        GTST_String, (ULONG)pr.cfg.hotkeyShow, GTST_MaxChars, MAX_HOTKEY_LEN - 1, TAG_DONE);

    /* Behaviour */
    ng.ng_TopEdge   += rowH + fontH / 2;
    ng.ng_GadgetText = (STRPTR)labels[7];
    ng.ng_GadgetID   = GID_AUTOSW;
    gad = pr.gAuto = CreateGadget(CHECKBOX_KIND, gad, &ng,
        GTCB_Checked, pr.cfg.autoSwitch, TAG_DONE);

    ng.ng_TopEdge   += rowH;
    ng.ng_Width      = numW;
    ng.ng_GadgetText = (STRPTR)labels[8];
    ng.ng_GadgetID   = GID_DEBOUNCE;
    gad = pr.gDebounce = CreateGadget(INTEGER_KIND, gad, &ng,
        GTIN_Number, pr.cfg.debounce, GTIN_MaxChars, 4, TAG_DONE);

    ng.ng_LeftEdge   = left + innerW - numW;
    ng.ng_GadgetText = (STRPTR)right[0];
    ng.ng_GadgetID   = GID_TIMEOUT;
    gad = pr.gTimeout = CreateGadget(INTEGER_KIND, gad, &ng,
        GTIN_Number, pr.cfg.timeout, GTIN_MaxChars, 4, TAG_DONE);

    ng.ng_TopEdge   += rowH;
    ng.ng_LeftEdge   = left + labelW;
    ng.ng_GadgetText = (STRPTR)labels[9];
    ng.ng_GadgetID   = GID_REPEAT;
    gad = pr.gRepeat = CreateGadget(INTEGER_KIND, gad, &ng,
        GTIN_Number, pr.cfg.repeat, GTIN_MaxChars, 4, TAG_DONE);

    ng.ng_LeftEdge   = left + innerW - numW;
    ng.ng_GadgetText = (STRPTR)right[1];
    ng.ng_GadgetID   = GID_REASSERT;
    gad = pr.gReassert = CreateGadget(INTEGER_KIND, gad, &ng,
        GTIN_Number, pr.cfg.reassert, GTIN_MaxChars, 4, TAG_DONE);

    /* Save / Use / Cancel */
    w = (innerW - 2 * gap) / 3;
    ng.ng_Flags      = PLACETEXT_IN;
    ng.ng_TopEdge   += rowH + fontH;
    ng.ng_Width      = w;
    ng.ng_LeftEdge   = left;
    ng.ng_GadgetText = (STRPTR)"Save";
    ng.ng_GadgetID   = GID_SAVE;
    gad = CreateGadget(BUTTON_KIND, gad, &ng, TAG_DONE);

    ng.ng_LeftEdge   = left + (innerW - w) / 2;
    ng.ng_GadgetText = (STRPTR)"Use";
    ng.ng_GadgetID   = GID_USE;
    gad = CreateGadget(BUTTON_KIND, gad, &ng, TAG_DONE);

    ng.ng_LeftEdge   = left + innerW - w;
    ng.ng_GadgetText = (STRPTR)"Cancel";
    ng.ng_GadgetID   = GID_CANCEL;
    gad = CreateGadget(BUTTON_KIND, gad, &ng, TAG_DONE);

    if (!gad)
        return FALSE;

    winH = ng.ng_TopEdge + gadH + margin + scr->WBorBottom;

    pr.menu = CreateMenus(newMenu, TAG_DONE);
    if (!pr.menu || !LayoutMenus(pr.menu, pr.vi, GTMN_NewLookMenus, TRUE, TAG_DONE))
        return FALSE;

    pr.win = OpenWindowTags(NULL,
        WA_Title,        (ULONG)"MorphSwitch settings",
        WA_PubScreen,    (ULONG)scr,
        WA_Left,         (scr->Width  - winW) / 2,
        WA_Top,          (scr->Height - winH) / 3,
        WA_Width,        winW,
        WA_Height,       winH,
        WA_Gadgets,      (ULONG)pr.gadList,
        WA_IDCMP,        IDCMP_CLOSEWINDOW | IDCMP_REFRESHWINDOW | IDCMP_MENUPICK |
                         BUTTONIDCMP | STRINGIDCMP | CYCLEIDCMP | CHECKBOXIDCMP |
                         INTEGERIDCMP | TEXTIDCMP,
        WA_Flags,        WFLG_CLOSEGADGET | WFLG_DRAGBAR | WFLG_DEPTHGADGET |
                         WFLG_ACTIVATE | WFLG_SIMPLE_REFRESH | WFLG_NEWLOOKMENUS,
        WA_AutoAdjust,   TRUE,
        TAG_DONE);
    if (!pr.win)
        return FALSE;

    SetMenuStrip(pr.win, pr.menu);
    GT_RefreshWindow(pr.win, NULL);
    return TRUE;
}

static void HandleMenu(UWORD code)
{
    struct MenuItem *item;

    while (code != MENUNULL && pr.running)
    {
        item = ItemAddress(pr.menu, code);
        if (!item)
            break;

        switch ((LONG)GTMENUITEM_USERDATA(item))
        {
            case MID_DEFAULTS:
                Config_Defaults(&pr.cfg);
                WriteGadgets();
                SetInfo("Defaults; not saved yet");
                break;

            case MID_LASTSAVED:
                Config_LoadEx(&pr.cfg, FALSE);
                WriteGadgets();
                SetInfo("Settings as last saved");
                break;

            case MID_ABOUT:
                Message("About MorphSwitch settings",
                        "MorphSwitchPrefs " MS_VERSTRING " (" MS_DATE ")\n\n"
                        "Settings for MorphSwitch and MorphCmd, which keep a\n"
                        "Morph4K on the right input for RTG and native screens.\n\n"
                        "Settings file: %s", PREFS_ENVARC);
                break;

            case MID_QUIT:
                pr.running = FALSE;
                break;
        }
        code = item->NextSelect;
    }
}

static void HandleIDCMP(void)
{
    struct IntuiMessage *msg;
    struct Gadget       *gad;
    ULONG                class;
    UWORD                code, gadID;

    while (pr.running && (msg = GT_GetIMsg(pr.win->UserPort)))
    {
        class = msg->Class;
        code  = msg->Code;
        gadID = 0;
        if (class == IDCMP_GADGETUP)
        {
            gad   = (struct Gadget *)msg->IAddress;
            gadID = gad->GadgetID;
        }
        GT_ReplyIMsg(msg);

        switch (class)
        {
            case IDCMP_CLOSEWINDOW:
                pr.running = FALSE;
                break;

            case IDCMP_REFRESHWINDOW:
                GT_BeginRefresh(pr.win);
                GT_EndRefresh(pr.win, TRUE);
                break;

            case IDCMP_MENUPICK:
                HandleMenu(code);
                break;

            case IDCMP_GADGETUP:
                switch (gadID)
                {
                    case GID_NATIVE:     pr.native.active = code;  break;
                    case GID_RTG:        pr.rtg.active    = code;  break;
                    case GID_TEST:       DoTest();                 break;
                    case GID_TRY_NATIVE: DoTry(INPUT_NATIVE);      break;
                    case GID_TRY_RTG:    DoTry(INPUT_RTG);         break;
                    case GID_SAVE:       DoSave(TRUE);             break;
                    case GID_USE:        DoSave(FALSE);            break;
                    case GID_CANCEL:     pr.running = FALSE;       break;
                }
                break;
        }
    }
}

int main(void)
{
    int rc = RETURN_FAIL;

    memset(&pr, 0, sizeof(pr));

    IntuitionBase = (struct IntuitionBase *)OpenLibrary("intuition.library", 37);
    GfxBase       = (struct GfxBase *)OpenLibrary("graphics.library", 37);
    GadToolsBase  = OpenLibrary("gadtools.library", 37);
    CxBase        = OpenLibrary("commodities.library", 37);
    if (!IntuitionBase || !GfxBase || !GadToolsBase || !CxBase)
        goto exit;

    /* Does not create the file: Cancel must leave nothing behind */
    if (Config_LoadEx(&pr.cfg, FALSE))
        strcpy(pr.info, "Press Test to look for the Morph4K");
    else
        strcpy(pr.info, "No settings file yet; these are the defaults");

    Choice_Set(&pr.native, pr.cfg.nativePort, pr.cfg.nativeType);
    Choice_Set(&pr.rtg,    pr.cfg.rtgPort,    pr.cfg.rtgType);

    if (!OpenGUI())
    {
        if (IntuitionBase)
            DisplayBeep(NULL);
        goto exit;
    }

    pr.running = TRUE;
    while (pr.running)
    {
        ULONG sigs = Wait((1L << pr.win->UserPort->mp_SigBit) | SIGBREAKF_CTRL_C);

        if (sigs & SIGBREAKF_CTRL_C)
            pr.running = FALSE;
        else
            HandleIDCMP();
    }
    rc = RETURN_OK;

exit:
    CloseGUI();
    if (CxBase)        CloseLibrary(CxBase);
    if (GadToolsBase)  CloseLibrary(GadToolsBase);
    if (GfxBase)       CloseLibrary((struct Library *)GfxBase);
    if (IntuitionBase) CloseLibrary((struct Library *)IntuitionBase);
    return rc;
}
