/*
 * main.c -- MorphSwitch: commodity setup, screen polling, switching
 *
 * Everything runs in the main task. Polling uses a timer.device
 * request on the same Wait() as the commodity and window ports, so
 * there is no subtask, no shared global and no hand-rolled signal
 * numbers (the original's bits 8-11 overlap SIGB_DOS, which every DOS
 * call in a process uses).
 *
 * Switching model:
 *   display  - debounced state of the front screen (RTG or native)
 *   wanted   - the input the Morph4K should show
 *   current  - the input we last successfully told it to show
 * Screen changes set `wanted` when auto-switch is on; hotkeys and
 * buttons set it directly. Whenever wanted != current a request is
 * made, and failed requests are retried from the poll timer, which
 * also covers "Roadshow isn't up yet" at boot.
 *
 * The prefs file is watched with a DOS notification on the ENV: copy,
 * so "Save" or "Use" in MorphSwitchPrefs (or an editor) takes effect
 * without a restart.
 *
 * Build: m68k-amigaos-gcc -O2 -m68030 -msoft-float -noixemul
 *        -o MorphSwitch main.c http.c rtg.c gui.c config.c -lamiga
 */

#include <exec/types.h>
#include <exec/io.h>
#include <exec/ports.h>
#include <devices/timer.h>
#include <dos/dos.h>
#include <intuition/intuition.h>
#include <intuition/intuitionbase.h>
#include <libraries/commodities.h>
#include <workbench/startup.h>
#include <dos/dostags.h>
#include <dos/notify.h>

#include <proto/exec.h>
#include <proto/dos.h>
#include <proto/intuition.h>
#include <proto/graphics.h>
#include <proto/gadtools.h>
#include <proto/commodities.h>
#include <proto/icon.h>
#include <proto/Picasso96.h>
#include <clib/alib_protos.h>

#include <string.h>
#include <stdio.h>

#include "MorphSwitch.h"

static const char verstr[] __attribute__((used)) =
    "$VER: MorphSwitch " MS_VERSTRING " (" MS_DATE ")";

/* Library bases. Types follow the proto headers of this toolchain
   (proto/graphics.h wants struct GfxBase *, not struct Library *). */
struct IntuitionBase *IntuitionBase = NULL;
struct GfxBase       *GfxBase       = NULL;
struct Library       *GadToolsBase  = NULL;
struct Library       *CxBase        = NULL;
struct Library       *IconBase      = NULL;
struct Library       *P96Base       = NULL;

static struct MorphSwitch ms;

/* ------------------------------------------------------------------ */

static void ShowError(const char *text)
{
    struct EasyStruct es;

    if (IntuitionBase)
    {
        memset(&es, 0, sizeof(es));
        es.es_StructSize   = sizeof(es);
        es.es_Title        = (STRPTR)"MorphSwitch";
        es.es_TextFormat   = (STRPTR)text;
        es.es_GadgetFormat = (STRPTR)"OK";
        EasyRequestArgs(NULL, &es, NULL, NULL);
    }
    else if (Output())
    {
        Printf((CONST_STRPTR)"MorphSwitch: %s\n", (ULONG)text);
    }
}

static void SetStatus(struct MorphSwitch *ms, const char *text)
{
    strncpy(ms->statusText, text, MAX_STATUS_LEN - 1);
    ms->statusText[MAX_STATUS_LEN - 1] = '\0';
}

/* ------------------------------------------------------------------ */
/* Libraries                                                           */

static BOOL OpenLibraries(void)
{
    IntuitionBase = (struct IntuitionBase *)OpenLibrary("intuition.library", 37);
    GfxBase       = (struct GfxBase *)OpenLibrary("graphics.library", 37);
    GadToolsBase  = OpenLibrary("gadtools.library", 37);
    CxBase        = OpenLibrary("commodities.library", 37);

    if (!IntuitionBase || !GfxBase || !GadToolsBase || !CxBase)
    {
        ShowError("MorphSwitch needs AmigaOS 2.04 or later\n"
                  "(intuition, graphics, gadtools, commodities V37).");
        return FALSE;
    }

    /* Optional: tooltypes when started from Workbench */
    IconBase = OpenLibrary("icon.library", 36);

    /* Optional: without it RTG detection uses the monitor-ID fallback */
    P96Base = OpenLibrary("Picasso96API.library", 2);

    return TRUE;
}

static void CloseLibraries(void)
{
    if (P96Base)       CloseLibrary(P96Base);
    if (IconBase)      CloseLibrary(IconBase);
    if (CxBase)        CloseLibrary(CxBase);
    if (GadToolsBase)  CloseLibrary(GadToolsBase);
    if (GfxBase)       CloseLibrary((struct Library *)GfxBase);
    if (IntuitionBase) CloseLibrary((struct Library *)IntuitionBase);
    P96Base = IconBase = CxBase = GadToolsBase = NULL;
    GfxBase = NULL;
    IntuitionBase = NULL;
}

/* ------------------------------------------------------------------ */
/* Poll timer                                                          */

static BOOL OpenTimer(struct MorphSwitch *ms)
{
    ms->timerPort = CreateMsgPort();
    if (!ms->timerPort)
        return FALSE;

    ms->timerReq = (struct timerequest *)
        CreateIORequest(ms->timerPort, sizeof(struct timerequest));
    if (!ms->timerReq)
        return FALSE;

    if (OpenDevice(TIMERNAME, UNIT_VBLANK, (struct IORequest *)ms->timerReq, 0) != 0)
    {
        DeleteIORequest((struct IORequest *)ms->timerReq);
        ms->timerReq = NULL;
        return FALSE;
    }
    return TRUE;
}

static void StartTimer(struct MorphSwitch *ms)
{
    if (ms->timerPending)
        return;
    ms->timerReq->tr_node.io_Command = TR_ADDREQUEST;
    ms->timerReq->tr_time.tv_secs    = 0;
    ms->timerReq->tr_time.tv_micro   = POLL_MICROS;
    SendIO((struct IORequest *)ms->timerReq);
    ms->timerPending = TRUE;
}

static void CloseTimer(struct MorphSwitch *ms)
{
    if (ms->timerReq)
    {
        if (ms->timerPending)
        {
            AbortIO((struct IORequest *)ms->timerReq);
            WaitIO((struct IORequest *)ms->timerReq);
            ms->timerPending = FALSE;
        }
        CloseDevice((struct IORequest *)ms->timerReq);
        DeleteIORequest((struct IORequest *)ms->timerReq);
        ms->timerReq = NULL;
    }
    if (ms->timerPort)
    {
        DeleteMsgPort(ms->timerPort);
        ms->timerPort = NULL;
    }
}

/* ------------------------------------------------------------------ */
/* Commodity                                                           */

/* An empty description means "no hotkey". With `quiet` a bad one is
   reported in the status line instead of a requester, which would
   stop the commodity until someone clicks it away. */
static BOOL AddHotkey(struct MorphSwitch *ms, const char *desc, LONG id,
                      const char *what, BOOL quiet)
{
    CxObj *hk;
    char   msg[160];

    ms->hotkey[id - 1] = NULL;
    if (desc[0] == '\0')
        return TRUE;

    hk = HotKey((STRPTR)desc, ms->cxPort, id);
    if (!hk || CxObjError(hk))
    {
        if (hk)
            DeleteCxObjAll(hk);
        if (quiet)
        {
            sprintf(msg, "Bad %s hotkey ignored", what);
            SetStatus(ms, msg);
        }
        else
        {
            sprintf(msg, "Bad %s hotkey in MorphSwitch.prefs:\n\"%s\"\n\n"
                         "Continuing without it.", what, desc);
            ShowError(msg);
        }
        return FALSE;
    }
    AttachCxObj(ms->broker, hk);
    ms->hotkey[id - 1] = hk;
    return TRUE;
}

static BOOL AddHotkeys(struct MorphSwitch *ms, BOOL quiet)
{
    BOOL ok;

    ok  = AddHotkey(ms, ms->cfg.hotkeyRTG,    HK_RTG,    "HDMI",   quiet);
    ok &= AddHotkey(ms, ms->cfg.hotkeyNative, HK_NATIVE, "Port A", quiet);
    ok &= AddHotkey(ms, ms->cfg.hotkeyShow,   HK_SHOW,   "window", quiet);
    return ok;
}

static void RemoveHotkeys(struct MorphSwitch *ms)
{
    LONG i;

    for (i = 0; i < 3; i++)
    {
        if (ms->hotkey[i])
        {
            RemoveCxObj(ms->hotkey[i]);
            DeleteCxObjAll(ms->hotkey[i]);
            ms->hotkey[i] = NULL;
        }
    }
}

static BOOL SetupCommodity(struct MorphSwitch *ms, LONG priority, BOOL *duplicate)
{
    struct NewBroker nb;
    LONG             error = 0;

    *duplicate = FALSE;

    ms->cxPort = CreateMsgPort();
    if (!ms->cxPort)
        return FALSE;

    memset(&nb, 0, sizeof(nb));
    nb.nb_Version = NB_VERSION;
    nb.nb_Name    = (STRPTR)CX_NAME;
    nb.nb_Title   = (STRPTR)CX_TITLE;
    nb.nb_Descr   = (STRPTR)CX_DESCR;
    nb.nb_Unique  = NBU_UNIQUE | NBU_NOTIFY;
    nb.nb_Flags   = COF_SHOW_HIDE;
    nb.nb_Pri     = priority;
    nb.nb_Port    = ms->cxPort;

    ms->broker = CxBroker(&nb, &error);
    if (!ms->broker)
    {
        /* Another MorphSwitch is running; it was told to show itself */
        *duplicate = (error == CBERR_DUP);
        return FALSE;
    }

    AddHotkeys(ms, FALSE);

    ActivateCxObj(ms->broker, 1L);
    ms->cxActive = TRUE;
    return TRUE;
}

static void CleanupCommodity(struct MorphSwitch *ms)
{
    struct Message *msg;

    if (ms->broker)
    {
        DeleteCxObjAll(ms->broker);     /* takes the hotkeys with it */
        ms->broker = NULL;
        ms->hotkey[0] = ms->hotkey[1] = ms->hotkey[2] = NULL;
    }
    if (ms->cxPort)
    {
        while ((msg = GetMsg(ms->cxPort)))
            ReplyMsg(msg);
        DeleteMsgPort(ms->cxPort);
        ms->cxPort = NULL;
    }
}

/* ------------------------------------------------------------------ */
/* Switching                                                           */

static void TrySwitch(struct MorphSwitch *ms)
{
    LONG rc;

    rc = HTTP_SwitchInput(&ms->cfg, ms->wanted, ms->statusText, MAX_STATUS_LEN);
    if (rc == HTTP_OK)
    {
        ms->current        = ms->wanted;
        ms->retriesLeft    = 0;
        ms->retryCountdown = 0;
    }
    else
    {
        ms->retryCountdown = RETRY_POLLS;
        /* A missing stack costs nothing to retry; connect timeouts do */
        if (rc != HTTP_NOSTACK && ms->retriesLeft > 0)
            ms->retriesLeft--;
    }
    GUI_Update(ms);
}

/* Has MorphCmd asked us to keep quiet? See HOLD_FILE. An old file is
   removed, so a MorphCmd VGA typed by hand only holds for a while. */
static BOOL HoldActive(void)
{
    struct FileInfoBlock *fib;
    struct DateStamp      now;
    BPTR                  lock;
    LONG                  age = -1;

    lock = Lock((CONST_STRPTR)HOLD_FILE, ACCESS_READ);
    if (!lock)
        return FALSE;
    fib = (struct FileInfoBlock *)AllocDosObject(DOS_FIB, NULL);
    if (fib)
    {
        if (Examine(lock, fib))
        {
            DateStamp(&now);
            age = (now.ds_Days   - fib->fib_Date.ds_Days)   * 86400
                + (now.ds_Minute - fib->fib_Date.ds_Minute) * 60
                + (now.ds_Tick   - fib->fib_Date.ds_Tick)   / TICKS_PER_SECOND;
        }
        FreeDosObject(DOS_FIB, fib);
    }
    UnLock(lock);
    if (age >= 0 && age < HOLD_SECONDS)
        return TRUE;
    DeleteFile((CONST_STRPTR)HOLD_FILE);
    return FALSE;
}

/* A switch MorphSwitch makes by itself: following the display, a retry
   or the periodic re-assert */
static void AutoSwitch(struct MorphSwitch *ms)
{
    if (HoldActive())
    {
        strcpy(ms->statusText, "Waiting: MorphCmd set the input");
        GUI_Update(ms);
        return;
    }
    TrySwitch(ms);
}

static void Want(struct MorphSwitch *ms, LONG input)
{
    ms->wanted         = input;
    ms->retriesLeft    = RETRY_LIMIT;
    ms->retryCountdown = 0;
}

/* Hotkey or button: always obeyed, regardless of auto-switch */
void Switch_Request(struct MorphSwitch *ms, LONG input)
{
    DeleteFile((CONST_STRPTR)HOLD_FILE);
    Want(ms, input);
    TrySwitch(ms);
}

/* Automatic: follow the display state if we are allowed to */
static void FollowDisplay(struct MorphSwitch *ms)
{
    if (ms->display == INPUT_UNKNOWN || !ms->autoEnabled || !ms->cxActive)
        return;
    Want(ms, ms->display);
    if (ms->current != ms->wanted)
        AutoSwitch(ms);
}

void Switch_SetAuto(struct MorphSwitch *ms, BOOL enabled)
{
    ms->autoEnabled = enabled;
    if (ms->cfg.autoSwitch != (LONG)enabled)
    {
        ms->cfg.autoSwitch = enabled;
        Config_Save(&ms->cfg);
    }
    SetStatus(ms, enabled ? "Auto-switch on" : "Auto-switch off");
    FollowDisplay(ms);
    GUI_Update(ms);
}

static void Poll(struct MorphSwitch *ms)
{
    LONG now = RTG_FrontScreenInput();

    /* Debounce: a new state has to be seen on N consecutive polls */
    if (now != INPUT_UNKNOWN && now != ms->display)
    {
        if (now != ms->candidate)
        {
            ms->candidate      = now;
            ms->candidateCount = 1;
        }
        else
        {
            ms->candidateCount++;
        }

        if (ms->candidateCount >= ms->debouncePolls)
        {
            ms->display        = now;
            ms->candidate      = INPUT_UNKNOWN;
            ms->candidateCount = 0;
            GUI_Update(ms);
            FollowDisplay(ms);
        }
    }
    else
    {
        ms->candidate      = INPUT_UNKNOWN;
        ms->candidateCount = 0;
    }

    if (!ms->autoEnabled || !ms->cxActive)
        return;

    /* Retry a switch that hasn't gone through yet */
    if (ms->retriesLeft > 0 &&
        ms->wanted != INPUT_UNKNOWN && ms->wanted != ms->current)
    {
        if (ms->retryCountdown > 0)
            ms->retryCountdown--;
        else
            AutoSwitch(ms);
        return;
    }

    /* Re-assert the wanted input periodically. MorphSwitch only knows
       what it last told the Morph4K, and MorphCmd (or the device's own
       remote) can change it behind our back -- after which nothing here
       looks wrong and the monitor stays on the wrong input. Re-sending
       costs one request and is a no-op if it is already right. */
    if (ms->reassertPolls > 0 && ms->wanted != INPUT_UNKNOWN)
    {
        if (--ms->reassertCountdown <= 0)
        {
            ms->reassertCountdown = ms->reassertPolls;
            AutoSwitch(ms);
        }
    }
}

/* ------------------------------------------------------------------ */
/* Prefs: change notification, reload, editor                          */

static void ApplyTimings(struct MorphSwitch *ms)
{
    ms->debouncePolls = ms->cfg.debounce * POLLS_PER_SECOND;
    if (ms->debouncePolls < 1)
        ms->debouncePolls = 1;
    ms->reassertPolls     = ms->cfg.reassert * POLLS_PER_SECOND;
    ms->reassertCountdown = ms->reassertPolls;
}

/* Not fatal when it fails: MorphSwitch then reads the prefs at start
   only, as 2.0 did. */
static void StartPrefsNotify(struct MorphSwitch *ms)
{
    ms->notifySig = AllocSignal(-1);
    if (ms->notifySig < 0)
        return;

    ms->notify = AllocVec(sizeof(struct NotifyRequest), MEMF_PUBLIC | MEMF_CLEAR);
    if (!ms->notify)
        return;

    ms->notify->nr_Name  = (STRPTR)PREFS_ENV;
    ms->notify->nr_Flags = NRF_SEND_SIGNAL;
    ms->notify->nr_stuff.nr_Signal.nr_Task      = FindTask(NULL);
    ms->notify->nr_stuff.nr_Signal.nr_SignalNum = ms->notifySig;

    ms->notifyActive = StartNotify(ms->notify) != 0;
}

static void EndPrefsNotify(struct MorphSwitch *ms)
{
    if (ms->notifyActive)
    {
        EndNotify(ms->notify);
        ms->notifyActive = FALSE;
    }
    if (ms->notify)
    {
        FreeVec(ms->notify);
        ms->notify = NULL;
    }
    if (ms->notifySig >= 0)
    {
        FreeSignal(ms->notifySig);
        ms->notifySig = -1;
    }
}

/* The prefs file changed on disk. Our own save of the Auto checkbox
   comes through here too; reloading what we just wrote changes
   nothing, so only a real difference is acted on. */
static void ReloadPrefs(struct MorphSwitch *ms)
{
    struct MorphConfig  old = ms->cfg;
    struct MorphConfig  now;
    BOOL                hotkeysOk = TRUE;

    /* A deleted file is not a reason to fall back to the defaults */
    if (!Config_LoadEx(&now, FALSE))
        return;
    if (memcmp(&old, &now, sizeof(now)) == 0)
        return;

    ms->cfg = now;
    SetStatus(ms, "Settings reloaded");

    if (strcmp(old.hotkeyRTG,    now.hotkeyRTG)    != 0 ||
        strcmp(old.hotkeyNative, now.hotkeyNative) != 0 ||
        strcmp(old.hotkeyShow,   now.hotkeyShow)   != 0)
    {
        RemoveHotkeys(ms);
        hotkeysOk = AddHotkeys(ms, TRUE);
    }

    ApplyTimings(ms);
    ms->autoEnabled = ms->cfg.autoSwitch != 0;

    /* A new address or new input numbers make what we believe about
       the device worthless: send the wanted input again. */
    if (strcmp(old.ip, now.ip) != 0 ||
        old.nativePort != now.nativePort || old.nativeType != now.nativeType ||
        old.rtgPort    != now.rtgPort    || old.rtgType    != now.rtgType)
        ms->current = INPUT_UNKNOWN;

    (void)hotkeysOk;            /* its message is already in the status line */
    FollowDisplay(ms);
    GUI_Update(ms);
}

/* The "Settings..." button */
void Prefs_Launch(struct MorphSwitch *ms)
{
    BPTR lock, in, out;

    lock = Lock((STRPTR)PREFS_PROGRAM, ACCESS_READ);
    if (!lock)
    {
        SetStatus(ms, "MorphSwitchPrefs not found in SYS:Prefs");
        GUI_Update(ms);
        return;
    }
    UnLock(lock);

    in  = Open((STRPTR)"NIL:", MODE_OLDFILE);
    out = Open((STRPTR)"NIL:", MODE_NEWFILE);
    if (in && out &&
        SystemTags((STRPTR)PREFS_PROGRAM,
                   SYS_Asynch, TRUE,
                   SYS_Input,  (ULONG)in,
                   SYS_Output, (ULONG)out,
                   TAG_DONE) != -1)
        return;                 /* DOS closes both handles when it ends */

    if (in)  Close(in);
    if (out) Close(out);
    SetStatus(ms, "Cannot start MorphSwitchPrefs");
    GUI_Update(ms);
}

/* ------------------------------------------------------------------ */
/* Event loop                                                          */

static void HandleCxMessages(struct MorphSwitch *ms)
{
    CxMsg *cxm;
    ULONG  type;
    LONG   id;

    while ((cxm = (CxMsg *)GetMsg(ms->cxPort)))
    {
        type = CxMsgType(cxm);
        id   = CxMsgID(cxm);
        ReplyMsg((struct Message *)cxm);

        if (type == CXM_IEVENT)
        {
            switch (id)
            {
                case HK_RTG:    Switch_Request(ms, INPUT_RTG);    break;
                case HK_NATIVE: Switch_Request(ms, INPUT_NATIVE); break;
                case HK_SHOW:
                    if (ms->win) GUI_Close(ms);
                    else         GUI_Open(ms);
                    break;
            }
        }
        else if (type == CXM_COMMAND)
        {
            switch (id)
            {
                case CXCMD_DISABLE:
                    ActivateCxObj(ms->broker, 0L);
                    ms->cxActive = FALSE;
                    SetStatus(ms, "Disabled from Exchange");
                    GUI_Update(ms);
                    break;
                case CXCMD_ENABLE:
                    ActivateCxObj(ms->broker, 1L);
                    ms->cxActive = TRUE;
                    SetStatus(ms, "Enabled");
                    FollowDisplay(ms);
                    GUI_Update(ms);
                    break;
                case CXCMD_APPEAR:
                case CXCMD_UNIQUE:
                    GUI_Open(ms);
                    break;
                case CXCMD_DISAPPEAR:
                    GUI_Close(ms);
                    break;
                case CXCMD_KILL:
                    ms->running = FALSE;
                    break;
            }
        }
    }
}

static void MainLoop(struct MorphSwitch *ms)
{
    ULONG cxSig    = 1L << ms->cxPort->mp_SigBit;
    ULONG timerSig = 1L << ms->timerPort->mp_SigBit;
    ULONG prefsSig = ms->notifyActive ? (1L << ms->notifySig) : 0;
    ULONG winSig, sigs;

    StartTimer(ms);

    while (ms->running)
    {
        winSig = ms->win ? (1L << ms->win->UserPort->mp_SigBit) : 0;
        sigs   = Wait(cxSig | timerSig | winSig | prefsSig | SIGBREAKF_CTRL_C);

        if (sigs & SIGBREAKF_CTRL_C)
            ms->running = FALSE;

        if ((sigs & prefsSig) && ms->running)
            ReloadPrefs(ms);

        if (sigs & cxSig)
            HandleCxMessages(ms);

        if ((sigs & winSig) && ms->win)
            GUI_HandleIDCMP(ms);

        if (sigs & timerSig)
        {
            if (GetMsg(ms->timerPort))
            {
                ms->timerPending = FALSE;
                if (ms->running)
                {
                    Poll(ms);
                    StartTimer(ms);
                }
            }
        }
    }
}

/* ------------------------------------------------------------------ */

int main(int argc, char **argv)
{
    STRPTR *ttypes   = NULL;
    BOOL    popup    = FALSE;
    BOOL    dup      = FALSE;
    LONG    priority = 0;
    int     rc       = RETURN_FAIL;

    memset(&ms, 0, sizeof(ms));
    ms.running = TRUE;
    ms.notifySig = -1;
    ms.display = ms.candidate = ms.wanted = ms.current = INPUT_UNKNOWN;
    SetStatus(&ms, "Starting");

    if (!OpenLibraries())
        goto exit;

    /* CX_POPUP / CX_PRIORITY from CLI args or Workbench tooltypes.
       ArgArrayInit() reads the icon via icon.library when argc == 0. */
    if (argc != 0 || IconBase)
    {
        ttypes = ArgArrayInit(argc, (CONST_STRPTR *)argv);
        if (ttypes)
        {
            popup    = stricmp((char *)ArgString((CONST_STRPTR *)ttypes, (CONST_STRPTR)"CX_POPUP",
                                                 (CONST_STRPTR)"NO"), "YES") == 0;
            priority = ArgInt((CONST_STRPTR *)ttypes, (CONST_STRPTR)"CX_PRIORITY", 0);
        }
    }

    Config_Load(&ms.cfg);
    ms.autoEnabled   = ms.cfg.autoSwitch != 0;
    ApplyTimings(&ms);

    if (!OpenTimer(&ms))
    {
        ShowError("Cannot open timer.device");
        goto exit;
    }

    if (!SetupCommodity(&ms, priority, &dup))
    {
        if (dup)
            rc = RETURN_OK;         /* the running copy shows its window */
        else
            ShowError("Cannot register with commodities.library");
        goto exit;
    }

    /* Start from what is on screen now and bring the Morph4K in line */
    ms.display = RTG_FrontScreenInput();
    SetStatus(&ms, P96Base ? "Ready" : "Ready (no Picasso96, using monitor IDs)");
    FollowDisplay(&ms);

    StartPrefsNotify(&ms);

    if (popup)
        GUI_Open(&ms);

    MainLoop(&ms);
    rc = RETURN_OK;

exit:
    EndPrefsNotify(&ms);
    GUI_Close(&ms);
    CleanupCommodity(&ms);
    CloseTimer(&ms);
    if (ttypes)
        ArgArrayDone();
    CloseLibraries();
    return rc;
}
