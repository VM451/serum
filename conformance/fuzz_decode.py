#!/usr/bin/env python3
"""Build and run the frame-decoder fuzz harness (random + mutated golden frames)."""
import os
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def main():
    iterations = sys.argv[1] if len(sys.argv) > 1 else "5000"
    out = ROOT / "build" / "portable"
    out.mkdir(parents=True, exist_ok=True)
    exe = out / "fuzz_decode"
    src = ROOT / "adapters" / "windows" / "src"
    compiler = os.environ.get("CXX") or ("clang++" if shutil.which("clang++") else "g++")
    cmd = [
        compiler, "-std=c++17", "-O1",
        "-I", str(src), str(src / "codec.cpp"), str(src / "protocol.cpp"),
        str(ROOT / "adapters" / "windows" / "tests" / "fuzz_decode.cpp"), "-o", str(exe),
    ]
    if sys.platform == "darwin" and "clang" in Path(compiler).name:
        cmd[2:2] = ["-fsanitize=address,undefined"]
    print("$ " + " ".join(cmd))
    built = subprocess.run(cmd)
    if built.returncode != 0:
        return built.returncode
    return subprocess.run([str(exe), str(ROOT), iterations]).returncode


if __name__ == "__main__":
    sys.exit(main())
