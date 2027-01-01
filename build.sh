#!/bin/sh
# Build the programs with the amigadev/crosstools image (macOS/Linux) and
# pack the distribution archive. On Windows use the commands from
# README.md with %cd% instead.
#
#   ./build.sh          build everything, write dist/MorphSwitch-<ver>.lha
#   ./build.sh icons    also build Install/mkicons (run it on an Amiga to
#                       make Install/icons/*.info again, see mkicons.c)
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
IMG=amigadev/crosstools:m68k-amigaos
CC="m68k-amigaos-gcc -O2 -m68030 -msoft-float -noixemul -Wall"
VER=$(sed -n 's/^#define MS_VERSTRING *"\(.*\)"/\1/p' "$HERE/MorphSwitch/MorphSwitch.h")

# Docker Desktop is not always running; start it and wait for the daemon.
if ! docker info >/dev/null 2>&1; then
  if [ "$(uname)" = Darwin ] && [ -d /Applications/Docker.app ]; then
    echo "starting Docker Desktop..."
    open -a Docker
    i=0
    while ! docker info >/dev/null 2>&1; do
      i=$((i + 1))
      if [ $i -gt 45 ]; then
        echo "Docker daemon did not come up; start Docker Desktop and retry." >&2
        exit 1
      fi
      sleep 2
    done
  else
    echo "Docker daemon is not running." >&2
    exit 1
  fi
fi

run() { docker run --rm -v "$HERE":/work -w "/work/$1" $IMG sh -c "$2"; }

run MorphSwitch "$CC -o MorphSwitch main.c http.c rtg.c gui.c config.c -lamiga"
run MorphCmd    "$CC -o MorphCmd MorphCmd.c -lamiga"
run MorphPrefs  "$CC -I../MorphSwitch -o MorphSwitchPrefs prefs.c ../MorphSwitch/config.c ../MorphSwitch/http.c -lamiga"
run Install     "$CC -I../MorphSwitch -o InstallHelper helper.c ../MorphSwitch/config.c -lamiga"
if [ "$1" = icons ]; then
  run Install   "$CC -o mkicons mkicons.c -lamiga"
fi

# The distribution: a drawer MorphSwitch with its icon next to it
D="$HERE/dist"
rm -rf "$D"
mkdir -p "$D/MorphSwitch"
cp "$HERE/MorphSwitch/MorphSwitch" "$HERE/MorphCmd/MorphCmd" \
   "$HERE/MorphPrefs/MorphSwitchPrefs" "$HERE/Install/InstallHelper" \
   "$HERE/Install/Install-MorphSwitch" "$HERE/Install/ReadMe" \
   "$HERE/Install/MorphSwitch.guide" "$HERE/LICENSE" "$D/MorphSwitch/"
for i in MorphSwitch MorphSwitchPrefs Install-MorphSwitch ReadMe MorphSwitch.guide; do
  cp "$HERE/Install/icons/$i.info" "$D/MorphSwitch/"
done
cp "$HERE/Install/icons/Drawer.info" "$D/MorphSwitch.info"

run dist "rm -f MorphSwitch-$VER.lha && lha aq MorphSwitch-$VER.lha MorphSwitch.info MorphSwitch && lha l MorphSwitch-$VER.lha"
echo "built dist/MorphSwitch-$VER.lha"
