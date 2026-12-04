#!/usr/bin/env python3
"""Build and run the host-side tests. No device, no stock firmware needed.

    python tests/run_host_tests.py [--cc gcc] [--dbroot DIR] [-k NAME]

--dbroot runs the DBROOT tests against another database directory (for
example a private copy of your own player's DBROOT). Without it the fictional
fixture from tests/make_fixture_dbroot.py is generated and used; the expected
values in tests/fixture_dataset.h only hold for that fixture.

-k runs only tests whose names contain NAME, which is useful for quick local
iteration (for example, ``-k shuffle`` or ``-k keypad``).
"""
import argparse
import concurrent.futures
import glob
import os
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "build", "host_tests")
LVGL = os.path.join(ROOT, "third_party", "lvgl")
EXE = ".exe" if os.name == "nt" else ""

CORE = {
    "dbroot":  ["tests/test_dbroot.c", "src/core/nova_dbroot.c"],
    "lib":     ["tests/test_lib.c", "src/app/nova_lib.c", "src/core/nova_dbroot.c", "src/core/nova_search.c"],
    "shuffle": ["tests/test_shuffle.c", "src/core/nova_shuffle.c"],
    "search":  ["tests/test_search.c", "src/core/nova_search.c", "src/app/nova_libsearch.c",
                "src/app/nova_lib.c", "src/core/nova_dbroot.c"],
    "stream":  ["tests/test_stream.c", "src/app/nova_lib.c", "src/app/nova_libsearch.c",
                "src/core/nova_search.c", "src/core/nova_dbroot.c"],
    "player":  ["tests/test_player.c", "src/app/nova_player.c", "src/app/nova_lib.c",
                "src/core/nova_dbroot.c", "src/core/nova_shuffle.c", "src/core/nova_search.c"],
    "avrcp":   ["tests/test_avrcp.c", "src/core/nova_avrcp.c"],
}
NEEDS_DB = {"dbroot", "lib", "search", "stream", "player"}


def sh(cmd, **kw):
    r = subprocess.run(cmd, capture_output=True, text=True, encoding="utf-8", errors="replace", **kw)
    return r.returncode, r.stdout + r.stderr


def build_lvgl(cc, cflags):
    lib = os.path.join(OUT, "liblvgl_host.a")
    if os.path.exists(lib):
        return lib
    srcs = glob.glob(os.path.join(LVGL, "src", "**", "*.c"), recursive=True)
    if not srcs:
        sys.exit("third_party/lvgl is empty: run `git submodule update --init`")
    objs = []

    def one(c):
        o = os.path.join(OUT, "lvgl", os.path.relpath(c, LVGL).replace(os.sep, "_")[:-2] + ".o")
        rc, log = sh([cc] + cflags + ["-c", c, "-o", o])
        if rc:
            sys.exit(f"LVGL compile failed: {c}\n{log}")
        return o
    os.makedirs(os.path.join(OUT, "lvgl"), exist_ok=True)
    with concurrent.futures.ThreadPoolExecutor(os.cpu_count() or 4) as ex:
        objs = list(ex.map(one, srcs))
    rc, log = sh(["ar", "rcs", lib] + objs)
    if rc:
        sys.exit(log)
    return lib


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--cc", default="gcc")
    ap.add_argument("--dbroot")
    ap.add_argument("-k", metavar="NAME", help="run tests whose names contain NAME")
    a = ap.parse_args()
    os.makedirs(OUT, exist_ok=True)

    test_names = list(CORE) + ["keypad"]
    selected = [name for name in test_names if a.k is None or a.k in name]
    if not selected:
        ap.error(f"no tests match {a.k!r}; choose from: {', '.join(test_names)}")

    db = a.dbroot
    if not db and any(name in NEEDS_DB for name in selected):
        db = os.path.join(OUT, "fixture_dbroot")
        rc, log = sh([sys.executable, os.path.join(ROOT, "tests", "make_fixture_dbroot.py"), db])
        print(log.strip())
        if rc:
            return 1

    failed = []
    results = []
    base = [a.cc, "-std=gnu11", "-O2", "-Wall"]
    for name, files in CORE.items():
        if name not in selected:
            continue
        exe = os.path.join(OUT, f"test_{name}{EXE}")
        rc, log = sh(base + ["-o", exe] + [os.path.join(ROOT, f) for f in files])
        if rc:
            print(f"{name:8} BUILD FAILED\n{log}")
            failed.append(name)
            results.append((name, "BUILD FAILED", "compiler error"))
            continue
        rc, log = sh([exe] + ([db] if name in NEEDS_DB else []))
        last = log.strip().splitlines()[-1] if log.strip() else ""
        print(f"{name:8} {'ok ' if rc == 0 else 'FAIL'} {last}")
        if rc:
            print(log)
            failed.append(name)
        results.append((name, "OK" if rc == 0 else "FAILED", last))

    # Keypad translation + end-to-end UI navigation (links LVGL and the NOVA UI).
    if "keypad" in selected:
        ui_cflags = ["-std=gnu11", "-O1", "-w", "-DLV_CONF_INCLUDE_SIMPLE", "-DLV_COLOR_16_SWAP=0",
                     f"-I{os.path.join(ROOT, 'src')}", f"-I{LVGL}", f"-I{os.path.join(ROOT, 'src', 'ui')}"]
        lib = build_lvgl(a.cc, ui_cflags)
        ui_srcs = [os.path.join(ROOT, "tests", "test_keypad_nav.c")]
        for sub in ("core", "app", "ui", os.path.join("ui", "fonts")):
            ui_srcs += sorted(glob.glob(os.path.join(ROOT, "src", sub, "*.c")))
        exe = os.path.join(OUT, f"test_keypad_nav{EXE}")
        rc, log = sh([a.cc] + ui_cflags + ["-o", exe] + ui_srcs + [lib, "-lm"])
        if rc:
            print(f"keypad   BUILD FAILED\n{log}")
            failed.append("keypad_nav")
            results.append(("keypad", "BUILD FAILED", "compiler error"))
        else:
            rc, log = sh([exe])
            last = log.strip().splitlines()[-1] if log.strip() else ""
            print(f"keypad   {'ok ' if rc == 0 else 'FAIL'} {last}")
            if rc:
                print(log)
                failed.append("keypad_nav")
            results.append(("keypad", "OK" if rc == 0 else "FAILED", last))

    print("\nSummary")
    name_width = max(len("test"), *(len(name) for name, _, _ in results))
    status_width = max(len("status"), *(len(status) for _, status, _ in results))
    print(f"{'test':<{name_width}}  {'status':<{status_width}}  result")
    print(f"{'-' * name_width}  {'-' * status_width}  {'-' * 6}")
    for name, status, detail in results:
        print(f"{name:<{name_width}}  {status:<{status_width}}  {detail}")
    print(f"\n{len(results) - len(failed)} passed, {len(failed)} failed")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
