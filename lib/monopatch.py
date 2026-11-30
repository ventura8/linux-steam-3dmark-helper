#!/usr/bin/env python3
"""Give a Proton prefix its own Wine Mono with Process.CloseMainWindow() fixed.

usage: WINE_MONO_DIR=... PREFIX_MONO_DIR=... monopatch.py

Wine Mono's Process.CloseMainWindow() is a stub: TerminateProcess(handle, -2). On Windows
it posts WM_CLOSE and the program exits normally. PCMark 10's Web Browsing workload closes
Chromium that way and fails the run on any exit code but 0 or -1 ("process exitcode -2").

Wine prefers C:\\windows\\mono\\mono-2.0 in the prefix over Proton's own Wine Mono, so
PREFIX_MONO_DIR (that folder) is made a symlink mirror of WINE_MONO_DIR, with System.dll
copied and patched: the -2 becomes 0, i.e. a clean exit. The IL is located by its call
target - the TerminateProcess token that Process.Kill() calls with -1 - so it does not
depend on offsets. The Mono runtimes (bin/libmono-2.0-*.dll) are patched too, so a
thread may be renamed (see patch_libmono). A ".source" marker records the mirrored Wine Mono.
"""

import os
import re
import shutil
import struct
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


NAME_ERROR = b"Thread.Name can only be set once."
PATCH_VERSION = "2"  # bump when the patches change, so existing mirrors are rebuilt


def _sections(d):
    pe = struct.unpack_from("<I", d, 0x3C)[0]
    n = struct.unpack_from("<H", d, pe + 6)[0]
    osz = struct.unpack_from("<H", d, pe + 20)[0]
    return [struct.unpack_from("<IIII", d, pe + 24 + osz + 40 * i + 8) for i in range(n)], pe + 24


def patch_libmono(data):
    """Let Thread.Name be set again (as .NET Core does): Mono's runtime raises
    "Thread.Name can only be set once." when a reused thread-pool thread is named again,
    which makes PCMark's local result server drop a result. The check is
    `test al,2; je <set name>` just before the error: make that je unconditional."""
    d = bytearray(data)
    secs, opt = _sections(d)
    s = d.find(NAME_ERROR)
    if s < 0:
        raise ValueError("Thread.Name error string not found")
    srva = next(va + s - raw for vs, va, rs, raw in secs if raw <= s < raw + rs)
    is64 = struct.unpack_from("<H", d, opt)[0] == 0x20B
    base = struct.unpack_from("<Q" if is64 else "<I", d, opt + 24 if is64 else opt + 28)[0]
    refs = []
    for _vs, va, rs, raw in secs:
        for o in range(raw, raw + rs - 4):
            v = struct.unpack_from("<i" if is64 else "<I", d, o)[0]
            if (is64 and v == srva - (va + o - raw + 4)) or (not is64 and v == base + srva):
                refs.append(o)
    hits = []
    for r in refs:
        j = d.rfind(b"\xa8\x02\x74", max(0, r - 0x60), r)
        if j >= 0:
            hits.append(j + 2)
    if len(hits) != 1:
        raise ValueError(f"Thread.Name check not found unambiguously ({len(hits)})")
    d[hits[0]] = 0xEB  # je -> jmp
    return bytes(d)


def main(argv):
    wine_mono, prefix_mono = os.environ.get("WINE_MONO_DIR"), os.environ.get("PREFIX_MONO_DIR")
    if argv[1:] or not wine_mono or not prefix_mono:
        print(__doc__, file=sys.stderr)
        return 2
    # Steam (deb, Snap or Flatpak) keeps Proton and its prefixes under the user's home;
    # accept only a Wine Mono folder and a prefix's Mono folder there
    home = os.path.realpath(os.path.expanduser("~"))
    src = os.path.realpath(wine_mono)
    dst = os.path.join(os.path.realpath(os.path.dirname(prefix_mono.rstrip(os.sep))), "mono-2.0")
    for path in (src, dst):
        if os.path.commonpath([home, path]) != home:
            print(f"not under {home}: {path}", file=sys.stderr)
            return 2
    if not os.path.basename(src).startswith("wine-mono-") or not dst.endswith(
        os.path.join("drive_c", "windows", "mono", "mono-2.0")
    ):
        print(
            "expected WINE_MONO_DIR=.../wine-mono-*, PREFIX_MONO_DIR=.../windows/mono/mono-2.0",
            file=sys.stderr,
        )
        return 2
    marker = os.path.join(dst, ".source")
    if os.path.exists(marker):
        with open(marker, encoding="utf-8") as f:
            if f.read() == f"{src}\n{PATCH_VERSION}":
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
    for arch in ("x86", "x86_64"):
        p = os.path.join(src, "bin", f"libmono-2.0-{arch}.dll")
        if os.path.exists(p):
            with open(p, "rb") as f:
                patched[p] = patch_libmono(f.read())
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
        f.write(f"{src}\n{PATCH_VERSION}")
    shutil.rmtree(dst, ignore_errors=True)
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    os.replace(tmp, dst)
    print(f"patched {len(patched)} files")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
