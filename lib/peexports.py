#!/usr/bin/env python3
"""Print the exported function names of a PE (Windows) DLL, one per line.

usage: peexports.py FILE.dll

Used to check that the PCMark 10 mfplat wrapper forwards every export of the
installed Proton's mfplat.dll before it is put into the prefix.
"""

import struct
import sys


def exports(path):
    with open(path, "rb") as f:
        data = f.read()
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    if data[pe : pe + 4] != b"PE\0\0":
        raise ValueError("not a PE file")
    nsec = struct.unpack_from("<H", data, pe + 6)[0]
    opt_size = struct.unpack_from("<H", data, pe + 20)[0]
    opt = pe + 24
    magic = struct.unpack_from("<H", data, opt)[0]
    dirs = opt + (112 if magic == 0x20B else 96)  # PE32+ / PE32
    exp_rva = struct.unpack_from("<I", data, dirs)[0]
    if not exp_rva:
        return []
    sections = []
    for i in range(nsec):
        s = opt + opt_size + 40 * i
        vsize, va, rsize, raw = struct.unpack_from("<IIII", data, s + 8)
        sections.append((va, max(vsize, rsize), raw))

    def off(rva):
        for va, size, raw in sections:
            if va <= rva < va + size:
                return raw + rva - va
        raise ValueError(f"RVA {rva:#x} outside sections")

    e = off(exp_rva)
    nnames, _, names_rva = struct.unpack_from("<III", data, e + 24)
    names = []
    for i in range(nnames):
        n = off(struct.unpack_from("<I", data, off(names_rva) + 4 * i)[0])
        names.append(data[n : data.index(b"\0", n)].decode("ascii"))
    return names


def main(argv):
    if len(argv) != 2:
        print(__doc__, file=sys.stderr)
        return 2
    for name in exports(argv[1]):
        print(name)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
