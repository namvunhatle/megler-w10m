#!/usr/bin/env python3
"""art-thumb.py <libart.so> <art-thumb.o> <out>: Megler's build of Android 9's ART (lib-art/libart.so) made to run no code in
ARM state, which Windows Phone 8.1 does not keep a thread in: five functions of its assembly are put in Thumb-2 in their place
(art-thumb.S), their callers and pointers follow, and the interpreter is always the one in C++, not mterp, whose handlers are
ARM code throughout. Everything is found by its bytes; a file that is not as expected is refused, and nothing is written."""
import struct, sys

lib, obj, out = sys.argv[1:]
b = bytearray(open(lib, 'rb').read())


def sections(o):
    at, = struct.unpack_from('<I', o, 32)
    n, names = struct.unpack_from('<HH', o, 48)
    s = [struct.unpack_from('<10I', o, at + 40 * i) for i in range(n)]
    name = lambda x: o[s[names][4] + x:o.index(b'\0', s[names][4] + x)].decode()
    return {name(x[0]): o[x[4]:x[4] + x[5]] for x in s if x[1] == 1}


code = sections(open(obj, 'rb').read())
loads = [struct.unpack_from('<8I', b, struct.unpack_from('<I', b, 28)[0] + 32 * i) for i in range(struct.unpack_from('<H', b, 44)[0])]
text = next(p for p in loads if p[0] == 1 and p[6] & 1)
data = next(p for p in loads if p[0] == 1 and p[6] & 2)
assert text[1] == text[2] and data[1] == data[2], 'offsets are not addresses'


def only(what, start=0):
    i = b.find(what, start)
    assert i >= 0 and b.find(what, i + 1) < 0, 'not there once: ' + what.hex()
    return i


# The functions in ARM state: how each begins, and the room it has.
arm = {
    'long_jump': (bytes.fromhex('200a91ec3c2090e538e090e50c0080e2f83f90e8'), 36),
    'shl': (bytes.fromhex('3f2002e21112a0e1203062e2'), 32),
    'memcmp16': (bytes.fromhex('00f0d0f500f0d1f5010050e1'), 0x100),
}
at = {k: only(v[0]) for k, v in arm.items()}
right = bytes.fromhex('3f2002e23002a0e1203062e2')
at['shr'] = b.find(right)
at['ushr'] = only(right, at['shr'] + 1)
room = {**{k: v[1] for k, v in arm.items()}, 'shr': 32, 'ushr': 32}
assert b[at['shr'] + 20:at['shr'] + 24] == bytes.fromhex('510ca051') and b[at['ushr'] + 20:at['ushr'] + 24] == bytes.fromhex('310ca051')
for k, a in at.items():
    assert len(code[k]) <= room[k] and a % 4 == 0, k
    b[a:a + len(code[k])] = code[k]


def target(a):
    """What the `blx` at `a` goes to, or None."""
    h, l = struct.unpack_from('<HH', b, a)
    if h & 0xf800 != 0xf000 or l & 0xd001 != 0xc000: return None
    s, j1, j2 = h >> 10 & 1, l >> 13 & 1, l >> 11 & 1
    off = s << 24 | (1 - (j1 ^ s)) << 23 | (1 - (j2 ^ s)) << 22 | (h & 0x3ff) << 12 | (l & 0x7ff) << 1
    return (a + 4 & ~3) + off - (s << 25)


def bl(a, to):
    off = to - (a + 4)
    s = off >> 24 & 1
    j1, j2 = 1 - (off >> 23 & 1) ^ s, 1 - (off >> 22 & 1) ^ s
    struct.pack_into('<HH', b, a, 0xf000 | s << 10 | off >> 12 & 0x3ff, 0xd000 | j1 << 13 | j2 << 11 | off >> 1 & 0x7ff)


where = {v: k for k, v in at.items()}
mterp = only(bytes.fromhex('f84f2de9083082e5101082e50060a0e1'))
calls = {}
for a in range(text[1], text[1] + text[4] - 4, 2):
    t = target(a)
    if t in where or t == mterp: calls.setdefault(where.get(t, 'mterp'), []).append(a)
assert {k: len(v) for k, v in calls.items()} == {'long_jump': 1, 'memcmp16': 1, 'mterp': 1}, calls
for k in ('long_jump', 'memcmp16'): bl(calls[k][0], at[k])
pointed = []
for a in range(data[1], data[1] + data[4] - 3, 4):
    v, = struct.unpack_from('<I', b, a)
    if v in where:
        struct.pack_into('<I', b, a, v | 1)
        pointed.append(where[v])
assert sorted(pointed) == ['shl', 'shr', 'ushr'], pointed

# Execute() (interpreter.cc) leaves mterp where something asks for the interpreter in C++ (MterpShouldSwitchInterpreters, in
# line here): the first of its tests before mterp's call always says so. ldrb r1,[r0,#0x20e]; cmp; itt eq; ldrb r1,[r0,#0x211];
# cmp; bne <switch>.
tests = bytes.fromhex('90f80e12002904bf90f811120029')
call = calls['mterp'][0]
a = b.rfind(tests, call - 0x80, call)
assert a >= 0 and b[a + len(tests) + 1] == 0xd1, 'the test before mterp'
a += len(tests)
assert b[a] < 0x80
b[a + 1] = 0xe0
open(out, 'wb').write(b)
print('in Thumb now:', ', '.join(f'{k} at {v:x}' for k, v in at.items()), f'; the test at {a:x} always leaves mterp')
