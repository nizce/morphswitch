# MorphSwitch 2.0 / MorphCmd 2.0

Two AmigaOS 3.2 programs that keep a Morph4K upscaler on the right input
for an Amiga with a Z3660 (Picasso96 RTG over HDMI) and native chipset
video on the Morph4K's Port A.

* **MorphSwitch** — a commodity. It watches the frontmost screen and
  switches the Morph4K to HDMI when an RTG screen is in front, to Port A
  when a native screen is. Hotkeys and a small GadTools window allow manual
  control.
* **MorphCmd** — a CLI tool for WHDLoad scripts, where MorphSwitch cannot
  see what is happening.

## Layout

* `MorphSwitch/`, `MorphCmd/` — the 2.0 sources and the hardware-tested
  binaries.
* `build.sh` — builds both with Docker (starts Docker Desktop on macOS
  if it is not running).
* `REVIEW.md` — what was found in the original code and why things
  were changed.
* `original/` — the 1.x sources that were reviewed, with the context
  notes written for that review. Historical, not built.
* `P96Develop.lha` — the Picasso96 developer archive (headers, FD
  files, autodocs) that the review was checked against. Reference
  only; the crosstools image ships its own copy of the headers.

## Build

Run `./build.sh`, or on Windows:

```
cd MorphSwitch
docker run --rm -v "%cd%":/work -w /work amigadev/crosstools:m68k-amigaos m68k-amigaos-gcc -O2 -m68030 -msoft-float -noixemul -o MorphSwitch main.c http.c rtg.c gui.c config.c -lamiga
cd ..\MorphCmd
docker run --rm -v "%cd%":/work -w /work amigadev/crosstools:m68k-amigaos m68k-amigaos-gcc -O2 -m68030 -msoft-float -noixemul -o MorphCmd MorphCmd.c -lamiga
```

## Install

* Copy `MorphSwitch` to `SYS:WBStartup` (give it an icon with tooltypes
  `CX_POPUP=NO` and `CX_PRIORITY=0`, or start it from `S:User-Startup`).
  It no longer needs the TCP stack to be up when it starts.
* Copy `MorphCmd` to `C:`.
* On first run `ENVARC:MorphSwitch.prefs` is created with defaults:

```
IP=192.168.2.6
HOTKEY_RTG=ralt ramiga f1
HOTKEY_NATIVE=ralt ramiga f2
HOTKEY_SHOW=ralt ramiga f3
AUTO=1
DEBOUNCE=1
TIMEOUT=5
REPEAT=2
REASSERT=30
NATIVE_PORT=1
NATIVE_TYPE=16
RTG_PORT=3
RTG_TYPE=48
```

`NATIVE_PORT`/`RTG_PORT` select the Morph4K input (1 = Port A RGBHV,
3 = HDMI) and `*_TYPE` is the `type` field of the API request; the
defaults are the requests the Morph4K WebUI itself sends. If a firmware
update changes them, edit the prefs file rather than rebuild.

Note that an existing prefs file is never overwritten with new
defaults — delete it if you want the current ones.

`AUTO` is updated when the checkbox in the window is changed.
`DEBOUNCE` is the number of seconds the front screen must stay in a new
state before the Morph4K is switched; `TIMEOUT` is the per-step network
timeout in seconds.

`REPEAT` is how many times each switch request is sent, 200 ms apart.
The Morph4K has been seen to accept a well-formed request and not act
on it, and nothing in the reply distinguishes that from success, so the
request is sent twice by default — a repeat for an input the device is
already on is a no-op. Set `REPEAT=1` to send once, for instance if the
second request makes the Morph4K visibly re-sync.

`REASSERT` is how often, in seconds, MorphSwitch re-sends the input it
wants. MorphSwitch only knows what it last told the Morph4K, and the
device can be changed behind its back — a MorphCmd call during a
WHDLoad game, the Morph4K's own remote, a power cycle. Without this,
nothing looks wrong to MorphSwitch and the monitor stays on the wrong
input indefinitely. Re-selecting the input the device is already on is
a no-op, so this costs one request every 30 seconds. Set `REASSERT=0`
to switch it off.

MorphCmd reads `IP`, the port/type values, `TIMEOUT` and `REPEAT` from
the same file.

## WHDLoad

`S:WHDLoad-Startup`:

```
MorphCmd VGA
NetShutdown
```

`S:WHDLoad-Cleanup`, after whatever restarts Roadshow:

```
MorphCmd HDMI RETRIES 15 DELAY 1
```

MorphCmd tries once a second for up to 15 seconds and stops at the first
success, so no fixed `Wait` is needed. Add `VERBOSE` to see what it does.
Network failures always return RC 0; only bad arguments return an error.

Template: `INPUT/A,IP/K,RETRIES/N/K,DELAY/N/K,VERBOSE/S` — INPUT is
`HDMI`/`RTG` or `VGA`/`NATIVE`/`RGB`/`PORTA`.

## Exchange

Disabling MorphSwitch from Exchange disables the hotkeys and pauses
auto-switching; enabling it again brings the Morph4K back in line with
the current screen. "Show" opens the window, "Hide" closes it, "Remove"
quits. Starting a second copy pops up the window of the running one.
