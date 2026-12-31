/*
 * mkicons.c -- write the .info files of the MorphSwitch distribution
 *
 * Run once on an Amiga (icon.library writes the files, so their format
 * is whatever Workbench expects); the results are kept in Install/icons
 * and only need to be made again when an image or tooltype changes:
 *
 *   mkicons <drawer>
 *
 * writes MorphSwitch.info, MorphSwitchPrefs.info,
 * Install-MorphSwitch.info, ReadMe.info and Drawer.info (the icon of
 * the distribution drawer itself) into <drawer>.
 *
 * The images are four-colour (two bitplanes), drawn for the standard
 * Workbench palette: 0 grey, 1 black, 2 white, 3 blue.
 *
 * Build: m68k-amigaos-gcc -O2 -m68030 -msoft-float -noixemul
 *        -o mkicons mkicons.c -lamiga
 */

#include <exec/types.h>
#include <exec/memory.h>
#include <dos/dos.h>
#include <intuition/intuition.h>
#include <workbench/workbench.h>

#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/icon.h>

#include <string.h>
#include <stdio.h>

struct Library *IconBase = NULL;

#define W 48
#define H 22
#define WORDS ((W + 15) / 16)

static UBYTE pix[H][W];

static void Clear(void)                         { memset(pix, 0, sizeof(pix)); }
static void Dot(LONG x, LONG y, UBYTE c)        { if (x >= 0 && x < W && y >= 0 && y < H) pix[y][x] = c; }

static void Box(LONG x0, LONG y0, LONG x1, LONG y1, UBYTE c)
{
    LONG x, y;
    for (y = y0; y <= y1; y++)
        for (x = x0; x <= x1; x++)
            Dot(x, y, c);
}

static void Frame(LONG x0, LONG y0, LONG x1, LONG y1, UBYTE c)
{
    Box(x0, y0, x1, y0, c); Box(x0, y1, x1, y1, c);
    Box(x0, y0, x0, y1, c); Box(x1, y0, x1, y1, c);
}

/* A monitor: black frame, blue screen, a foot */
static void Monitor(void)
{
    Clear();
    Box(3, 0, 44, 16, 1);
    Box(5, 1, 42, 15, 2);
    Box(7, 2, 40, 14, 1);
    Box(8, 3, 39, 13, 3);
    Box(20, 17, 27, 18, 1);
    Box(13, 19, 34, 20, 1);
    Box(14, 19, 33, 19, 2);
}

/* Arrow pointing right (dir 1) or left (dir -1), tip at x */
static void Arrow(LONG x, LONG y, LONG dir, UBYTE c)
{
    LONG i;
    Box(dir > 0 ? x - 13 : x, y, dir > 0 ? x : x + 13, y + 1, c);
    for (i = 0; i < 4; i++)
        Box(x - dir * i, y - i, x - dir * i - dir, y + 1 + i, c);
}

static void DrawSwitch(void)
{
    Monitor();
    Arrow(34, 5, 1, 2);
    Arrow(13, 10, -1, 2);
}

static void DrawPrefs(void)
{
    LONG i;
    static const LONG knob[3] = { 16, 30, 22 };

    Monitor();
    for (i = 0; i < 3; i++)
    {
        Box(11, 4 + i * 4, 36, 4 + i * 4, 2);
        Box(knob[i], 3 + i * 4, knob[i] + 2, 5 + i * 4, 2);
        Frame(knob[i] - 1, 3 + i * 4 - 1, knob[i] + 3, 5 + i * 4 + 1, 1);
        Box(knob[i], 3 + i * 4, knob[i] + 2, 5 + i * 4, 2);
    }
}

static void DrawInstall(void)
{
    LONG i;

    Monitor();
    Box(22, 3, 25, 8, 2);                       /* arrow down into the screen */
    for (i = 0; i < 5; i++)
        Box(19 + i, 8 + i, 28 - i, 8 + i, 2);
}

static void DrawReadMe(void)
{
    LONG y;

    Clear();
    Box(8, 0, 39, 21, 1);
    Box(9, 1, 38, 20, 2);
    for (y = 4; y <= 17; y += 3)
        Box(13, y, (y == 16) ? 26 : 34, y, 1);
    Box(13, 3, 20, 4, 3);
}

static void DrawDrawer(void)
{
    Clear();
    Box(2, 6, 45, 21, 1);
    Box(3, 7, 44, 20, 2);
    Box(4, 8, 44, 20, 3);
    Box(18, 12, 29, 15, 1);
    Box(19, 13, 28, 14, 2);
    Box(6, 2, 41, 5, 1);                        /* what sticks out of it */
    Box(7, 3, 40, 5, 2);
    Arrow(31, 4, 1, 1);
}

/* Chunky -> two bitplanes, one after the other */
static UWORD *planes;

static void ToPlanes(void)
{
    LONG x, y, p;

    memset(planes, 0, 2 * H * WORDS * sizeof(UWORD));
    for (p = 0; p < 2; p++)
        for (y = 0; y < H; y++)
            for (x = 0; x < W; x++)
                if (pix[y][x] & (1 << p))
                    planes[p * H * WORDS + y * WORDS + x / 16] |= 0x8000 >> (x % 16);
}

static BOOL Put(const char *dir, const char *name, UBYTE type,
                const char *deftool, const char **tooltypes, LONG stack)
{
    struct DiskObject  dob;
    struct Image       img;
    struct DrawerData  dd;
    char               path[256];

    ToPlanes();

    memset(&img, 0, sizeof(img));
    img.Width     = W;
    img.Height    = H;
    img.Depth     = 2;
    img.ImageData = planes;
    img.PlanePick = 3;

    memset(&dob, 0, sizeof(dob));
    dob.do_Magic   = WB_DISKMAGIC;
    dob.do_Version = WB_DISKVERSION;
    dob.do_Gadget.Width        = W;
    dob.do_Gadget.Height       = H + 1;
    dob.do_Gadget.Flags        = GFLG_GADGIMAGE | GFLG_GADGHCOMP;
    dob.do_Gadget.Activation   = GACT_RELVERIFY | GACT_IMMEDIATE;
    dob.do_Gadget.GadgetType   = GTYP_BOOLGADGET;
    dob.do_Gadget.GadgetRender = &img;
    dob.do_Gadget.UserData     = (APTR)WB_DISKREVISION;
    dob.do_Type        = type;
    dob.do_DefaultTool = (STRPTR)deftool;
    dob.do_ToolTypes   = (STRPTR *)tooltypes;
    dob.do_CurrentX    = NO_ICON_POSITION;
    dob.do_CurrentY    = NO_ICON_POSITION;
    dob.do_StackSize   = stack;

    if (type == WBDRAWER)
    {
        memset(&dd, 0, sizeof(dd));
        dd.dd_NewWindow.LeftEdge    = 60;
        dd.dd_NewWindow.TopEdge     = 40;
        dd.dd_NewWindow.Width       = 420;
        dd.dd_NewWindow.Height      = 150;
        dd.dd_NewWindow.DetailPen   = 255;
        dd.dd_NewWindow.BlockPen    = 255;
        dd.dd_NewWindow.Flags       = WFLG_SIZEGADGET | WFLG_DRAGBAR | WFLG_DEPTHGADGET |
                                      WFLG_CLOSEGADGET | WFLG_SIZEBRIGHT | WFLG_SIZEBBOTTOM |
                                      WFLG_SIMPLE_REFRESH | WFLG_REPORTMOUSE;
        dd.dd_NewWindow.MinWidth    = 90;
        dd.dd_NewWindow.MinHeight   = 65;
        dd.dd_NewWindow.MaxWidth    = 65535;
        dd.dd_NewWindow.MaxHeight   = 65535;
        dd.dd_NewWindow.Type        = WBENCHSCREEN;
        dob.do_DrawerData = &dd;
    }

    snprintf(path, sizeof(path), "%s", dir);
    AddPart((STRPTR)path, (STRPTR)name, sizeof(path));
    if (!PutDiskObject((STRPTR)path, &dob))
    {
        Printf((STRPTR)"mkicons: cannot write %s.info\n", (ULONG)path);
        return FALSE;
    }
    Printf((STRPTR)"%s.info\n", (ULONG)path);
    return TRUE;
}

int main(int argc, char **argv)
{
    /* DONOTWAIT: Workbench must not wait for a WBStartup program that
       never returns. The CX_ ones are read by MorphSwitch itself. */
    static const char *ttSwitch[]  = { "DONOTWAIT", "CX_POPUP=NO", "CX_PRIORITY=0", NULL };
    static const char *ttNone[]    = { NULL };
    static const char *ttInstall[] = { "APPNAME=MorphSwitch", "MINUSER=NOVICE",
                                       "DEFUSER=AVERAGE", NULL };
    BOOL ok;

    if (argc != 2)
    {
        PutStr((STRPTR)"Usage: mkicons <drawer>\n");
        return RETURN_ERROR;
    }

    IconBase = OpenLibrary("icon.library", 37);
    planes   = AllocVec(2 * H * WORDS * sizeof(UWORD), MEMF_CHIP | MEMF_CLEAR);
    if (!IconBase || !planes)
    {
        PutStr((STRPTR)"mkicons: icon.library or memory missing\n");
        return RETURN_FAIL;
    }

    DrawSwitch();
    ok  = Put(argv[1], "MorphSwitch", WBTOOL, NULL, ttSwitch, 16384);
    DrawPrefs();
    ok &= Put(argv[1], "MorphSwitchPrefs", WBTOOL, NULL, ttNone, 16384);
    DrawInstall();
    ok &= Put(argv[1], "Install-MorphSwitch", WBPROJECT, "Installer", ttInstall, 0);
    DrawReadMe();
    ok &= Put(argv[1], "ReadMe", WBPROJECT, "MultiView", ttNone, 0);
    DrawDrawer();
    ok &= Put(argv[1], "Drawer", WBDRAWER, NULL, ttNone, 0);

    FreeVec(planes);
    CloseLibrary(IconBase);
    return ok ? RETURN_OK : RETURN_ERROR;
}
