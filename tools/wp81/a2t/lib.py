#!/usr/bin/env python3
"""mg_a2t_library over real ARM libraries, as the loader runs it: what it finds, rewrites and refuses.

    lib.py <lib.so>...              LIST=1: the functions rewritten, by name
"""
import ctypes, os, struct, subprocess, sys, tempfile

SRC = os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../../core/src/arm/mg_a2t.c')
LOAD = 0x40000000
ISLE_SIZE = 0x200000

ISLAND = ctypes.CFUNCTYPE(ctypes.c_bool, ctypes.c_void_p, ctypes.c_uint32, ctypes.c_uint32, ctypes.c_uint32, ctypes.POINTER(ctypes.c_uint32))
ABS = ctypes.CFUNCTYPE(None, ctypes.c_void_p, ctypes.c_uint32)
TP = ctypes.CFUNCTYPE(ctypes.c_uint32, ctypes.POINTER(ctypes.c_uint8), ctypes.c_int)
ACCEPTED = ctypes.CFUNCTYPE(None, ctypes.c_void_p, ctypes.c_uint32, ctypes.c_int)


class Stats(ctypes.Structure):
    _fields_ = [(n, ctypes.c_uint32) for n in ('functions', 'instructions', 'pieces', 'refused', 'single', 'failed')] + [
        ('refused_at', ctypes.c_uint32 * 8), ('refused_for', ctypes.c_uint32 * 8)]


class A2T(ctypes.Structure):
    _fields_ = [('base', ctypes.c_void_p), ('load', ctypes.c_uint32), ('lo', ctypes.c_uint32), ('hi', ctypes.c_uint32),
                ('code', ctypes.c_void_p), ('ncode', ctypes.c_int), ('starts', ctypes.c_void_p), ('nstarts', ctypes.c_uint32),
                ('thumb', ctypes.c_void_p), ('nthumb', ctypes.c_uint32), ('arm', ctypes.c_void_p), ('narm', ctypes.c_uint32),
                ('maybe', ctypes.c_void_p), ('nmaybe', ctypes.c_uint32), ('ctx', ctypes.c_void_p), ('island', ISLAND),
                ('absolute', ABS), ('tp', TP), ('svc', ABS), ('accepted', ACCEPTED), ('stats', Stats), ('svc_entry', ctypes.c_uint32)]


class Elf(ctypes.Structure):
    _fields_ = [('symtab', ctypes.c_void_p), ('nsyms', ctypes.c_uint32), ('exidx', ctypes.c_void_p), ('nexidx', ctypes.c_uint32),
                ('data', ctypes.c_void_p), ('ndata', ctypes.c_int), ('vmax', ctypes.c_uint32), ('init', ctypes.c_uint32),
                ('fini', ctypes.c_uint32)]


def build():
    so = os.path.join(tempfile.mkdtemp(), 'liba2t.so')
    subprocess.check_call([os.environ.get('CC', 'gcc'), '-shared', '-fPIC', '-O1', '-g', '-o', so, SRC])
    return ctypes.CDLL(so)


class Library:
    def __init__(self, lib, path):
        d = open(path, 'rb').read()
        if d[:5] != b'\x7fELF\x01':
            raise ValueError
        phoff, shoff = struct.unpack_from('<II', d, 28)
        phn, shent, shn = struct.unpack_from('<HHH', d, 44)
        ph = [struct.unpack_from('<8I', d, phoff + 32 * i) for i in range(phn)]
        sh = [struct.unpack_from('<10I', d, shoff + 40 * i) for i in range(shn)]
        loads = [p for p in ph if p[0] == 1]
        self.vmax = (max(p[2] + p[5] for p in loads) + 0xFFFF) & ~0xFFFF
        self.image = ctypes.create_string_buffer(self.vmax + ISLE_SIZE)
        self.base = ctypes.addressof(self.image)
        for p in loads:
            ctypes.memmove(self.base + p[2], d[p[1]:p[1] + p[4]], p[4])
        self.loads = loads
        dynsym = next(s for s in sh if s[1] == 11)
        strtab = sh[dynsym[6]]
        self.symbols = {}                        # name -> (value, size)
        self.names = {}
        for i in range(dynsym[5] // 16):
            nm, val, size, info, other, shndx = struct.unpack_from('<IIIBBH', d, dynsym[4] + 16 * i)
            if shndx and info & 15 in (1, 2):
                name = d[strtab[4] + nm:d.index(b'\0', strtab[4] + nm)].decode()
                self.symbols[name] = (val, size)
                if info & 15 == 2:
                    self.names[val & ~1] = name
        x = next(p for p in loads if p[6] & 1)
        lo, hi = x[2], x[2] + x[4]
        self.isle = self.vmax
        self.absolutes, self.svcs, self.accepted = [], [], []

        def island(ctx, near, size, reach, at):
            if reach and abs(self.isle + size - near) >= reach:
                return False
            at[0] = self.isle
            self.isle += (size + 3) & ~3
            return self.isle <= self.vmax + ISLE_SIZE

        def tp(out, reg):
            for i, b in enumerate(struct.pack('<HHHH', 0xEE1D, reg << 12 | 0x0F50, 0xBF00, 0xBF00)):
                out[i] = b
            return 4

        # the PLT, as arm/mg_patch.c makes it before: ldr pc, [pc, #-4] ; .word a piece
        self.plt = {}
        jmprel = next((s for s in sh if s[1] == 9 and s[9] == 8 and d[sh[s[7]][4]:][:0] == b'' and s[7]), None)
        slots = {}
        for s in sh:
            if s[1] == 9:                        # SHT_REL
                for i in range(s[5] // 8):
                    off, info = struct.unpack_from('<II', d, s[4] + 8 * i)
                    if info & 255 == 22:         # R_ARM_JUMP_SLOT
                        slots[off] = info >> 8
        v = lo
        while v + 12 <= hi:
            w0, w1, w2 = struct.unpack_from('<III', self.image, v)
            if w0 & 0xFFFFF000 == 0xE28FC000 and w1 & 0xFFFFF000 == 0xE28CC000 and w2 & 0xFFFFF000 == 0xE5BCF000:
                imm = lambda w: (w & 255) >> ((w >> 8 & 15) * 2) | (w & 255) << (32 - (w >> 8 & 15) * 2) & 0xFFFFFFFF
                slot = (v + 8 + imm(w0) + imm(w1) + (w2 & 0xFFF)) & 0xFFFFFFFF
                if slot in slots:
                    nm = struct.unpack_from('<I', d, dynsym[4] + 16 * slots[slot])[0]
                    self.plt[v] = d[strtab[4] + nm:d.index(b'\0', strtab[4] + nm)].decode()
                    struct.pack_into('<II', self.image, v, 0xE51FF004, (LOAD + self.isle) | 1)
                    struct.pack_into('<HHHHI', self.image, self.isle, 0xF8DF, 0xC004, 0xF8DC, 0xF000, LOAD + slot)
                    self.isle += 12
                    v += 8
            v += 4

        self.cb = (ISLAND(island), ABS(lambda c, a: self.absolutes.append(a)), TP(tp), ABS(lambda c, a: self.svcs.append(a)),
                   ACCEPTED(lambda c, a, why: self.accepted.append((a, why))))
        code = [s for s in sh if s[2] & 4 and s[1] == 1]
        self.code = (ctypes.c_uint32 * 2 * len(code))(*[(s[3], s[3] + s[5]) for s in code])
        data = [p for p in loads if not p[6] & 1]
        self.data = (ctypes.c_uint32 * 2 * len(data))(*[(p[2], p[2] + p[4]) for p in data])
        self.t = A2T(base=self.base, load=LOAD, lo=lo, hi=hi, code=ctypes.addressof(self.code), ncode=len(code),
                     island=self.cb[0], absolute=self.cb[1], tp=self.cb[2], svc=self.cb[3], accepted=self.cb[4])
        ex = next((p for p in ph if p[0] == 0x70000001), None)
        dyn = next(p for p in ph if p[0] == 2)
        tags = dict(struct.unpack_from('<II', d, dyn[1] + 8 * i) for i in range(dyn[4] // 8))
        self.elf = Elf(symtab=self.base + dynsym[3], nsyms=dynsym[5] // 16, exidx=self.base + ex[2] if ex else None,
                       nexidx=ex[5] // 8 if ex else 0, data=ctypes.addressof(self.data), ndata=len(data), vmax=self.vmax,
                       init=tags.get(12, 0), fini=tags.get(13, 0))
        self.original = bytes(self.image)
        lib.mg_a2t_library(ctypes.byref(self.t), ctypes.byref(self.elf))
        self.stats = self.t.stats


def main():
    lib = build()
    for path in sys.argv[1:]:
        try:
            l = Library(lib, path)
        except ValueError:
            continue
        s = l.stats
        if not s.functions and not s.refused:
            continue
        print('%-22s functions %4d  instructions %6d  pieces %4d  single %3d  refused %3d  failed %d  plt %d  island %d' % (
            os.path.basename(path), s.functions, s.instructions, s.pieces, s.single, s.refused, s.failed, len(l.plt), l.isle - l.vmax))
        for i in range(min(s.refused, 8)):
            at, why = s.refused_at[i], s.refused_for[i]
            print('      refused %x %s: at %x word %08x' % (at, l.names.get(at, ''), why, struct.unpack_from('<I', l.original, why)[0]))
        if os.environ.get('LIST'):
            for at, why in sorted(l.accepted):
                print('      %x %s %s' % (at, 'said ARM' if not why else 'found', l.names.get(at, '')))


if __name__ == '__main__':
    main()
