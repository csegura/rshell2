#!/bin/bash
set -e

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
WATCOM="$HOME/watcom"
export WATCOM
export PATH="$WATCOM/binl64:$WATCOM/binl:$PATH"
export INCLUDE="$WATCOM/h"
export WATCOM_NOSPLASH=1

cd "$SCRIPT_DIR/src"
wmake -h "$@"