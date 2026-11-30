#!/usr/bin/env python3
"""Patch 3DMark's launcher (choros.jar) for Proton.

usage: chorospatch.py [--check] <choros.jar >patched.jar

Reads 3DMark's launcher jar on stdin and writes the patched jar to stdout; the caller
writes it next to the original and moves it into place (no file paths are taken).

1. CPU check. UL SystemInfo learns the CPU's instruction sets from the CPUID SDK, which
   needs its kernel driver (cpuz165.sys). Wine can't run that driver, so SystemInfo
   reports no instruction sets and the launcher blocks the tests that require SSSE3:
   "Your CPU does not support SSSE3". In ProductStateServiceImpl.
   checkCpusForInstructionsSetRequirement() the problem is added when the required set
   was not found (`iload 4; ifne <skip>`); this makes that branch unconditional.
   Only use it on a CPU that really has the instruction sets (the helper checks
   /proc/cpuinfo first).
2. Java splash. SplashScreen.show() makes a Swing window visible; AWT then looks up the
   window under the mouse pointer and sends it a message. When that is a window of
   3DMark.exe (which waits for the launcher without pumping messages), both hang
   before the UI appears (seen on a headless Xfce box). The splash is cosmetic
   (3DMark.exe shows its own), so it is created but not shown: setVisible(true) becomes
   setVisible(false) (`iconst_1` -> `iconst_0`, same length, same stack).

Exit status: 0 patched jar written, 4 already patched (nothing written),
1 a patch site not found, 2 usage. With --check: 0 if patched, 3 if not yet patched.
"""

import io
import re
import sys
import warnings
import zipfile

warnings.filterwarnings("ignore", "Duplicate name")  # the original jar has duplicates

# (class, site with the original/patched alternatives as group 1, original, patched)
PATCHES = [
    # iload 4; ifne <off>; getstatic -> iconst_1; nop; ifne <off>: always taken; same
    # length, target and stack map frames (a goto would need a new frame after it)
    (
        "com/futuremark/choros/service/ProductStateServiceImpl.class",
        re.compile(rb"(\x15\x04\x9a|\x04\x00\x9a)(..)\xb2", re.DOTALL),
        b"\x15\x04\x9a",
        b"\x04\x00\x9a",
    ),
    # iconst_1; invokevirtual #39 (JFrame.setVisible) -> iconst_0; invokevirtual #39
    (
        "com/futuremark/choros/util/SplashScreen.class",
        re.compile(rb"([\x04\x03])(\xb6\x00\x27)"),
        b"\x04",
        b"\x03",
    ),
]


def patch_class(data, site, original, patched):
    """Return (patched bytes, already_patched)."""
    hits = list(site.finditer(data))
    if len(hits) != 1:
        raise ValueError(f"patch site not found unambiguously ({len(hits)})")
    m = hits[0]
    if m.group(1) == patched:
        return data, True
    if m.group(1) != original:
        raise ValueError("unexpected bytes at the patch site")
    i = m.start(1)
    return data[:i] + patched + data[i + len(original) :], False


def main(argv):
    check = argv[1:] == ["--check"]
    if argv[1:] and not check:
        print(__doc__, file=sys.stderr)
        return 2
    with zipfile.ZipFile(io.BytesIO(sys.stdin.buffer.read())) as z:
        changed = {}
        try:
            for cls, site, original, patched in PATCHES:
                data, done = patch_class(z.read(cls), site, original, patched)
                if not done:
                    changed[cls] = data
        except (KeyError, ValueError) as e:
            print(f"not patched: {e}", file=sys.stderr)
            return 1
        if check:
            return 3 if changed else 0
        if not changed:
            return 4
        out_buf = io.BytesIO()
        with zipfile.ZipFile(out_buf, "w") as out:
            for info in z.infolist():
                out.writestr(info, changed.get(info.filename) or z.read(info))
    sys.stdout.buffer.write(out_buf.getvalue())
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
