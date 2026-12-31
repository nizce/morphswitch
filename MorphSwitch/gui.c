/*
 * gui.c -- GadTools status window
 *
 * All text is in TEXT_KIND gadgets, so it uses the screen font, is
 * refreshed by GadTools and needs no RastPort drawing. The layout is
 * computed from the font metrics of the public screen.
 */

#include <exec/types.h>
#include <intuition/intuition.h>
#include <intuition/screens.h>
#include <libraries/gadtools.h>

#include <proto/exec.h>
#include <proto/intuition.h>
#include <proto/gadtools.h>
#include <proto/graphics.h>

#include <string.h>

#include "MorphSwitch.h"

#define MARGIN       8
#define LABEL_COL    15        /* label width in characters */
#define VALUE_COL    26        /* value width in characters */

static const char *InputName(LONG input, BOOL isMorph)
{
    switch (input)
    {
        case INPUT_RTG:    return isMorph ? "HDMI (RTG)"     : "RTG (graphics card)";
        case INPUT_NATIVE: return isMorph ? "Port A (RGBHV)" : "Native chipset";
        default:           return "Unknown";
    }
}

static void FreeGUI(struct MorphSwitch *ms)
{
    if (ms->win)       { CloseWindow(ms->win);                 ms->win = NULL; }
    if (ms->gadList)   { FreeGadgets(ms->gadList);             ms->gadList = NULL; }
    if (ms->visInfo)   { FreeVisualInfo(ms->visInfo);          ms->visInfo = NULL; }
    if (ms->pubScreen) { UnlockPubScreen(NULL, ms->pubScreen); ms->pubScreen = NULL; }
    ms->gadDisplay = ms->gadMorph = ms->gadStatus = ms->gadAuto = NULL;
    ms->gadHotkey[0] = ms->gadHotkey[1] = ms->gadHotkey[2] = NULL;
}

BOOL GUI_Open(struct MorphSwitch *ms)
{
    struct NewGadget  ng;
    struct Gadget    *gad;
    struct Screen    *scr;
    LONG              fontH, fontW, rowH, top, labelW, valueW, winW, winH;

    if (ms->win)
    {
        /* Already open: bring it to the user instead */
        WindowToFront(ms->win);
        ActivateWindow(ms->win);
        return TRUE;
    }

    scr = ms->pubScreen = LockPubScreen(NULL);
    if (!scr)
        return FALSE;

    ms->visInfo = GetVisualInfo(scr, TAG_DONE);
    if (!ms->visInfo)
        goto fail;

    fontH  = scr->RastPort.TxHeight;
    fontW  = scr->RastPort.TxWidth;
    rowH   = fontH + 8;
    labelW = LABEL_COL * fontW;
    valueW = VALUE_COL * fontW;
    winW   = MARGIN + labelW + valueW + MARGIN;
    top    = scr->WBorTop + scr->Font->ta_YSize + 1 + MARGIN;

    gad = CreateContext(&ms->gadList);
    if (!gad)
        goto fail;

    memset(&ng, 0, sizeof(ng));
    ng.ng_TextAttr   = scr->Font;
    ng.ng_VisualInfo = ms->visInfo;
    ng.ng_Flags      = PLACETEXT_LEFT;
    ng.ng_LeftEdge   = MARGIN + labelW;
    ng.ng_Width      = valueW;
    ng.ng_Height     = fontH + 6;

    ng.ng_TopEdge    = top;
    ng.ng_GadgetText = (STRPTR)"Front screen:";
    ng.ng_GadgetID   = GID_DISPLAY;
    gad = ms->gadDisplay = CreateGadget(TEXT_KIND, gad, &ng,
        GTTX_Text, (ULONG)InputName(ms->display, FALSE), GTTX_Border, TRUE, TAG_DONE);

    ng.ng_TopEdge   += rowH;
    ng.ng_GadgetText = (STRPTR)"Morph4K input:";
    ng.ng_GadgetID   = GID_MORPH;
    gad = ms->gadMorph = CreateGadget(TEXT_KIND, gad, &ng,
        GTTX_Text, (ULONG)InputName(ms->current, TRUE), GTTX_Border, TRUE, TAG_DONE);

    ng.ng_TopEdge   += rowH;
    ng.ng_GadgetText = (STRPTR)"Status:";
    ng.ng_GadgetID   = GID_STATUS;
    gad = ms->gadStatus = CreateGadget(TEXT_KIND, gad, &ng,
        GTTX_Text, (ULONG)ms->statusText, GTTX_Border, TRUE, GTTX_Clipped, TRUE, TAG_DONE);

    ng.ng_TopEdge   += rowH + fontH / 2;
    ng.ng_GadgetText = (STRPTR)"Auto-switch:";
    ng.ng_GadgetID   = GID_AUTO;
    gad = ms->gadAuto = CreateGadget(CHECKBOX_KIND, gad, &ng,
        GTCB_Checked, ms->autoEnabled, TAG_DONE);

    ng.ng_TopEdge   += rowH + fontH / 2;
    ng.ng_Flags      = PLACETEXT_IN;
    ng.ng_GadgetText = (STRPTR)"Switch to HDMI (RTG)";
    ng.ng_GadgetID   = GID_BTN_RTG;
    gad = CreateGadget(BUTTON_KIND, gad, &ng, TAG_DONE);

    ng.ng_TopEdge   += rowH;
    ng.ng_GadgetText = (STRPTR)"Switch to Port A (native)";
    ng.ng_GadgetID   = GID_BTN_NATIVE;
    gad = CreateGadget(BUTTON_KIND, gad, &ng, TAG_DONE);

    ng.ng_TopEdge   += rowH + fontH / 2;
    ng.ng_Flags      = PLACETEXT_LEFT;
    ng.ng_GadgetText = (STRPTR)"HDMI hotkey:";
    ng.ng_GadgetID   = GID_HK_RTG;
    gad = ms->gadHotkey[0] = CreateGadget(TEXT_KIND, gad, &ng, GTTX_Text, (ULONG)ms->cfg.hotkeyRTG, TAG_DONE);

    ng.ng_TopEdge   += rowH;
    ng.ng_GadgetText = (STRPTR)"Port A hotkey:";
    ng.ng_GadgetID   = GID_HK_NATIVE;
    gad = ms->gadHotkey[1] = CreateGadget(TEXT_KIND, gad, &ng, GTTX_Text, (ULONG)ms->cfg.hotkeyNative, TAG_DONE);

    ng.ng_TopEdge   += rowH;
    ng.ng_GadgetText = (STRPTR)"Window hotkey:";
    ng.ng_GadgetID   = GID_HK_SHOW;
    gad = ms->gadHotkey[2] = CreateGadget(TEXT_KIND, gad, &ng, GTTX_Text, (ULONG)ms->cfg.hotkeyShow, TAG_DONE);

    ng.ng_TopEdge   += rowH + fontH / 2;
    ng.ng_Flags      = PLACETEXT_IN;
    ng.ng_GadgetText = (STRPTR)"Settings...";
    ng.ng_GadgetID   = GID_BTN_PREFS;
    gad = CreateGadget(BUTTON_KIND, gad, &ng, TAG_DONE);

    if (!gad)
        goto fail;

    winH = ng.ng_TopEdge + ng.ng_Height + MARGIN;

    ms->win = OpenWindowTags(NULL,
        WA_Title,        (ULONG)"MorphSwitch",
        WA_PubScreen,    (ULONG)scr,
        WA_Left,         (scr->Width  - winW) / 2,
        WA_Top,          (scr->Height - winH) / 3,
        WA_Width,        winW,
        WA_Height,       winH,
        WA_Gadgets,      (ULONG)ms->gadList,
        WA_IDCMP,        IDCMP_CLOSEWINDOW | IDCMP_GADGETUP | IDCMP_REFRESHWINDOW,
        WA_Flags,        WFLG_CLOSEGADGET | WFLG_DRAGBAR | WFLG_DEPTHGADGET |
                         WFLG_ACTIVATE | WFLG_SIMPLE_REFRESH,
        WA_AutoAdjust,   TRUE,
        TAG_DONE);
    if (!ms->win)
        goto fail;

    GT_RefreshWindow(ms->win, NULL);
    return TRUE;

fail:
    FreeGUI(ms);
    return FALSE;
}

void GUI_Close(struct MorphSwitch *ms)
{
    FreeGUI(ms);
}

void GUI_Update(struct MorphSwitch *ms)
{
    if (!ms->win)
        return;

    GT_SetGadgetAttrs(ms->gadDisplay, ms->win, NULL,
        GTTX_Text, (ULONG)InputName(ms->display, FALSE), TAG_DONE);
    GT_SetGadgetAttrs(ms->gadMorph, ms->win, NULL,
        GTTX_Text, (ULONG)InputName(ms->current, TRUE), TAG_DONE);
    GT_SetGadgetAttrs(ms->gadStatus, ms->win, NULL,
        GTTX_Text, (ULONG)ms->statusText, TAG_DONE);
    GT_SetGadgetAttrs(ms->gadAuto, ms->win, NULL,
        GTCB_Checked, ms->autoEnabled, TAG_DONE);

    /* The hotkeys change when the prefs file is reloaded */
    GT_SetGadgetAttrs(ms->gadHotkey[0], ms->win, NULL,
        GTTX_Text, (ULONG)ms->cfg.hotkeyRTG, TAG_DONE);
    GT_SetGadgetAttrs(ms->gadHotkey[1], ms->win, NULL,
        GTTX_Text, (ULONG)ms->cfg.hotkeyNative, TAG_DONE);
    GT_SetGadgetAttrs(ms->gadHotkey[2], ms->win, NULL,
        GTTX_Text, (ULONG)ms->cfg.hotkeyShow, TAG_DONE);
}

void GUI_HandleIDCMP(struct MorphSwitch *ms)
{
    struct IntuiMessage *msg;
    struct Gadget       *gad;
    ULONG                class;
    UWORD                gadID = 0;
    BOOL                 checked = FALSE;

    while (ms->win && (msg = GT_GetIMsg(ms->win->UserPort)))
    {
        class = msg->Class;
        if (class == IDCMP_GADGETUP)
        {
            gad     = (struct Gadget *)msg->IAddress;
            gadID   = gad->GadgetID;
            checked = (gad->Flags & GFLG_SELECTED) != 0;
        }
        GT_ReplyIMsg(msg);

        switch (class)
        {
            case IDCMP_CLOSEWINDOW:
                GUI_Close(ms);
                break;

            case IDCMP_REFRESHWINDOW:
                GT_BeginRefresh(ms->win);
                GT_EndRefresh(ms->win, TRUE);
                break;

            case IDCMP_GADGETUP:
                switch (gadID)
                {
                    case GID_BTN_RTG:    Switch_Request(ms, INPUT_RTG);    break;
                    case GID_BTN_NATIVE: Switch_Request(ms, INPUT_NATIVE); break;
                    case GID_AUTO:       Switch_SetAuto(ms, checked);      break;
                    case GID_BTN_PREFS:  Prefs_Launch(ms);                 break;
                }
                break;
        }
    }
}
