#!/bin/sh
# Build both programs with the amigadev/crosstools image (macOS/Linux).
# On Windows use the two commands from README.md with %cd% instead.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
IMG=amigadev/crosstools:m68k-amigaos
CC="m68k-amigaos-gcc -O2 -m68030 -msoft-float -noixemul"

docker run --rm -v "$HERE/MorphSwitch":/work -w /work $IMG \
  $CC -o MorphSwitch main.c http.c rtg.c gui.c config.c -lamiga
docker run --rm -v "$HERE/MorphCmd":/work -w /work $IMG \
  $CC -o MorphCmd MorphCmd.c -lamiga
echo "built MorphSwitch/MorphSwitch and MorphCmd/MorphCmd"
