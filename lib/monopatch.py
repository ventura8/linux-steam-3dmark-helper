#!/usr/bin/env python3
"""Give a Proton prefix its own Wine Mono with Process.CloseMainWindow() fixed.

usage: monopatch.py WINE_MONO_DIR PREFIX_MONO_DIR

Wine Mono's Process.CloseMainWindow() is a stub: TerminateProcess(handle, -2). On Windows
it posts WM_CLOSE and the program exits normally. PCMark 10's Web Browsing workload closes
Chromium that way and fails the run on any exit code but 0 or -1 ("process exitcode -2").

Wine prefers C:\\windows\\mono\\mono-2.0 in the prefix over Proton's own Wine Mono, so
PREFIX_MONO_DIR (that folder) is made a symlink mirror of WINE_MONO_DIR, with System.dll
copied and patched: the -2 becomes 0, i.e. a clean exit. The IL is located by its call
target - the TerminateProcess token that Process.Kill() calls with -1 - so it does not
depend on offsets. A ".source" marker records which Wine Mono was mirrored.
"""

import os
import re
import shutil
import sys

KILL = re.compile(rb"\x15\x28(....)", re.DOTALL)  # ldc.i4.m1; call <token>   (Kill)
CLOSE = b"\x1f\xfe\x28"  # ldc.i4.s -2; call <token>                  (CloseMainWindow)
FIXED = b"\x16\x00\x28"  # ldc.i4.0; nop; call <token>


def patch_system_dll(data):
    tokens = {m.group(1) for m in KILL.finditer(data)}
    hits = [t for t in tokens if data.count(CLOSE + t) == 1]
    if len(hits) != 1:
        raise ValueError(f"CloseMainWindow stub not found unambiguously ({len(hits)} candidates)")
    return data.replace(CLOSE + hits[0], FIXED + hits[0])


def main(argv):
    if len(argv) != 3:
        print(__doc__, file=sys.stderr)
        return 2
    src, dst = os.path.realpath(argv[1]), argv[2]
    marker = os.path.join(dst, ".source")
    if os.path.exists(marker):
        with open(marker, encoding="utf-8") as f:
            if f.read() == src:
                print("unchanged")
                return 0
    systems = [
        os.path.join(d, f)
        for d, _, files in os.walk(src)
        for f in files
        if f == "System.dll" and ("4.0.0.0__b77a5c561934e089" in d or d.endswith("4.5"))
    ]
    if not systems:
        raise SystemExit(f"no System.dll under {src}")
    patched = {}
    for p in systems:
        with open(p, "rb") as f:
            patched[p] = patch_system_dll(f.read())
    tmp = dst + ".tmp"
    shutil.rmtree(tmp, ignore_errors=True)
    for d, _dirs, files in os.walk(src):
        rel = os.path.relpath(d, src)
        os.makedirs(os.path.join(tmp, rel), exist_ok=True)
        for f in files:
            s = os.path.join(d, f)
            t = os.path.join(tmp, rel, f)
            if s in patched:
                with open(t, "wb") as out:
                    out.write(patched[s])
            else:
                os.symlink(s, t)
    with open(os.path.join(tmp, ".source"), "w", encoding="utf-8") as f:
        f.write(src)
    shutil.rmtree(dst, ignore_errors=True)
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    os.replace(tmp, dst)
    print(f"patched {len(patched)} System.dll")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
