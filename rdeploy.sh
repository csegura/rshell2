#!/usr/bin/env bash
# rdeploy.sh - Upload, compile, and download RSHELL2 via rshell2-client.py
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
CLIENT="$SCRIPT_DIR/client/rshell2-client.py"

SRC_DIR="${1:-$SCRIPT_DIR/src}"
REMOTE_DIR="${2:-C:\\PRJ\\RSHELL2}"
HOST="${RSHELL2_HOST:-localhost}"
PORT="${RSHELL2_PORT:-8888}"

FILES=(rshell2.c miniudp.c miniudp.h protocol.h pktdrv.c pktdrv.h pktcb.asm Makefile DOSBUILD.BAT)

CMD="python3 $CLIENT --host $HOST --port $PORT"

echo "=== Uploading source files ==="
for f in "${FILES[@]}"; do
    local_path="$SRC_DIR/$f"
    remote_path="${REMOTE_DIR}\\$(echo "$f" | tr '[:lower:]' '[:upper:]')"
    if [ ! -f "$local_path" ]; then
        echo "SKIP: $local_path (not found)"
        continue
    fi
    echo -n "  $f -> $remote_path ... "
    $CMD --put "$local_path" "$remote_path" > /dev/null
    echo "OK"
done

echo "=== Compiling ==="
$CMD --cmd "CD ${REMOTE_DIR}" > /dev/null
$CMD --cmd "DOSBUILD" --cmd-timeout 240

echo "=== Downloading EXE ==="
OUT="${3:-/tmp/rshell2.exe}"
$CMD --get "${REMOTE_DIR}\\RSHELL2.EXE" "$OUT"

echo "=== Done: $OUT ==="
