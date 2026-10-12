/*
 * rtg.c -- is the front screen an RTG screen or a native one?
 *
 * Only the frontmost screen matters: it is the one the graphics
 * system is actually displaying, so it decides which Morph4K input
 * carries a picture.
 *
 * With Picasso96 the answer comes from p96GetModeIDAttr(P96IDA_ISP96),
 * which is what the API provides for exactly this question and works
 * for any mode ID (including the Z3660's 0x00005012, which defeats
 * "RTG mode IDs are > 0xFFFF" guesses).
 *
 * Without Picasso96 a mode is native if its monitor ID is one of the
 * chipset monitors defined in <graphics/modeid.h>. Anything else is
 * assumed to come from a graphics card.
 */

#include <exec/types.h>
#include <intuition/intuitionbase.h>
#include <graphics/modeid.h>
#include <graphics/displayinfo.h>

#include <proto/intuition.h>
#include <proto/graphics.h>
#include <proto/Picasso96.h>

#include "MorphSwitch.h"

static BOOL IsNativeMonitor(ULONG modeID)
{
    switch (modeID & MONITOR_ID_MASK)
    {
        case DEFAULT_MONITOR_ID:
        case NTSC_MONITOR_ID:
        case PAL_MONITOR_ID:
        case VGA_MONITOR_ID:
        case A2024_MONITOR_ID:
        case PROTO_MONITOR_ID:
        case EURO72_MONITOR_ID:
        case EURO36_MONITOR_ID:
        case SUPER72_MONITOR_ID:
        case DBLNTSC_MONITOR_ID:
        case DBLPAL_MONITOR_ID:
            return TRUE;
    }
    return FALSE;
}

LONG RTG_FrontScreenInput(void)
{
    struct Screen *scr;
    ULONG          lock;
    ULONG          modeID = INVALID_ID;

    /* Hold IBase only while touching the screen list; GetVPModeID() is
       a graphics.library call and is fine under the lock. */
    lock = LockIBase(0);
    scr = IntuitionBase->FirstScreen;
    if (scr)
        modeID = GetVPModeID(&scr->ViewPort);
    UnlockIBase(lock);

    /* No screens at all (e.g. mid screen-mode change): don't guess. */
    if (modeID == (ULONG)INVALID_ID)
        return INPUT_UNKNOWN;

    if (P96Base)
        return p96GetModeIDAttr(modeID, P96IDA_ISP96) ? INPUT_RTG : INPUT_NATIVE;

    return IsNativeMonitor(modeID) ? INPUT_NATIVE : INPUT_RTG;
}
