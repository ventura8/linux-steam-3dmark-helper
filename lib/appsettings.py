#!/usr/bin/env python3
"""Toggle UL SystemInfo scanning in a 3DMark / PCMark app-settings.json.

usage: appsettings.py FILE on|off

"on" turns the scan on and hardware monitoring off: under Proton, SystemInfo's
monitoring process never stops after a benchmark, and the run waits for it forever.
"off" turns both off.
"""

import json
import sys

KEYS = ("SCAN_SYSTEM_INFO", "HARDWARE_MONITORING")


def main(argv):
    if len(argv) != 3 or argv[2] not in ("on", "off"):
        print(__doc__, file=sys.stderr)
        return 2
    path, scan = argv[1], argv[2] == "on"
    with open(path, encoding="utf-8") as f:
        settings = json.load(f)
    for entry in settings:
        for key in KEYS:
            if key in entry:
                entry[key] = scan and key == "SCAN_SYSTEM_INFO"
    with open(path, "w", encoding="utf-8") as f:
        json.dump(settings, f, ensure_ascii=False, separators=(",", ":"))
    print([(k, e[k]) for e in settings for k in KEYS if k in e])
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
