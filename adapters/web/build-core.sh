#!/bin/sh
set -eu

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO_ROOT=$(CDPATH= cd -- "$SCRIPT_DIR/../.." && pwd)
BLOOD="${BLOOD:-blood}"
OUT_DIR="$SCRIPT_DIR/dist"
OUT_PATH="$OUT_DIR/serum.wasm"

if ! command -v "$BLOOD" >/dev/null 2>&1 && [ ! -x "$BLOOD" ]; then
    echo "error: Blood compiler '$BLOOD' not found. Set BLOOD=/path/to/blood or add blood to PATH." >&2
    exit 1
fi

BLOOD_VERSION=$("$BLOOD" --version 2>&1 || true)
case "$BLOOD_VERSION" in
    *0.0.28*)
        ;;
    *)
        echo "warning: expected Blood 0.0.28, got: $BLOOD_VERSION" >&2
        ;;
esac

if [ -n "${BLOOD_WASM_LD:-}" ]; then
    if [ ! -x "$BLOOD_WASM_LD" ]; then
        echo "error: BLOOD_WASM_LD is set to '$BLOOD_WASM_LD', which is not executable." >&2
        exit 1
    fi
elif command -v wasm-ld >/dev/null 2>&1; then
    BLOOD_WASM_LD=$(command -v wasm-ld)
else
    FOUND_LD=""
    for candidate in "$HOME"/.rustup/toolchains/*/lib/rustlib/*/bin/gcc-ld/wasm-ld; do
        if [ -x "$candidate" ]; then
            FOUND_LD="$candidate"
            break
        fi
    done
    if [ -z "$FOUND_LD" ]; then
        echo "error: wasm-ld not found. Install lld or set BLOOD_WASM_LD=/path/to/wasm-ld." >&2
        exit 1
    fi
    BLOOD_WASM_LD="$FOUND_LD"
fi
export BLOOD_WASM_LD

if [ -n "${WASM_STACK_SIZE:-}" ]; then
    export WASM_STACK_SIZE
    echo "info: WASM_STACK_SIZE=$WASM_STACK_SIZE exported to build environment" >&2
fi

mkdir -p "$OUT_DIR"
cd "$REPO_ROOT"
"$BLOOD" build serum.reference.abi \
    --target wasm32-unknown-unknown \
    --release \
    --emit cdylib \
    -o "$OUT_PATH"

echo "Built $OUT_PATH"
