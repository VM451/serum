#!/usr/bin/env bash
# F1 negative check: a Blood app with a type error is rejected by `blood check`
# with a type_mismatch before any host build runs.
set -u
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BLOOD="${BLOOD:-$HOME/.blood/bin/blood}"
if [ ! -x "$BLOOD" ]; then BLOOD="$(command -v blood || true)"; fi
if [ -z "${BLOOD:-}" ]; then echo "FAIL: blood not found"; exit 2; fi

TMP="$ROOT/build/type_error"
rm -rf "$TMP"
mkdir -p "$TMP/ws/bad/src"
cat > "$TMP/ws/workspace.blood" <<'WS'
Workspace {
    members: ["bad"]
}
WS
cat > "$TMP/ws/bad/package.blood" <<'PKG'
Package {
    name: "serum.negative"
    version: "0.0.0"
    src: "src"
}
PKG
cp "$ROOT/conformance/negative/type_error.blood" "$TMP/ws/bad/src/main.blood"
OUT="$(cd "$TMP/ws" && "$BLOOD" check 2>&1)"
CODE=$?
if [ "$CODE" -eq 0 ]; then
    echo "FAIL: Blood accepted a type error (u64 binding given a str)"
    exit 1
fi
if ! printf '%s' "$OUT" | grep -qiE "type_mismatch|expected .u64.|found .str."; then
    echo "FAIL: compiler rejected the file but did not report a type error:"
    printf '%s\n' "$OUT"
    exit 1
fi
echo "type-error check: rejected before host build (exit $CODE)"
printf '%s\n' "$OUT" | head -2
exit 0
