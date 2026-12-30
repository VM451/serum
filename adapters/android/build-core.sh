#!/bin/sh
set -eu

# Blood 0.0.28 lists android-arm64 in docs/targets.md (staticlib excludes
# Android in `blood guide ffi`). Override BLOOD_TARGET if targeting another ABI.
BLOOD="${BLOOD:-blood}"
TARGET="${BLOOD_TARGET:-android-arm64}"
ABI="${ANDROID_ABI:-arm64-v8a}"

if ! command -v "$BLOOD" >/dev/null 2>&1; then
  echo "error: Blood compiler '$BLOOD' not found (set BLOOD or install Blood 0.0.28)." >&2
  exit 1
fi

version="$("$BLOOD" --version 2>&1 || true)"
case "$version" in
  *0.0.28*) ;;
  *)
    echo "warning: expected Blood 0.0.28, got: $version" >&2
    ;;
esac

repo_dir=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
lib_dir="$repo_dir/adapters/android/app/src/main/jniLibs/$ABI"
header_dir="$repo_dir/adapters/android/app/src/main/cpp/include/serum"

mkdir -p "$lib_dir" "$header_dir"
cd "$repo_dir"

"$BLOOD" build serum.reference.abi --release --emit cdylib --target "$TARGET" \
  --emit-header "$header_dir/serum.h" -o "$lib_dir/libserum.so"
