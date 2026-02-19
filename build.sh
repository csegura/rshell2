#!/bin/bash
set -e

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
BUILD_DIR=/tmp/rshell2_build
WATCOM="$HOME/watcom"

export WATCOM
export PATH="$WATCOM/binl64:$WATCOM/binl:$PATH"
export INCLUDE="$WATCOM/h"
export WATCOM_NOSPLASH=1

echo "=== RSHELL2 build ==="

rm -rf "$BUILD_DIR"
mkdir -p "$BUILD_DIR/src"

# Copy source files (uppercase for DOS convention) into src/ subdir
cp "$SCRIPT_DIR/src/pktdrv.h"    "$BUILD_DIR/src/PKTDRV.H"
cp "$SCRIPT_DIR/src/pktdrv.c"    "$BUILD_DIR/src/PKTDRV.C"
cp "$SCRIPT_DIR/src/pktcb.asm"   "$BUILD_DIR/src/PKTCB.ASM"
cp "$SCRIPT_DIR/src/miniudp.h"   "$BUILD_DIR/src/MINIUDP.H"
cp "$SCRIPT_DIR/src/miniudp.c"   "$BUILD_DIR/src/MINIUDP.C"
cp "$SCRIPT_DIR/src/protocol.h"  "$BUILD_DIR/src/PROTOCOL.H"
cp "$SCRIPT_DIR/src/rshell2.c"   "$BUILD_DIR/src/RSHELL2.C"
cp "$SCRIPT_DIR/src/Makefile"    "$BUILD_DIR/src/Makefile"

# Create lowercase symlinks (Linux is case-sensitive, headers use mixed case)
cd "$BUILD_DIR/src"
for f in *.H *.C *.ASM; do
    [ -f "$f" ] || continue
    lower=$(echo "$f" | tr 'A-Z' 'a-z')
    [ "$f" != "$lower" ] && [ ! -e "$lower" ] && ln -sf "$f" "$lower"
done

wmake -f Makefile -h 2>&1

if [ -f "$BUILD_DIR/bin/rshell2.exe" ]; then
    mv "$BUILD_DIR/bin/rshell2.exe" "$BUILD_DIR/bin/RSHELL2.EXE"
    SIZE=$(stat -c%s "$BUILD_DIR/bin/RSHELL2.EXE")
    echo ""
    echo "=== BUILD OK ==="
    echo "Output: $BUILD_DIR/bin/RSHELL2.EXE ($SIZE bytes)"
else
    echo ""
    echo "=== BUILD FAILED ==="
    exit 1
fi
