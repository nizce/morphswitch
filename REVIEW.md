# Review of the original MorphSwitch / MorphCmd sources

The 1.x sources under review are not part of this repository; the
rewrite is in `MorphSwitch/` and `MorphCmd/`.

Everything below was checked against the headers, FD files and autodocs
inside `amigadev/crosstools:m68k-amigaos`, not from memory. The rewrite
keeps the prefs file format, the hotkeys, the Morph4K request and the
fire-and-forget behaviour of MorphCmd, and changes what is listed here.

## rtg.c — the RTG check calls the wrong function

The inline assembly jumps to offset -72 of `Picasso96API.library`.
`lib/fd/Picasso96API_lib.fd` says that offset is
**`p96AllocModeListTagList(Tags)(a0)`**. There is no `p96GetModeID()`
in the library at all (the mode-ID functions are `p96BestModeIDTagList`,
`p96RequestModeIDTagList` and `p96GetModeIDAttr`).

So every poll passed a `struct Screen *` as a tag list, got back a
`struct List *` of display modes, never freed it (a leak twice a second
per screen), and compared the pointer with `INVALID_ID`. Any non-NULL
list counts as "RTG". The check therefore reports RTG for practically
every screen, and can never report "native" on its own.

It also walked *all* screens and returned RTG if any of them was RTG.
What the Morph4K needs to know is what is being displayed, which is the
frontmost screen only — a native game screen in front of an RTG
Workbench must count as native.

Rewrite: `GetVPModeID()` on `IntuitionBase->FirstScreen` under
`LockIBase()`, then `p96GetModeIDAttr(modeID, P96IDA_ISP96)` through the
normal `proto/Picasso96.h` header (offset -84, documented in
`Picasso96API.doc` as "returns TRUE if supplied mode is a P96 one").
Without Picasso96, a mode is native if `modeID & MONITOR_ID_MASK` is one
of the chipset monitor IDs from `<graphics/modeid.h>`; the Z3660's
`0x00005012` is not, so it is treated as RTG. This fallback is a best
effort and untested on that hardware; the P96 path is the real one.

The context notes say the asm version was "confirmed working". Given the
above, what was probably observed was the hotkeys and MorphCmd working
and the poller never producing a wrong switch — because it never
produced a native switch at all.

## main.c / rtg.c — subtask, signals and globals

* The custom signals use bits 8–11. `SIGB_DOS` is bit 8
  (`exec/tasks.h`). Every DOS packet reply to the main process sets that
  bit, so `SIGF_RTG_ON` fired whenever a DOS call left the bit set —
  e.g. after `PutStr()` during startup, the first `Wait()` in the main
  loop could see a spurious "RTG on". Signals must be allocated with
  `AllocSignal()`; bits 0–15 belong to the system.
* `NP_UserData` is indeed not in `dos/dostags.h`; it is not an OS 3.x tag
  (it is an OS4/MorphOS addition), so the toolchain was not at fault. The
  `g_State` global works, but it only exists to carry state into a
  subtask.
* The subtask is not needed. The check costs one `LockIBase()` and one
  lookup; the rewrite drives it from a `timer.device` request in the
  main task's `Wait()` mask. That removes the global, the kill/dead
  handshake (which also waited on `SIGBREAKF_CTRL_C` as a stand-in for
  "dead"), and the priority games.
* The subtask's `Delay(POLL_TICKS)` then `SetSignal()` check also meant a
  kill took up to 500 ms; not important, just gone.
* Hard requirement on `bsdsocket.library` at startup made MorphSwitch
  fail from WBStartup if Roadshow was not up yet. The rewrite opens the
  library around each request (still in the task that uses it) and
  retries a failed switch from the poll timer, so it can start before the
  stack and also does not keep the library open across a WHDLoad
  `NetShutdown`.
* The poller did not sync the device at startup; the rewrite does.
* Debounce logic is kept (N consecutive polls in the new state), but a
  poll that finds no screens at all is ignored instead of counted as
  "native".
* Exchange's Disable now also pauses auto-switching, which is what a
  disabled commodity is expected to do; Enable re-syncs.
* `CxBroker()` errors are read: a `CBERR_DUP` exits quietly (the running
  copy is asked to show its window via `NBU_NOTIFY`), other errors get a
  requester. Each `HotKey()` object is checked with `CxObjError()`
  individually so the message can name the bad hotkey.
* `CX_POPUP` / `CX_PRIORITY` tooltypes and CLI args are handled with
  `ArgArrayInit()` from amiga.lib, the standard commodity idiom.
* `GfxBase` is declared as `struct GfxBase *` in main.c, matching
  `proto/graphics.h` — that is the "conflicting types" the notes hit.

## http.c — connect timeout and error handling

* `SO_SNDTIMEO`/`SO_RCVTIMEO` do not bound `connect()`. With the Morph4K
  switched off, a blocking connect stalls the commodity for the stack's
  full TCP connect timeout. The rewrite uses a non-blocking connect,
  `WaitSelect()` with the configured timeout, then `SO_ERROR`.
* Every `send()` error was treated as success. Only `EPIPE` and
  `ECONNRESET` are the "device acted and hung up" case from the field
  notes; other errors are reported.
* The reply is read and, if the device sends a status line, a non-2xx
  status is a failure (this is how you would notice if the WebUI login
  got re-enabled).
* The 100 ms `Delay(5)` after connect is kept. It is unexplained, but it
  is cheap and came from hardware testing.
* `inet_addr()` is tried before `gethostbyname()` so a dotted IP never
  touches the resolver.
* `Errno()` from bsdsocket is used for error codes; the original never
  looked at errno at all despite the comments.

## gui.c

* Status text was drawn with `Move()`/`Text()` at fixed pixel offsets and
  a hardcoded hotkey string. The rewrite uses `TEXT_KIND` gadgets updated
  with `GT_SetGadgetAttrs()`, so the screen font is respected, refresh is
  handled by GadTools, and the window shows the hotkeys actually
  configured.
* Layout is derived from the screen font metrics instead of fixed pixel
  positions.
* Auto-switch is a checkbox and its state is saved to the prefs file.
* `IDCMP_REFRESHWINDOW` handling no longer redraws by hand.

## config.c

* Only `ENVARC:` was read even though `ENV:` was written; the rewrite
  reads `ENV:` first, then `ENVARC:`.
* Keys and values are trimmed, CR/LF endings accepted, keys are
  case-insensitive. Values are clamped to sane ranges.
* Added `TIMEOUT`. `AUTO` is now written back when changed in the GUI.

## MorphCmd.c

* Reads the same prefs file so the IP and port/type values cannot drift
  from MorphSwitch (defaults are compiled in for when the file is
  missing). Still a single self-contained source file.
* `ReadArgs()` template instead of `argv[1][0] == 'H'`. `IP`, `RETRIES`,
  `DELAY` and `VERBOSE` options; retrying with a delay replaces the
  empirical `Wait 10` in `WHDLoad-Cleanup`.
* Same connect-timeout and send/receive handling as http.c.
* Network failures return `RETURN_OK` as before. Bad arguments return
  `RETURN_ERROR`, because a wrong script line is something you want
  WHDLoad to show.

## Not changed

* Polling. AmigaOS 3.2 has no screen-change notification for third
  parties (`StartScreenNotify` is OS4/MorphOS), so 500 ms polling stays.
* The Morph4K request itself (endpoint, headers, JSON, port/type
  values) is used verbatim from the capture.
* `ralt ramiga fN` hotkeys.

## What the Z3660 sources confirm (github.com/shanshe/Z3660)

`z3660-drivers/rtg/gfx.c` is the Picasso96 card driver. Its `SetSwitch()`
is the callback P96 invokes when the frontmost screen changes between
RTG and native, so "the front screen decides" is exactly the model P96
uses with this card — the rewrite's `FirstScreen` check matches it.

`SetSwitch(0)` (native screen in front) writes `REG_ZZ_OP_CAPTUREMODE=1`
and, if enabled in ZTop, toggles the CIA-B CTS/SEL lines for an external
hardware monitor switch. On the firmware side
(`z3660-firmware/Z-TURN/vitis_ide/Z3660/src/rtg/rtg.c`) the
`REG_ZZ_OP_CAPTUREMODE` case is empty — the Z3660 has no native video
capture, so the HDMI output simply keeps showing the last RTG frame
while a native screen is in front. That is why an external switch such
as the Morph4K is needed at all, and why nothing changes on HDMI that
MorphSwitch could detect instead of polling the screen list.

The CTS/SEL switch signal is the card's own answer to the same problem,
but it is a wire, not a network request, so it does not help here.

## The device drops requests occasionally

While testing on 8.9.2026, one `{"port":3,"type":48}` request had no
effect and an immediate repeat of the same request worked. (`type` is
also not strictly validated — 16 switches HDMI too — but that was not
the cause.) So the Morph4K can ignore or lose a request that looks
successful at the HTTP level.

Nothing in the protocol distinguishes this from success, so it cannot
be detected and retried the way a network error can. Retrying on error
does not help either: `MorphCmd HDMI RETRIES 15 DELAY 1` stops at the
first request that *the network* considers successful, which a
dropped-but-accepted request is.

So both programs send each switch `REPEAT` times (default 2, 200 ms
apart, `REPEAT=1` disables it). Switching the Morph4K to the input it
is already on is a no-op, so the cost of the extra request is one more
connection; the benefit is that a single ignored request no longer
leaves the monitor on the wrong input until something else triggers a
switch. Only the first send decides the reported result — by the time
the repeat goes out the input has almost certainly already changed, so
a failure there is not worth reporting as a failed switch.

This is a workaround for behaviour seen once, so it is deliberately
visible in the prefs file rather than hidden in the code.

## MorphSwitch could not recover from a failed MorphCmd

Found on hardware, 8.9.2026. A WHDLoad game switched to Port A on
startup, and the cleanup script's `MorphCmd HDMI` failed for 35 seconds
and gave up, leaving the monitor on Port A. MorphSwitch was running the
whole time with a working network, and did nothing.

That was correct by its own model and still the wrong outcome.
MorphSwitch tracks what it last *told* the Morph4K, not what the device
is actually showing. MorphCmd had changed the input behind its back, so
MorphSwitch still believed the device was on HDMI. When the game quit,
the frontmost screen was the RTG Workbench exactly as it had been all
along (WHDLoad never opens an Intuition screen, so no transition was
ever seen), so the wanted input matched the believed current input and
there was nothing to do.

Fixed by re-sending the wanted input every `REASSERT` seconds (default
30, 0 disables). Selecting an input the device is already on is a
no-op, so the cost is one request per interval, and it heals every
version of this problem rather than just the MorphCmd one: the device's
own remote, a power cycle, a dropped request that `REPEAT` missed.

Raising `RETRIES` in the cleanup script was the wrong fix. MorphCmd
runs synchronously inside `WHDLoad-Cleanup`, so its retries make you
wait before the game exits — that run already blocked for 35 seconds.
A background commodity can keep trying for minutes without blocking
anything, so the retrying belongs there.

## Things I could not verify without the hardware

* The `Delay(5)` after connect.
* The monitor-ID fallback path is only exercised when
  `Picasso96API.library` is missing, which on this machine it is not.
