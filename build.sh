#!/bin/sh
# Build both programs with the amigadev/crosstools image (macOS/Linux).
# On Windows use the two commands from README.md with %cd% instead.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
IMG=amigadev/crosstools:m68k-amigaos
CC="m68k-amigaos-gcc -O2 -m68030 -msoft-float -noixemul"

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

docker run --rm -v "$HERE/MorphSwitch":/work -w /work $IMG \
  $CC -o MorphSwitch main.c http.c rtg.c gui.c config.c -lamiga
docker run --rm -v "$HERE/MorphCmd":/work -w /work $IMG \
  $CC -o MorphCmd MorphCmd.c -lamiga
echo "built MorphSwitch/MorphSwitch and MorphCmd/MorphCmd"
