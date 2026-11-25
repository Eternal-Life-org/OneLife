#!/usr/bin/env python3
"""Exercise the production carry handlers without starting a server."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile


def extract_function(source, signature):
    start = source.index(signature)
    cursor = source.index("{", start) + 1
    depth = 1
    while depth:
        character = source[cursor]
        depth += (character == "{") - (character == "}")
        cursor += 1
    return source[start:cursor]


server = Path(__file__).resolve().parents[1]
compiler = shutil.which("clang++") or shutil.which("g++")
if compiler is None:
    raise SystemExit("C++ compiler required")

source = (server / "server.cpp").read_text()
handlers = "\n".join(extract_function(source, signature) for signature in (
    "static LiveObject *getLiveObject(",
    "static LiveObject *getAdultHolding(",
    "static void clearBabyCarrier(",
    "void clearPlayerHeldContained(",
    "static int getLiveObjectIndex(",
    "static void handleBabyDrop(",
    "static void handleForcedBabyDrop(",
    "static void releasePlayerCarryOnDeath(",
))
with tempfile.TemporaryDirectory(prefix="baby-carry-") as directory:
    scratch = Path(directory)
    (scratch / "babyCarry.inc").write_text(handlers)
    executable = scratch / "testBabyCarry"
    subprocess.run([
        compiler, "-std=c++11", "-Wall", "-Wextra", "-Werror",
        "-fsanitize=address,undefined", "-fno-omit-frame-pointer",
        "-I", str(server.parent.parent), "-I", str(scratch),
        str(server / "test/testBabyCarry.cpp"), "-o", str(executable),
    ], check=True)
    subprocess.run([str(executable)], check=True, timeout=15,
                   env={**os.environ, "UBSAN_OPTIONS": "halt_on_error=1"})
