#!/usr/bin/env python3
"""Exercise production lookups with a small object bank and fake map."""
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
game = server.parent / "gameSource"
compiler = shutil.which("clang++") or shutil.which("g++")
if compiler is None:
    raise SystemExit("C++ compiler required")

helpers = "\n".join(extract_function(path.read_text(), signature)
                    for path, signature in (
    (game / "objectMetadata.cpp", "int extractObjectID("),
    (game / "objectBank.cpp", "ObjectRecord *getObject("),
    (server / "server.cpp", "static const ObjectRecord *getDeadlyCrossingObject("),
))

with tempfile.TemporaryDirectory(prefix="one-life-crash-guard-") as directory:
    scratch = Path(directory)
    (scratch / "crashGuards.inc").write_text(helpers)
    executable = scratch / "testCrashGuards"
    subprocess.run([
        compiler, "-std=c++11", "-Wall", "-Wextra", "-Werror",
        "-fsanitize=address,undefined", "-fno-omit-frame-pointer",
        "-I", str(scratch), str(server / "test/testCrashGuards.cpp"),
        "-o", str(executable),
    ], check=True)
    subprocess.run([str(executable)], check=True, timeout=15,
                   env={**os.environ, "UBSAN_OPTIONS": "halt_on_error=1"})
