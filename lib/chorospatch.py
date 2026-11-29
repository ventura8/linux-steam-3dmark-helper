#!/usr/bin/env python3
"""Let 3DMark run Time Spy / Night Raid with the SystemInfo scan on under Proton.

usage: chorospatch.py [--check] <choros.jar >patched.jar

Reads 3DMark's launcher jar on stdin and writes the patched jar to stdout; the caller
writes it next to the original and moves it into place (no file paths are taken).

UL SystemInfo learns the CPU's instruction sets from the CPUID SDK, which needs its
kernel driver (cpuz165.sys). Wine can't run that driver, so SystemInfo reports no
instruction sets and 3DMark's launcher (choros.jar) blocks the tests that require SSSE3:
"Your CPU does not support SSSE3". In ProductStateServiceImpl.
checkCpusForInstructionsSetRequirement() the problem is added when the required set
was not found (`iload 4; ifne <skip>`); this makes that branch unconditional.
Only use it on a CPU that really has the instruction sets (the helper checks
/proc/cpuinfo first).

Exit status: 0 patched jar written, 4 already patched (nothing written),
1 patch site not found, 2 usage. With --check: 0 if patched, 3 if not yet patched.
"""

import io
import re
import sys
import warnings
import zipfile

warnings.filterwarnings("ignore", "Duplicate name")  # the original jar has duplicates
CLASS = "com/futuremark/choros/service/ProductStateServiceImpl.class"
# iload 4; ifne <off>; getstatic (the $SwitchMap lookup that builds the problem).
# Patched: iconst_1; nop; ifne <off> - always taken; same length, target and stack
# map frames (a goto would need a new frame after it).
SITE = re.compile(rb"(\x15\x04\x9a|\x04\x00\x9a)(..)\xb2", re.DOTALL)


def patch_class(data):
    """Return (patched bytes, already_patched)."""
    hits = list(SITE.finditer(data))
    if len(hits) != 1:
        raise ValueError(f"instruction-set check not found unambiguously ({len(hits)})")
    m = hits[0]
    if m.group(1) == b"\x04\x00\x9a":
        return data, True
    i = m.start(1)
    return data[:i] + b"\x04\x00\x9a" + data[i + 3 :], False


def main(argv):
    check = argv[1:] == ["--check"]
    if argv[1:] and not check:
        print(__doc__, file=sys.stderr)
        return 2
    with zipfile.ZipFile(io.BytesIO(sys.stdin.buffer.read())) as z:
        try:
            patched, done = patch_class(z.read(CLASS))
        except (KeyError, ValueError) as e:
            print(f"not patched: {e}", file=sys.stderr)
            return 1
        if check:
            return 0 if done else 3
        if done:
            return 4
        out_buf = io.BytesIO()
        with zipfile.ZipFile(out_buf, "w") as out:
            for info in z.infolist():
                out.writestr(info, patched if info.filename == CLASS else z.read(info))
    sys.stdout.buffer.write(out_buf.getvalue())
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
