#!/usr/bin/env python3
"""Build a simple in-memory image containing named jll files.

Layout (little-endian):
  4 bytes magic "JLL1"
  u32 count
  repeated count times:
    u32 name_len
    u32 data_len
    u32 data_offset   (relative to image base)
    name bytes padded to 4-byte boundary
  file data, 4-byte aligned

Usage: mk-jll-image.py OUT NAME1 FILE1 [NAME2 FILE2 ...]
"""
import struct
import sys

def pad4(n):
    return (n + 3) & ~3

def main():
    if len(sys.argv) < 4 or (len(sys.argv) - 2) % 2 != 0:
        print("usage: mk-jll-image.py OUT NAME FILE [NAME FILE ...]", file=sys.stderr)
        return 2
    out = sys.argv[1]
    pairs = []
    args = sys.argv[2:]
    for i in range(0, len(args), 2):
        name = args[i].encode()
        with open(args[i + 1], 'rb') as f:
            data = f.read()
        pairs.append((name, data))

    table_len = 8
    for name, _ in pairs:
        table_len += 12 + pad4(len(name))
    offsets = []
    cur = (table_len + 3) & ~3
    for _, data in pairs:
        offsets.append(cur)
        cur += len(data)
        cur = (cur + 3) & ~3

    with open(out, 'wb') as f:
        f.write(b'JLL1')
        f.write(struct.pack('<I', len(pairs)))
        names_blob = bytearray()
        for (name, data), off in zip(pairs, offsets):
            f.write(struct.pack('<III', len(name), len(data), off))
            f.write(name)
            f.write(b'\0' * (pad4(len(name)) - len(name)))
        # pad table to 4 bytes
        pos = f.tell()
        if pos % 4:
            f.write(b'\0' * (4 - (pos % 4)))
        for (name, data), off in zip(pairs, offsets):
            assert f.tell() == off, (f.tell(), off)
            f.write(data)
            pos = f.tell()
            if pos % 4:
                f.write(b'\0' * (4 - (pos % 4)))
    print(out)

if __name__ == '__main__':
    sys.exit(main())
