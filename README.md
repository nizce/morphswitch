# MorphSwitch 2.2 / MorphCmd 2.2

AmigaOS programs that keep a Morph4K upscaler on the right input for an
Amiga with a Z3660 (Picasso96 RTG over HDMI) and native chipset video on
the Morph4K's Port A.

* **MorphSwitch** — a commodity. It watches the frontmost screen and
  switches the Morph4K to HDMI when an RTG screen is in front, to Port A
  when a native screen is. Hotkeys and a small GadTools window allow manual
  control.
* **MorphSwitchPrefs** — the settings editor: the Morph4K's address with a
  Test button, the two inputs by name with Try buttons, hotkeys, timing.
* **MorphCmd** — a CLI tool for WHDLoad scripts, where MorphSwitch cannot
  see what is happening.

![MorphSwitchPrefs, the settings window](docs/prefs.png)
![The MorphSwitch status window](docs/status.png)

A ready-made archive is on the
[releases page](https://github.com/nizce/morphswitch/releases).

## Layout

* `MorphSwitch/`, `MorphCmd/`, `MorphPrefs/` — the sources and the
  hardware-tested binaries. `MorphPrefs` links `MorphSwitch/config.c` and
  `http.c`, so the prefs file format and the HTTP code exist once.
* `Install/` — what makes the distribution: the Installer script
  `Install-MorphSwitch`, its helper program (`helper.c`: edits the marked
  blocks in startup scripts, stops the running commodity, reads and writes
  the address in the prefs file), the end-user `ReadMe` and the manual
  `MorphSwitch.guide` (AmigaGuide), the icons
  (`icons/*.info`) and `mkicons.c`, which made them.
* `build.sh` — builds everything with Docker (starts Docker Desktop on
  macOS if it is not running) and packs `dist/MorphSwitch-<version>.lha`.
* `REVIEW.md` — what was found in the original code and why things
  were changed.
* The Picasso96 developer files (headers, FD files, autodocs) the
  review was checked against are not in this repository; they are at
  https://wiki.icomp.de/wiki/P96, and the crosstools image ships its
  own copy of the headers.
* `LICENSE` — MIT. The programs come without any warranty; the
  installer edits startup scripts (with a backup first), see "Install"
  for what has been tested.

## Build

Run `./build.sh`. It leaves the four programs next to their sources and
the archive in `dist/`. On Windows, run the compiler lines from `build.sh`
with `docker run --rm -v "%cd%":/work -w /work/<dir> amigadev/crosstools:m68k-amigaos`
and pack `dist/` by hand.

The icons are not built: they were written once by icon.library on an
Amiga and are kept in `Install/icons`. To change one, edit
`Install/mkicons.c`, run `./build.sh icons`, run `mkicons <drawer>` on an
Amiga and copy the five `.info` files back.

## Install

Copy `dist/MorphSwitch-2.2.lha` to the Amiga, unpack it (`lha x`) and
double-click **Install-MorphSwitch** in the `MorphSwitch` drawer. It needs
Installer, which AmigaOS 3.2 has in `SYS:System`.

Before installing: the Amiga needs a running TCP/IP stack, and the
Morph4K's web interface must not ask for a login — the requests carry no
credentials. The manual `MorphSwitch.guide` in the archive lists this
under "What you need"; the installer copies it to `SYS:Locale/Help`
(`HELP:`).

The installer

* asks how MorphSwitch is started: from `SYS:WBStartup` (default), from
  `S:User-Startup`, or not at all — in the last two cases the program goes
  to `SYS:Tools/Commodities` (experts can pick another drawer);
* asks for the Morph4K's IP address and writes it to the prefs file, every
  other setting kept;
* copies `MorphCmd` to `C:` and `MorphSwitchPrefs` to `SYS:Prefs`;
* offers, when `S:WHDLoad-Startup`/`-Cleanup` exist and do not call
  MorphCmd yet, to add the two MorphCmd lines (see WHDLoad below);
* offers to comment out a hand-written line in `S:User-Startup` that
  starts MorphSwitch;
* stops a running MorphSwitch before copying and offers to start the new
  one and to open the settings.

Everything it writes into a script is a block between `;BEGIN MorphSwitch`
and `;END MorphSwitch`, and the script is copied to
`<name>.pre-MorphSwitch` before its first change. **Remove MorphSwitch**
in the same installer stops the commodity, deletes the programs, takes
the blocks out again and asks whether the settings should go too.

Tested 31.12.2026 on the A4000TX (AmigaOS 3.2, Installer 47.19): pretend
run, install to WBStartup over a hand-made 2.0 setup, reboot, remove,
install again. The WHDLoad question was not seen there, because that
machine's scripts already call MorphCmd; the helper's WHDLoad edits were
tested on copies (`InstallHelper ... DIR <drawer>`).

## Settings

`SYS:Prefs/MorphSwitchPrefs`, or the **Settings...** button in the
MorphSwitch window. **Save** writes `ENVARC:` and `ENV:`, **Use** only
`ENV:`. MorphSwitch watches `ENV:MorphSwitch.prefs` (DOS notification) and
applies a change at once — also one made in a text editor — so it no
longer has to be restarted. Test reads the Morph4K's `/firmware-info` and
shows its firmware version and current input.

The file, with its defaults:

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

An empty hotkey means no hotkey. Note that Right Alt + Right Amiga is
also AmigaOS's keyboard stand-in for the right mouse button: while both
are held Intuition is in menu mode and holds window operations back
until that ends (seen 31.12.2026 with key events injected through
amiagent, where MorphSwitch sat in `CloseWindow()` until a right-button
release was injected). A combination without that pair, such as
`ctrl f9`, avoids it.

`NATIVE_PORT`/`RTG_PORT` select the Morph4K input (1 = Port A RGBHV,
3 = HDMI) and `*_TYPE` is the `type` field of the API request; the
defaults are the requests the Morph4K WebUI itself sends. If a firmware
update changes them, edit the prefs file rather than rebuild.

A prefs file from 1.x (keys `PORT_NATIVE_PORT` and so on) is read for
the keys that still exist and rewritten in the current format the first
time the installer or MorphSwitchPrefs saves it.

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

The installer can add these lines; by hand, `S:WHDLoad-Startup`:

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

### MorphCmd and the re-assert (2.2)

MorphSwitch re-sends its wanted input every `REASSERT` seconds. Seen
1.1.2027 with Nebulus 2: the re-send of HDMI fell in the second after
`MorphCmd VGA` in `S:WHDLoad-Startup` and before WHDLoad stopped the OS,
and the game ran with the Morph4K on HDMI. Since 2.2 `MorphCmd VGA`
writes `ENV:MorphSwitch.hold` before it sends, and MorphSwitch sends
nothing by itself while that file is younger than 20 seconds.
`MorphCmd HDMI`, a hotkey or a button in the window ends the hold.

Tested 1.1.2027 on the A4000TX with `REASSERT=1` as the worst case:
Port A for the whole game (55 s), HDMI the second it was quit; a
`MorphCmd VGA` typed in a Shell was undone after exactly 20 s.

## Exchange

Disabling MorphSwitch from Exchange disables the hotkeys and pauses
auto-switching; enabling it again brings the Morph4K back in line with
the current screen. "Show" opens the window, "Hide" closes it, "Remove"
quits. Starting a second copy pops up the window of the running one.
