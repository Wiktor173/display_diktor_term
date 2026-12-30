#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Host-тесты чистой логики событий (этап 2 плана, Ф-058).

Компилирует esphome/tests/test_events.cpp на ПК и запускает.
Компилятор ищется в порядке: переменная CXX -> g++ -> clang++ -> ziglang
(LLVM/Clang из pip-пакета ziglang: `python -m ziglang c++`).

Запуск:
    python esphome/tests/run_tests.py
    python esphome/tests/run_tests.py --verbose
"""

from __future__ import annotations

import os
import shlex
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

TESTS_DIR = Path(__file__).resolve().parent
ESPHOME_DIR = TESTS_DIR.parent
SRC = TESTS_DIR / "test_events.cpp"


def find_compiler(verbose: bool = False) -> list[str] | None:
    env = os.environ.get("CXX")
    if env:
        parts = shlex.split(env, posix=False)
        if parts and shutil.which(parts[0]):
            return parts
    for name in ("g++", "clang++", "clang-cl"):
        exe = shutil.which(name)
        if exe:
            return [exe]
    try:
        rc = subprocess.run(
            [sys.executable, "-m", "ziglang", "version"],
            stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=30,
        )
        if rc.returncode == 0:
            return [sys.executable, "-m", "ziglang", "c++"]
    except Exception:  # noqa: BLE001
        pass
    if verbose:
        print("Компилятор C++ не найден (нужен g++/clang++/ziglang)")
    return None


def main() -> int:
    verbose = "--verbose" in sys.argv[1:]
    compiler = find_compiler(verbose)
    if compiler is None:
        print("HOST TESTS: FAIL (не найден компилятор C++: установите g++/clang++ или pip install ziglang)")
        return 1

    build_dir = Path(tempfile.gettempdir()) / "panel_admin_host_tests"
    build_dir.mkdir(parents=True, exist_ok=True)
    exe = build_dir / ("test_events.exe" if os.name == "nt" else "test_events")

    cmd = [
        *compiler,
        "-std=c++17",
        "-O0",
        "-Wall",
        "-Wextra",
        "-I", str(ESPHOME_DIR / "logic"),
        "-I", str(ESPHOME_DIR / "ui"),
        str(SRC),
        "-o", str(exe),
    ]
    if verbose:
        print("Компиляция:", " ".join(cmd))
    comp = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                          encoding="utf-8", errors="replace")
    if comp.returncode != 0:
        print("HOST TESTS: FAIL (ошибка компиляции)")
        print(comp.stdout[-4000:])
        return 1
    if verbose and comp.stdout.strip():
        print(comp.stdout.strip())

    run = subprocess.run([str(exe)], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                         encoding="utf-8", errors="replace", timeout=60)
    out = (run.stdout or "").strip()
    if out:
        print(out)
    if run.returncode != 0 or "fail=0" not in out:
        print("HOST TESTS: FAIL")
        return 1
    print("HOST TESTS: PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
