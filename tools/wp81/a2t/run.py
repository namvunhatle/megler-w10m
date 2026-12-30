#!/usr/bin/env python3
"""libcrypto's own functions, as the file has them and as translated, on the same inputs.

In the translated run a thread may be in ARM state for one thing alone: a function's first word, `ldr pc, [pc, #-4]`.

    run.py <libcrypto.so> [rounds]
"""
import os, random, struct, sys
from unicorn import Uc, UcError, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE, UC_HOOK_MEM_READ
from unicorn.arm_const import *

sys.path.append(os.path.dirname(os.path.abspath(__file__)))
import lib as L

HEAP, STACK, END = 0x20000000, 0x30000000, 0x50000000
ARGS = [UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3]


def packed(d):
    assert d[:4] == b'APS2'
    pos = 4

    def num():
        nonlocal pos
        value = shift = 0
        while True:
            b = d[pos]
            pos += 1
            value |= (b & 127) << shift
            shift += 7
            if not b & 128:
                return value - (1 << shift) if b & 64 else value

    out = []
    count, offset = num(), num()
    info = 0
    while len(out) < count:
        size, flags = num(), num()
        delta = num() if flags & 2 else 0
        if flags & 1:
            info = num()
        if flags & 8 and flags & 4:
            num()
        for _ in range(size):
            offset += delta if flags & 2 else num()
            if not flags & 1:
                info = num()
            if flags & 8 and not flags & 4:
                num()
            out.append((offset & 0xFFFFFFFF, info & 0xFFFFFFFF))
    return out


def relocate(image, path, imports):
    """As the loader fills in addresses; what the library does not define is a stub at END + 4 * n."""
    d = open(path, 'rb').read()
    shoff, = struct.unpack_from('<I', d, 32)
    shn, = struct.unpack_from('<H', d, 48)
    sh = [struct.unpack_from('<10I', d, shoff + 40 * i) for i in range(shn)]
    dynsym = next(s for s in sh if s[1] == 11)
    for s in sh:
        if s[1] == 9:
            entries = [struct.unpack_from('<II', d, s[4] + 8 * i) for i in range(s[5] // 8)]
        elif s[1] == 0x60000001:                  # Android's packed form
            entries = packed(d[s[4]:s[4] + s[5]])
        elif s[1] == 19:                          # SHT_RELR
            entries, at = [], 0
            for w in struct.unpack('<%dI' % (s[5] // 4), d[s[4]:s[4] + s[5]]):
                if not w & 1:
                    entries.append((w, 23))
                    at = w + 4
                else:
                    entries += [(at + 4 * i, 23) for i in range(31) if w >> (i + 1) & 1]
                    at += 124
        else:
            continue
        for off, info in entries:
            kind, sym = info & 255, info >> 8
            val, = struct.unpack_from('<I', d, dynsym[4] + 16 * sym + 4)
            if kind in (2, 21, 22) and sym and not val:
                nm, = struct.unpack_from('<I', d, dynsym[4] + 16 * sym)
                at = sh[dynsym[6]][4] + nm
                name = d[at:d.index(b'\0', at)].decode()
                if name not in imports:
                    imports.append(name)
                struct.pack_into('<I', image, off, END + 4 * imports.index(name))
                continue
            old, = struct.unpack_from('<I', image, off)
            if kind == 23:
                struct.pack_into('<I', image, off, (old + L.LOAD) & 0xFFFFFFFF)
            elif kind in (2, 21, 22):
                struct.pack_into('<I', image, off, (L.LOAD + val + (old if kind == 2 else 0)) & 0xFFFFFFFF)


class Run:
    def __init__(self, l, path, translated):
        if translated:
            image = bytearray(bytes(l.image))
        else:
            d = open(path, 'rb').read()
            image = bytearray(len(l.original))
            for p in l.loads:
                image[p[2]:p[2] + p[4]] = d[p[1]:p[1] + p[4]]
        self.imports = ['']                     # END itself: where the call under test returns
        relocate(image, path, self.imports)
        once = END + 4 * self.imports.index('pthread_once') if 'pthread_once' in self.imports else None
        uc = Uc(UC_ARCH_ARM, UC_MODE_ARM)
        uc.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_A15)
        uc.mem_map(L.LOAD, (len(image) + 0xFFFF) & ~0xFFFF)
        uc.mem_write(L.LOAD, bytes(image))
        uc.mem_map(HEAP, 0x100000)
        uc.mem_map(STACK, 0x100000)
        uc.mem_map(END, 0x10000)
        uc.mem_write(END, b'\x1e\xff\x2f\xe1' * 0x4000)          # bx lr
        if once:
            # ldr r2,[r0]; cmp r2,#0; bne 1f; mov r2,#1; str r2,[r0]; push {r4,lr}; blx r1; pop {r4,lr}; 1: mov r0,#0; bx lr
            uc.mem_write(END + 0x8000, struct.pack('<10I', 0xE5902000, 0xE3520000, 0x1A000004, 0xE3A02001, 0xE5802000, 0xE92D4010,
                                                   0xE12FFF31, 0xE8BD4010, 0xE3A00000, 0xE12FFF1E))
            uc.mem_write(once, struct.pack('<I', 0xEA000000 | ((END + 0x8000 - once - 8) >> 2 & 0xFFFFFF)))     # b
        uc.reg_write(UC_ARM_REG_C1_C0_2, 0xF00000)
        uc.reg_write(UC_ARM_REG_FPEXC, 0x40000000)
        uc.hook_add(UC_HOOK_CODE, self.hook)
        self.uc, self.translated, self.l = uc, translated, l
        self.arm = set()

    def hook(self, uc, addr, size, _):
        if END < addr < END + 0x8000 and self.imports[(addr - END) // 4] != 'pthread_once':
            name = self.imports[(addr - END) // 4]
            r0, r1, r2 = (uc.reg_read(r) for r in ARGS[:3])
            if name.startswith('__aeabi_memclr'):
                name, r2, r1 = 'memset', r1, 0
            elif name.startswith('__aeabi_memset'):
                name, r1, r2 = 'memset', r2, r1
            elif name.startswith(('__aeabi_memcpy', '__aeabi_memmove')):
                name = 'memcpy'
            if name in ('memcpy', 'memmove', '__memcpy_chk', '__memmove_chk'):
                if r2:
                    uc.mem_write(r0, bytes(uc.mem_read(r1, r2)))
            elif name in ('malloc', 'calloc', 'realloc'):
                size = r0 * r1 if name == 'calloc' else r1 if name == 'realloc' else r0
                at = self.brk
                self.brk += (size + 31) & ~15
                uc.mem_write(at, bytes(size))
                if name == 'realloc' and r0:
                    uc.mem_write(at, bytes(uc.mem_read(r0, size)))
                uc.reg_write(UC_ARM_REG_R0, at)
            elif name in ('free', 'pthread_getspecific', 'pthread_setspecific', 'pthread_key_create', 'pthread_rwlock_rdlock', 'pthread_rwlock_wrlock', 'pthread_rwlock_unlock',
                          'pthread_mutex_lock', 'pthread_mutex_unlock'):
                uc.reg_write(UC_ARM_REG_R0, 0)
            elif name in ('memset', '__memset_chk'):
                if r2:
                    uc.mem_write(r0, bytes([r1 & 255]) * r2)
            else:
                self.missing = name
                uc.emu_stop()
        elif self.translated and size == 4 and not uc.reg_read(UC_ARM_REG_CPSR) & 0x20 and addr < END:
            if bytes(uc.mem_read(addr, 4)) != b'\x04\xf0\x1f\xe5':
                self.arm.add(addr - L.LOAD)

    def call(self, v, args, heap):
        uc = self.uc
        self.missing = None
        uc.mem_write(HEAP, heap)
        uc.mem_write(STACK, b'\0' * 0x100000)
        uc.reg_write(UC_ARM_REG_CPSR, 0x10 | (v & 1) << 5)     # first: the mode has its own sp and lr
        sp = STACK + 0xF0000
        uc.mem_write(sp, b''.join(struct.pack('<I', a) for a in args[4:]) or b'\0\0\0\0')
        for r, a in zip(ARGS, list(args[:4]) + [0] * 4):
            uc.reg_write(r, a)
        saved = [UC_ARM_REG_R4 + i for i in range(8)]
        for i, r in enumerate(saved):
            uc.reg_write(r, 0x44440000 + i)
        uc.reg_write(UC_ARM_REG_SP, sp)
        uc.reg_write(UC_ARM_REG_LR, END)
        uc.ctl_flush_tb()
        uc.emu_start(L.LOAD + v, END, count=20000000)
        if self.missing:
            raise RuntimeError('imports ' + self.missing)
        if uc.reg_read(UC_ARM_REG_PC) != END:
            raise RuntimeError('did not come back, pc %x' % uc.reg_read(UC_ARM_REG_PC))
        for i, r in enumerate(saved):
            assert uc.reg_read(r) == 0x44440000 + i, 'r%d not kept' % (4 + i)
        assert uc.reg_read(UC_ARM_REG_SP) == sp, 'sp not kept'
        return uc.reg_read(UC_ARM_REG_R0), uc.reg_read(UC_ARM_REG_R1), uc.reg_read(UC_ARM_REG_R2), uc.reg_read(UC_ARM_REG_R3), bytes(uc.mem_read(HEAP, 0x20000))


def main():
    path, rounds = sys.argv[1], int(sys.argv[2]) if len(sys.argv) > 2 else 20
    a2t = L.build()
    l = L.Library(a2t, path)
    a, b = Run(l, path, False), Run(l, path, True)
    rng = random.Random(1)
    src, out, key, iv = HEAP + 0x100, HEAP + 0x8000, HEAP + 0x6000, HEAP + 0x7000
    n = lambda: rng.choice([0, 1, 15, 16, 17, 55, 64, 100, 129, 256, 1000, 4096])
    word = lambda: rng.choice([0, 1, 3, 7, 0xFFFF, 0x80000000, 0xFFFFFFFF, rng.getrandbits(32), rng.getrandbits(8)])
    nz = lambda: word() or 7
    # name -> (arguments, registers of the result)
    cases = {
        'SHA1': (lambda: [src, n(), out], 1), 'SHA224': (lambda: [src, n(), out], 1), 'SHA256': (lambda: [src, n(), out], 1),
        'SHA384': (lambda: [src, n(), out], 1), 'SHA512': (lambda: [src, n(), out], 1), 'MD5': (lambda: [src, n(), out], 1),
        'MD4': (lambda: [src, n(), out], 1),
        'CRYPTO_chacha_20': (lambda: [out, src, n(), key, iv, word()], 0),
        '__aeabi_uidiv': (lambda: [word(), nz()], 1), '__aeabi_idiv': (lambda: [word(), nz()], 1),
        '__aeabi_uidivmod': (lambda: [word(), nz()], 2), '__aeabi_idivmod': (lambda: [word(), nz()], 2),
        '__aeabi_uldivmod': (lambda: [word(), word(), nz(), rng.choice([0, 0, 5, word()])], 4),
        '__aeabi_ldivmod': (lambda: [word(), word(), nz(), rng.choice([0, 0, 5, word()])], 4),
        '__aeabi_llsr': (lambda: [word(), word(), rng.randrange(70)], 2), '__ashldi3': (lambda: [word(), word(), rng.randrange(70)], 2),
    }
    # sequences: a key made, then used
    chains = {
        'AES-CBC': [('AES_set_encrypt_key', [key, 256, out]), ('AES_cbc_encrypt', [src, out + 0x1000, 256, out, iv, 1])],
        'AES-dec': [('AES_set_decrypt_key', [key, 128, out]), ('AES_decrypt', [src, out + 0x1000, out])],
        'AES-CTR': [('AES_set_encrypt_key', [key, 128, out]), ('AES_ctr128_encrypt', [src, out + 0x1000, 200, out, iv, out + 0x800, out + 0x900])],
        'X25519': [('X25519', [out, key, iv])],
        'poly1305': [('CRYPTO_poly1305_init', [out + 0x400, key]), ('CRYPTO_poly1305_update', [out + 0x400, src, 777]),
                     ('CRYPTO_poly1305_finish', [out + 0x400, out])],
        'AES-128-GCM': None, 'AES-256-GCM': None, 'ChaCha20-Poly1305': None,
    }
    a.brk = b.brk = HEAP + 0x40000
    neon = os.environ.get('NEON') != '0'
    if neon and 'CRYPTO_is_NEON_capable' in l.symbols:
        for r in (a, b):
            last = []
            h = r.uc.hook_add(UC_HOOK_MEM_READ, lambda uc, t, at, size, value, _: last.append(at))
            r.call(l.symbols['CRYPTO_is_NEON_capable'][0], [], b'')
            r.uc.hook_del(h)
            r.uc.mem_write(last[-1], struct.pack('<I', 1))
            assert r.call(l.symbols['CRYPTO_is_NEON_capable'][0], [], b'')[0] == 1
        print('NEON said to be there')
    bad = 0
    for name in list(cases) + list(chains):
        calls = [(name, None)] if name in cases else chains[name]
        if calls is None:
            aead = {'AES-128-GCM': ('EVP_aead_aes_128_gcm', 16), 'AES-256-GCM': ('EVP_aead_aes_256_gcm', 32),
                    'ChaCha20-Poly1305': ('EVP_aead_chacha20_poly1305', 32)}[name]
            if aead[0] not in l.symbols:
                print('%-20s not in the library' % name)
                continue
            a.brk = b.brk = HEAP + 0x40000
            which = a.call(l.symbols[aead[0]][0], [], b'')[0]
            assert which == b.call(l.symbols[aead[0]][0], [], b'')[0]
            ctx = out + 0x2000
            # seal(ctx, out, out_len, max, nonce, nonce_len, in, in_len, ad, ad_len)
            calls = [('EVP_AEAD_CTX_init', [ctx, which, key, aead[1], 16, 0]),
                     ('EVP_AEAD_CTX_seal', [ctx, out, out + 0x3000, 4096, iv, 12, src, rng.choice([0, 17, 512, 1400]), src, 13])]
        if any(c[0] not in l.symbols for c in calls):
            print('%-20s not in the library' % name)
            continue
        status = 'ok'
        for _ in range(rounds):
            heap = bytearray(rng.getrandbits(8) for _ in range(0x8000)) + bytes(0x18000)
            a.brk = b.brk = HEAP + 0x40000
            for fn, fixed in calls:
                args = fixed if fixed is not None else cases[name][0]()
                nres = cases[name][1] if name in cases else 0
                try:
                    side = 'original'
                    x = a.call(l.symbols[fn][0], args, bytes(heap))
                    side = 'translated'
                    y = b.call(l.symbols[fn][0], args, bytes(heap))
                except (RuntimeError, UcError, AssertionError) as e:
                    status = 'FAILED %s %s: %s %s pc %x lr %x' % (side, fn, e, args, *(r.uc.reg_read(q) - L.LOAD for r in [a if side == 'original' else b] for q in (UC_ARM_REG_PC, UC_ARM_REG_LR)))
                    break
                if x[:nres] != y[:nres] or x[4] != y[4]:
                    status = 'DIFFERS %s %s: %s / %s' % (fn, args, x[:nres], y[:nres])
                    break
                heap = bytearray(x[4])
            if status != 'ok':
                break
        print('%-20s %s' % (name, status))
        bad += status != 'ok'
    print('ARM state outside first words:', ' '.join('%x' % v for v in sorted(b.arm)[:20]) or 'none')
    return 1 if bad or b.arm else 0


if __name__ == '__main__':
    sys.exit(main())
