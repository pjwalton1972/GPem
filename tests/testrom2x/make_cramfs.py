# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
# Makes shell.cramfs, the small disc image that shell.gpe mounts. Args: output
import struct, sys, zlib
tree = {'long.txt': b''.join(b'line %d of a longer file\n' % i for i in range(700)), 'holes': bytes(9000), 'words': {'hello.txt': b'Hello from a disc image\n'}}
out = bytearray(76)
def inode(mode, size, name, offset): return struct.pack('<III', mode, size, len(name) // 4 | offset // 4 << 6) + name
def pad(name): n = name.encode(); return n + bytes(-len(n) % 4)
def data(d):
    at = len(out); blocks = [d[i:i + 4096] for i in range(0, len(d), 4096)]
    out.extend(bytes(4 * len(blocks)))
    for i, b in enumerate(blocks):
        if any(b): out.extend(zlib.compress(b, 9))
        struct.pack_into('<I', out, at + i * 4, len(out))
    out.extend(bytes(-len(out) % 4))
    return at
def folder(t):
    size = sum(12 + len(pad(n)) for n in t); at = len(out); out.extend(bytes(size)); p = at
    for n, v in sorted(t.items()):
        sub = isinstance(v, dict)
        o, s = folder(v) if sub else (data(v), len(v))
        e = inode(0o40755 if sub else 0o100644, s, pad(n), o)
        out[p:p + len(e)] = e; p += len(e)
    return at, size
o, s = folder(tree)
out[:76] = struct.pack('<IIII16s4I16s', 0x28CD3D45, len(out), 3, 0, b'Compressed ROMFS', 0, 0, 0, 5, b'Compressed') + inode(0o40755, s, b'', o)
open(sys.argv[1], 'wb').write(out)
