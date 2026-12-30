#!/usr/bin/env python3
"""Differential test of core/src/arm/mg_a2t.c, one instruction at a time (mg_a2t_one).

Each ARM instruction runs in unicorn as it is, in ARM state, and as translated, in Thumb state, from the same random
registers, flags and memory. Registers, flags, memory above sp and where it goes next must be the same.

    fuzz.py [count] [seed]          needs unicorn, capstone and a C compiler
"""
import collections, ctypes, os, random, struct, subprocess, sys, tempfile
from capstone import Cs, CS_ARCH_ARM, CS_MODE_ARM, CS_MODE_THUMB, CS_MODE_V8
from unicorn import Uc, UcError, UC_ARCH_ARM, UC_MODE_ARM, UC_HOOK_CODE
from unicorn.arm_const import *

SRC = os.path.join(os.path.dirname(os.path.abspath(__file__)), '../../../core/src/arm/mg_a2t.c')
CODE, ISLE, DATA, STACK = 0x100000, 0x180000, 0x200000, 0x300000
V, SIZE = CODE + 0x8000, 0x10000
LOAD = 0

R = [UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3, UC_ARM_REG_R4, UC_ARM_REG_R5, UC_ARM_REG_R6,
     UC_ARM_REG_R7, UC_ARM_REG_R8, UC_ARM_REG_R9, UC_ARM_REG_R10, UC_ARM_REG_R11, UC_ARM_REG_R12, UC_ARM_REG_SP,
     UC_ARM_REG_LR]
D = [UC_ARM_REG_D0 + i for i in range(32)]

FN = ctypes.CFUNCTYPE
ISLAND = FN(ctypes.c_bool, ctypes.c_void_p, ctypes.c_uint32, ctypes.c_uint32, ctypes.c_uint32, ctypes.POINTER(ctypes.c_uint32))
ABS = FN(None, ctypes.c_void_p, ctypes.c_uint32)
TP = FN(ctypes.c_uint32, ctypes.POINTER(ctypes.c_uint8), ctypes.c_int)


class A2T(ctypes.Structure):
    _fields_ = [('base', ctypes.c_void_p), ('load', ctypes.c_uint32), ('lo', ctypes.c_uint32), ('hi', ctypes.c_uint32),
                ('code', ctypes.c_void_p), ('ncode', ctypes.c_int), ('starts', ctypes.c_void_p), ('nstarts', ctypes.c_uint32),
                ('thumb', ctypes.c_void_p), ('nthumb', ctypes.c_uint32), ('arm', ctypes.c_void_p), ('narm', ctypes.c_uint32),
                ('maybe', ctypes.c_void_p), ('nmaybe', ctypes.c_uint32), ('ctx', ctypes.c_void_p), ('island', ISLAND),
                ('absolute', ABS), ('tp', TP), ('svc', ABS), ('accepted', ctypes.c_void_p), ('stats', ctypes.c_uint32 * 22), ('svc_entry', ctypes.c_uint32)]


def build():
    so = os.path.join(tempfile.mkdtemp(), 'liba2t.so')
    subprocess.check_call([os.environ.get('CC', 'gcc'), '-shared', '-fPIC', '-O1', '-o', so, SRC])
    lib = ctypes.CDLL(so)
    lib.mg_a2t_one.restype = ctypes.c_uint32
    lib.mg_a2t_one.argtypes = [ctypes.POINTER(A2T), ctypes.c_uint32, ctypes.c_uint32, ctypes.c_uint32, ctypes.c_char_p]
    return lib


def tp_code(out, reg):
    for i, b in enumerate(struct.pack('<HH', 0xF241, reg << 8 | 0x34)):   # movw reg, #0x1034
        out[i] = b
    return 4


class Machine:
    def __init__(self):
        uc = Uc(UC_ARCH_ARM, UC_MODE_ARM)
        uc.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_A15)
        uc.mem_map(CODE, SIZE)
        uc.mem_map(ISLE, 0x1000)
        uc.mem_map(DATA, SIZE)
        uc.mem_map(STACK, SIZE)
        uc.reg_write(UC_ARM_REG_C1_C0_2, 0xF00000)
        uc.reg_write(UC_ARM_REG_FPEXC, 0x40000000)
        self.uc = uc
        uc.hook_add(UC_HOOK_CODE, self._hook)

    def setup(self, s):
        uc = self.uc
        uc.reg_write(UC_ARM_REG_CPSR, 0x10 | s['flags'])
        for r, v in zip(R, s['regs']):
            uc.reg_write(r, v)
        for r, v in zip(D, s['vfp']):
            uc.reg_write(r, v)
        uc.reg_write(UC_ARM_REG_FPSCR, s['fpscr'])
        uc.mem_write(DATA, s['data'])
        uc.mem_write(STACK, s['stack'])

    def state(self):
        uc = self.uc
        cpsr = uc.reg_read(UC_ARM_REG_CPSR)
        return {'regs': [uc.reg_read(r) for r in R], 'flags': cpsr & 0xF80F0000, 'T': cpsr >> 5 & 1,
                'vfp': [uc.reg_read(r) for r in D], 'fpscr': uc.reg_read(UC_ARM_REG_FPSCR),
                'data': bytes(uc.mem_read(DATA, SIZE)), 'stack': bytes(uc.mem_read(STACK, SIZE))}

    def _hook(self, uc, addr, size, _):
        self.steps += 1
        if self.out is None and (not self.lo <= addr < self.hi or self.steps > 200):
            # the state is taken here: unicorn may run on to the end of its block after emu_stop
            self.out = self.state()
            self.out['pc'] = addr
            uc.emu_stop()

    def run(self, s, code, at, thumb):
        uc = self.uc
        self.setup(s)
        uc.mem_write(V - 0x1100, s['text'])          # the literals around v, the same for both, over what a store by pc left
        uc.mem_write(V, s['word'])
        uc.mem_write(at, code)
        uc.ctl_flush_tb()
        self.lo, self.hi = at, at + len(code)
        self.out, self.steps = None, 0
        uc.emu_start(at | thumb, 0xFFFFFFFE)
        if self.out is None or self.steps > 200:
            raise UcError(1)
        return self.out


def data_ptr(rng):
    return DATA + 0x8000 + rng.randrange(-0x400, 0x400) * 4


def random_word(rng, kinds):
    cond = 14 if rng.random() < 0.6 else rng.randrange(15)
    kind = rng.choice(kinds)
    r = lambda: rng.choice([0, 1, 2, 3, 4, 5, 6, 7, 8, 12, 13, 14, 15]) if rng.random() < 0.6 else rng.randrange(16)
    low = rng.getrandbits
    if kind == 'pushsp':
        w = 0x092D2000 | low(16) & 0x5FFF
    elif kind == 'dpimm':
        w = 0x02000000 | low(5) << 20 | r() << 16 | r() << 12 | low(12)
    elif kind == 'dpreg':
        w = low(5) << 20 | r() << 16 | r() << 12 | low(5) << 7 | low(2) << 5 | r()
        if rng.random() < 0.3:
            w &= ~0xFF0
    elif kind == 'dprsr':
        w = low(5) << 20 | r() << 16 | r() << 12 | r() << 8 | low(2) << 5 | 0x10 | r()
    elif kind == 'mul':
        w = low(4) << 20 | r() << 16 | r() << 12 | r() << 8 | 0x90 | r()
        if rng.random() < 0.3:
            w = 0x01000000 | low(2) << 21 | r() << 16 | r() << 12 | r() << 8 | 0x80 | low(2) << 5 | r()
    elif kind == 'misc':
        w = 0x01000000 | low(2) << 21 | low(1) << 20 | rng.choice([0xF, r()]) << 16 | r() << 12 | rng.choice([0xF, 0, r()]) << 8 | low(4) << 4 | r()
    elif kind == 'movw':
        w = 0x03000000 | rng.choice([0, 4]) << 20 | low(4) << 16 | r() << 12 | low(12)
    elif kind == 'ldrimm':
        off = low(12) if rng.random() < 0.3 else low(5) * 4 if rng.random() < 0.7 else low(8)
        w = 0x04000000 | low(5) << 20 | r() << 16 | r() << 12 | off
    elif kind == 'ldrreg':
        w = 0x06000000 | low(5) << 20 | r() << 16 | r() << 12 | (rng.choice([0, 2, low(5)])) << 7 | rng.choice([0, 0, low(2)]) << 5 | r()
    elif kind == 'extra':
        imm = rng.random() < 0.5
        off = low(4) * 4
        w = low(2) << 23 | low(1) << 21 | low(1) << 20 | r() << 16 | r() << 12 | 0x90 | rng.randrange(1, 4) << 5
        w |= (1 << 22 | (off >> 4) << 8 | (off & 15)) if imm else r()
    elif kind == 'ldm':
        w = 0x08000000 | low(2) << 23 | low(2) << 20 | r() << 16 | (low(16) & rng.choice([0xFFFF, 0x00FF, 0x800F, 0x40F0, 0xF]) or 1)
    elif kind == 'media':
        w = 0x06000010 | low(5) << 20 | rng.choice([15, r()]) << 16 | r() << 12 | rng.choice([15, r()]) << 8 | low(3) << 5 | r()
    elif kind == 'branch':
        w = 0x0A000000 | low(1) << 24 | (rng.randrange(-0x800, 0x800) & 0xFFFFFF)
    elif kind == 'bx':
        w = 0x012FFF00 | rng.choice([0x10, 0x30]) | r()
    elif kind == 'vfp':
        w = rng.choice([0x0C000A00, 0x0D000A00, 0x0E000A00, 0x0E000A10, 0x0C400A10]) | low(24) & 0x00FFF0FF | low(1) << 8 | (low(1) << 4 if rng.random() < .3 else 0)
    elif kind == 'neon':
        # loads and stores alone: data processing is a fixed change of the top bits, and unicorn on ARM64 hosts dies in some of it
        cond = 15
        w = 0x04000000 | low(2) << 20 | r() << 16 | low(12) << 4 | rng.choice([13, 15, r()]) | low(1) << 23
    else:
        w = low(28)
    return cond << 28 | (w & 0x0FFFFFFF)


KINDS = ['pushsp', 'dpimm', 'dpreg', 'dprsr', 'mul', 'misc', 'movw', 'ldrimm', 'ldrreg', 'extra', 'ldm', 'media', 'branch', 'bx', 'vfp', 'neon', 'any']


def dp_to_sp(w):
    return (w >> 26 & 3) == 0 and (w >> 12 & 15) == 13 and not (w & 0x0E000090) == 0x90 and not 8 <= (w >> 21 & 15) < 12


def unpredictable(w):
    """Forms the architecture leaves open, which unicorn happens to run somehow."""
    rt, rm = w >> 12 & 15, w & 15
    if (w & 0x0E400090) == 0x90 and w & 0x60 and not w >> 20 & 1 and w & 0x40:      # ldrd, strd by register
        return rm in (rt, rt + 1)
    if (w >> 16 & 15) == 13 and not w >> 23 & 1 and (w >> 25 & 7 == 3 or w & 0x0E400090 == 0x90 and w & 0x60):
        return True                                                                 # below sp, which nothing may use
    if w & 0x0FFF2000 == 0x092D2000:                                                # push with sp among them
        return False
    return False


def random_state(rng, w, data, stack):
    def value():
        k = rng.random()
        if k < 0.35:
            return data_ptr(rng)
        if k < 0.55:
            return rng.randrange(0, 40)
        if k < 0.65:
            return rng.choice([0, 1, 0x7FFFFFFF, 0x80000000, 0xFFFFFFFF, 0xFFFF, 0x8000])
        return rng.getrandbits(32)
    regs = [value() for _ in range(15)]
    regs[13] = STACK + 0x8000
    rn, rm = w >> 16 & 15, w & 15
    if (w >> 26 & 3) == 1 or (w >> 25 & 7) == 4 or (w & 0x0E000090) == 0x90 or (w >> 26 & 3) == 3 or w >> 28 == 15 or (w & 0x0F800FF0) == 0x01800F90:
        if rn < 13:
            regs[rn] = data_ptr(rng)
        if rm < 13 and rm != rn:
            regs[rm] = rng.randrange(0, 16) * 4
    if dp_to_sp(w):
        # sp set from anywhere would leave the stack: a source near it, the other small
        if rn not in (13, 15):
            regs[rn] = STACK + 0x8000 + rng.randrange(-64, 64) * 8
        if rm not in (13, 15) and rm != rn:
            regs[rm] = 0xFFFFFFF8 if (w >> 21 & 15) == 0 else rng.randrange(0, 16) * 8
    return {'regs': regs, 'flags': rng.getrandbits(5) << 27 | rng.getrandbits(4) << 16, 'vfp': [rng.getrandbits(64) for _ in range(32)],
            'fpscr': rng.getrandbits(4) << 28, 'data': data, 'stack': stack}


def differences(a, b, v, sp0, moves_sp):
    out = []
    for i, (x, y) in enumerate(zip(a['regs'], b['regs'])):
        if x != y and not (i == 14 and y == x | 1 and v <= x <= v + 16):
            # (an address of code taken into a register is made Thumb only for lr)
            if not (i == 14 and y == x | 1 and CODE <= x < CODE + SIZE):
                out.append('r%d %08x/%08x' % (i, x, y))
    if a['flags'] != b['flags']:
        out.append('flags %08x/%08x' % (a['flags'], b['flags']))
    if a['fpscr'] != b['fpscr']:
        out.append('fpscr %08x/%08x' % (a['fpscr'], b['fpscr']))
    for i, (x, y) in enumerate(zip(a['vfp'], b['vfp'])):
        if x != y:
            out.append('d%d %x/%x' % (i, x, y))
    if a['pc'] != b['pc']:
        out.append('pc %08x/%08x' % (a['pc'], b['pc']))
    if a['data'] != b['data']:
        i = next(i for i in range(SIZE) if a['data'][i] != b['data'][i])
        out.append('data+%04x %s/%s' % (i, a['data'][i:i + 4].hex(), b['data'][i:i + 4].hex()))
    # (what sp leaves below it is nobody's, but for what the instruction itself stored there)
    lo = (max if moves_sp else min)(sp0, a['regs'][13]) - STACK
    lo = max(0, min(lo, SIZE))
    if a['stack'][lo:] != b['stack'][lo:]:
        i = next(i for i in range(lo, SIZE) if a['stack'][i] != b['stack'][i])
        out.append('stack sp%+d %s/%s' % (i - (sp0 - STACK), a['stack'][i:i + 4].hex(), b['stack'][i:i + 4].hex()))
    return out


def main():
    count = int(sys.argv[1]) if len(sys.argv) > 1 else 200000
    seed = int(sys.argv[2]) if len(sys.argv) > 2 else 1
    kinds = sys.argv[3].split(',') if len(sys.argv) > 3 else KINDS
    rng = random.Random(seed)
    lib = build()
    image = ctypes.create_string_buffer(CODE + SIZE)
    absolute, tp = ABS(lambda c, a: None), TP(tp_code)
    t = A2T(base=ctypes.addressof(image), load=LOAD, lo=CODE, hi=CODE + SIZE, absolute=absolute, tp=tp, svc=absolute,
            island=ISLAND(lambda *a: False))
    md = Cs(CS_ARCH_ARM, CS_MODE_ARM | CS_MODE_V8)
    mt = Cs(CS_ARCH_ARM, CS_MODE_THUMB | CS_MODE_V8)
    m = Machine()
    data = bytes(rng.getrandbits(8) for _ in range(SIZE))
    # words of the data that point back into the data, so that loads of addresses are used too
    stack = bytes(rng.getrandbits(8) for _ in range(SIZE))
    out = ctypes.create_string_buffer(512)
    done = collections.Counter()
    refused = collections.Counter()
    fails = collections.OrderedDict()
    for _ in range(count):
        w = random_word(rng, kinds)
        ins = next(md.disasm(struct.pack('<I', w), V), None)
        if ins is None or w >> 25 == 0x79 or unpredictable(w):
            continue
        if ins.mnemonic.startswith(('svc', 'mrc', 'mcr', 'ldc', 'stc', 'cdp', 'bkpt', 'udf', 'hvc', 'smc', 'wfi', 'wfe', 'cps', 'setend', 'rfe', 'srs', 'eret')):
            continue
        s = random_state(rng, w, data, stack)
        s['text'], s['word'] = data[:0x2200], struct.pack('<I', w)
        if os.environ.get("TRACE"):
            print("%08x %s %s" % (w, ins.mnemonic, ins.op_str), file=sys.stderr, flush=True)
        try:
            a = m.run(s, struct.pack('<I', w), V, 0)
        except UcError:
            done['original faults'] += 1
            continue
        if not STACK + 0x200 <= a['regs'][13] <= STACK + SIZE - 0x200:
            done['sp leaves the stack'] += 1
            continue
        if a['pc'] & 3 or (w >> 16 & 15) == 13 and not w >> 23 & 1 and (w & 0x0E400090 == 0x00400090 and w & 0x60):
            done['not code a compiler makes'] += 1
            continue
        n = lib.mg_a2t_one(ctypes.byref(t), w, V, ISLE, out)
        if not n:
            refused[ins.mnemonic + ' ' + ins.op_str if done['refused'] < 0 else ins.mnemonic] += 1
            done['refused'] += 1
            continue
        code = out.raw[:n]
        try:
            b = m.run(s, code, ISLE, 1)
            d = differences(a, b, V, s['regs'][13], dp_to_sp(w))
        except UcError as e:
            d = ['the translation faults: %s' % e]
        done['run'] += 1
        if d:
            done['differ'] += 1
            key = ins.mnemonic
            if key not in fails:
                text = '; '.join('%s %s' % (i.mnemonic, i.op_str) for i in mt.disasm(code, ISLE))
                fails[key] = [0, '%08x  %s %s\n      -> %s\n      %s' % (w, ins.mnemonic, ins.op_str, text, ', '.join(d[:5]))]
            fails[key][0] += 1
    print(dict(done))
    print('refused:', ', '.join('%s %d' % kv for kv in refused.most_common(60)))
    print('%d mnemonics differ' % len(fails))
    for k, (n, text) in sorted(fails.items(), key=lambda kv: -kv[1][0])[:int(os.environ.get('SHOW', 40))]:
        print('%5d  %s' % (n, text))
    return 1 if fails else 0


if __name__ == '__main__':
    sys.exit(main())
