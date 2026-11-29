#!/usr/bin/env python3
"""Let 3DMark run Time Spy / Night Raid with the SystemInfo scan on under Proton.

usage: chorospatch.py CHOROS_JAR [--check]

UL SystemInfo learns the CPU's instruction sets from the CPUID SDK, which needs its
kernel driver (cpuz165.sys). Wine can't run that driver, so SystemInfo reports no
instruction sets and 3DMark's launcher (choros.jar) blocks the tests that require SSSE3:
"Your CPU does not support SSSE3". In ProductStateServiceImpl.
checkCpusForInstructionsSetRequirement() the problem is added when the required set
was not found (`iload 4; ifne <skip>`); this makes that branch unconditional.
Only use it on a CPU that really has the instruction sets (the helper checks
/proc/cpuinfo first).

Exit status: 0 patched (or already patched), 1 patch site not found, 2 usage.
With --check: 0 if patched, 3 if not yet patched.
"""

import os
import re
import sys
import tempfile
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
    if len(argv) not in (2, 3) or (len(argv) == 3 and argv[2] != "--check"):
        print(__doc__, file=sys.stderr)
        return 2
    jar = argv[1]
    with zipfile.ZipFile(jar) as z:
        try:
            patched, done = patch_class(z.read(CLASS))
        except (KeyError, ValueError) as e:
            print(f"not patched: {e}", file=sys.stderr)
            return 1
        if len(argv) == 3:
            return 0 if done else 3
        if done:
            print("already patched")
            return 0
        # a unique temporary file next to the jar: concurrent runs never share one
        fd, tmp = tempfile.mkstemp(
            prefix=".choros-", suffix=".jar", dir=os.path.dirname(os.path.abspath(jar))
        )
        try:
            with os.fdopen(fd, "wb") as f, zipfile.ZipFile(f, "w") as out:
                for info in z.infolist():
                    out.writestr(info, patched if info.filename == CLASS else z.read(info))
            os.replace(tmp, jar)
        except BaseException:
            os.unlink(tmp)
            raise
    print("patched")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
