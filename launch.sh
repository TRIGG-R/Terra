#!/bin/sh
cd "$(dirname "$0")" || exit 1
export GRAIN_DATA="${SHARED_USERDATA_PATH:-/mnt/SDCARD/.userdata/shared}/GRAIN"
export GRAIN_REC="/mnt/SDCARD/Recordings/GRAIN"
mkdir -p "$GRAIN_DATA" "$GRAIN_REC"
# OpenGL ES 2 build first; if it cannot start (no GL, crash), the SDL-renderer build
./grain.elf > log.txt 2>&1 || ./grain-sdl.elf > log-sdl.txt 2>&1
