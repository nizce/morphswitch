/*
 * MorphSwitch.h -- shared definitions for the MorphSwitch commodity
 *
 * MorphSwitch watches which screen is in front and tells a Morph4K
 * upscaler to show the matching input: the Z3660's HDMI output for
 * RTG (Picasso96) screens, Port A (RGBHV) for native chipset screens.
 */

#ifndef MORPHSWITCH_H
#define MORPHSWITCH_H

#include <exec/types.h>
#include <exec/ports.h>
#include <devices/timer.h>
#include <intuition/intuition.h>
#include <libraries/commodities.h>
#include <dos/notify.h>

#define MS_VERSTRING    "2.2"
#define MS_DATE         "1.1.2027"

#define CX_NAME         "MorphSwitch"
#define CX_TITLE        "MorphSwitch " MS_VERSTRING
#define CX_DESCR        "Morph4K input follows RTG/native screens"

/* Prefs file. ENV: is the live copy, ENVARC: survives a reboot. */
#define PREFS_ENV       "ENV:MorphSwitch.prefs"
#define PREFS_ENVARC    "ENVARC:MorphSwitch.prefs"

/* MorphCmd VGA writes this file and MorphCmd HDMI deletes it. While it
   is younger than HOLD_SECONDS MorphSwitch sends nothing by itself:
   a WHDLoad startup script switches to the native input a few seconds
   before WHDLoad stops the OS, and a re-assert of HDMI in that gap
   would leave the game on the wrong input with nobody left to fix it. */
#define HOLD_FILE       "ENV:MorphSwitch.hold"
#define HOLD_SECONDS    20

/* The settings editor; the Install script always puts it here */
#define PREFS_PROGRAM   "SYS:Prefs/MorphSwitchPrefs"

/* Morph4K API, captured from the WebUI (no public documentation).
   POST /morph/input_select/set with a JSON body {"port":P,"type":T}.
   Port 1 / type 16 is Port A (RGBHV), port 3 / type 48 is HDMI --
   these are the requests the WebUI itself sends. Testing on 8.9.2026
   also switched HDMI with type 16, so the field is not strictly
   validated, but the captured values are used because they are what
   the device's own client does. All four are in the prefs file. */
#define DEF_IP          "192.168.2.6"
#define DEF_NATIVE_PORT 1
#define DEF_NATIVE_TYPE 16
#define DEF_RTG_PORT    3
#define DEF_RTG_TYPE    48
#define DEF_AUTO        1
#define DEF_DEBOUNCE    1       /* seconds a new state must hold */
#define DEF_TIMEOUT     5       /* seconds per network operation */

/* The Morph4K has been seen to accept a well-formed request and not act
   on it (once, on 8.9.2026; an immediate repeat worked). Nothing at the
   HTTP level distinguishes that from success, so each switch is sent
   DEF_REPEAT times: a repeat of an input the device is already on is a
   no-op, a repeat of one it missed is the fix. Set REPEAT=1 in the
   prefs file to send once, e.g. if the second request makes the
   Morph4K visibly re-sync. */
/* The Morph4K can also be changed behind MorphSwitch's back: MorphCmd
   during a WHDLoad game, the device's own remote, a power cycle. When
   that happens MorphSwitch's idea of the current input is stale and it
   will not correct anything, because as far as it knows the device is
   already where it wants it. So the wanted input is re-sent every
   REASSERT seconds. Re-selecting the input the device is already on is
   a no-op, so the cost is one request. 0 disables it. */
#define DEF_REASSERT    30

#define DEF_REPEAT      2
#define MAX_REPEAT      5
#define REPEAT_TICKS    10      /* 200 ms between the sends */

/* Right Alt + Right Amiga + Fx: left-side combos clashed with other
   software on the test machine. "ramiga" is the commodities keyword. */
#define DEF_HOTKEY_RTG      "ralt ramiga f1"
#define DEF_HOTKEY_NATIVE   "ralt ramiga f2"
#define DEF_HOTKEY_SHOW     "ralt ramiga f3"

#define MORPH_HTTP_PORT     80
#define MORPH_ENDPOINT      "/morph/input_select/set"

/* Screen polling. 500 ms is fast enough to feel immediate and cheap
   enough (one Intuition lock and one lookup) to run in the main task. */
#define POLL_MICROS         500000L
#define POLLS_PER_SECOND    (1000000L / POLL_MICROS)

/* A failed switch is retried on later polls, so the device catching up
   (or Roadshow coming up after boot) is handled without user action.
   Expensive failures (connect timeouts) are limited; "no TCP stack" is
   instant and is retried until the stack appears. */
#define RETRY_POLLS         (10 * POLLS_PER_SECOND)
#define RETRY_LIMIT         6

#define MAX_IP_LEN          64
#define MAX_HOTKEY_LEN      64
#define MAX_STATUS_LEN      80

/* CxMsg IDs delivered by the hotkey objects */
#define HK_RTG              1
#define HK_NATIVE           2
#define HK_SHOW             3

/* GadTools gadget IDs */
#define GID_DISPLAY         1
#define GID_MORPH           2
#define GID_STATUS          3
#define GID_AUTO            4
#define GID_BTN_RTG         5
#define GID_BTN_NATIVE      6
#define GID_HK_RTG          7
#define GID_HK_NATIVE       8
#define GID_HK_SHOW         9
#define GID_BTN_PREFS       10

/* An input, either what is on screen or what the Morph4K is showing */
#define INPUT_UNKNOWN       0
#define INPUT_NATIVE        1
#define INPUT_RTG           2

/* HTTP_SwitchInput() results */
#define HTTP_OK             0
#define HTTP_NOSTACK        1   /* bsdsocket.library not available */
#define HTTP_RESOLVE        2
#define HTTP_CONNECT        3   /* refused, unreachable or timed out */
#define HTTP_SEND           4
#define HTTP_STATUS         5   /* device answered with a non-2xx status */
#define HTTP_REPLY          6   /* answer is not what a Morph4K sends */

/* What HTTP_GetInfo() reads out of the Morph4K's /firmware-info */
#define MAX_FW_LEN          48
struct MorphInfo
{
    char    firmware[MAX_FW_LEN];   /* e.g. "fx-framework 4.1.24" */
    LONG    port;                   /* current input, as in the prefs */
    LONG    type;                   /* (-1 when the reply lacks it)   */
};

struct MorphConfig
{
    char    ip[MAX_IP_LEN];
    char    hotkeyRTG[MAX_HOTKEY_LEN];
    char    hotkeyNative[MAX_HOTKEY_LEN];
    char    hotkeyShow[MAX_HOTKEY_LEN];
    LONG    autoSwitch;
    LONG    debounce;
    LONG    timeout;
    LONG    repeat;
    LONG    reassert;
    LONG    nativePort;
    LONG    nativeType;
    LONG    rtgPort;
    LONG    rtgType;
};

struct MorphSwitch
{
    struct MorphConfig   cfg;

    /* Commodity */
    struct MsgPort      *cxPort;
    CxObj               *broker;
    BOOL                 cxActive;      /* FALSE after CXCMD_DISABLE */

    CxObj               *hotkey[3];     /* HK_RTG-1 .. HK_SHOW-1 */

    /* Prefs file notification (ENV:MorphSwitch.prefs) */
    struct NotifyRequest *notify;
    LONG                 notifySig;     /* -1 when not allocated */
    BOOL                 notifyActive;

    /* Screen poll timer */
    struct MsgPort      *timerPort;
    struct timerequest  *timerReq;
    BOOL                 timerPending;

    /* GUI (gui.c owns these) */
    struct Window       *win;
    struct Screen       *pubScreen;
    APTR                 visInfo;
    struct Gadget       *gadList;
    struct Gadget       *gadDisplay;
    struct Gadget       *gadMorph;
    struct Gadget       *gadStatus;
    struct Gadget       *gadAuto;
    struct Gadget       *gadHotkey[3];
    char                 statusText[MAX_STATUS_LEN];

    /* Switching state */
    BOOL                 autoEnabled;
    LONG                 display;       /* debounced front-screen state */
    LONG                 candidate;     /* state seen on recent polls */
    LONG                 candidateCount;
    LONG                 debouncePolls;
    LONG                 wanted;        /* input the Morph4K should show */
    LONG                 current;       /* input we believe it shows */
    LONG                 retryCountdown;
    LONG                 retriesLeft;
    LONG                 reassertPolls;
    LONG                 reassertCountdown;

    BOOL                 running;
};

/* config.c */
void    Config_Defaults(struct MorphConfig *cfg);
void    Config_Load(struct MorphConfig *cfg);
BOOL    Config_LoadEx(struct MorphConfig *cfg, BOOL create);
BOOL    Config_Save(const struct MorphConfig *cfg);
BOOL    Config_SaveEx(const struct MorphConfig *cfg, BOOL archive);
void    Config_Clamp(struct MorphConfig *cfg);

/* http.c */
LONG    HTTP_SwitchInput(const struct MorphConfig *cfg, LONG input,
                         char *errbuf, LONG errlen);
LONG    HTTP_GetInfo(const struct MorphConfig *cfg, struct MorphInfo *info,
                     char *errbuf, LONG errlen);

/* rtg.c */
LONG    RTG_FrontScreenInput(void);

/* gui.c */
BOOL    GUI_Open(struct MorphSwitch *ms);
void    GUI_Close(struct MorphSwitch *ms);
void    GUI_Update(struct MorphSwitch *ms);
void    GUI_HandleIDCMP(struct MorphSwitch *ms);

/* main.c */
void    Switch_Request(struct MorphSwitch *ms, LONG input);
void    Switch_SetAuto(struct MorphSwitch *ms, BOOL enabled);
void    Prefs_Launch(struct MorphSwitch *ms);

#endif /* MORPHSWITCH_H */
