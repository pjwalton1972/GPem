# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 Pete Walton
"""Runs random ARMv4T instructions on GPem and on Unicorn (QEMU) and compares every
register, the flags and memory. Needs: pip install unicorn. Usage: fuzz_unicorn.py lib [count] [seed]"""
import ctypes, random, sys, collections
from unicorn import Uc, UcError, UC_ARCH_ARM, UC_MODE_ARM, UC_PROT_ALL
from unicorn.arm_const import *

lib = ctypes.CDLL(sys.argv[1]); N = int(sys.argv[2]) if len(sys.argv) > 2 else 100000
rnd = random.Random(int(sys.argv[3]) if len(sys.argv) > 3 else 1)
lib.mem.restype = ctypes.c_void_p
SIZE = 0x10000; mem = (ctypes.c_uint8 * SIZE).from_address(lib.mem())
uc = Uc(UC_ARCH_ARM, UC_MODE_ARM); uc.ctl_set_cpu_model(UC_CPU_ARM_TI925T); uc.mem_map(0, SIZE, UC_PROT_ALL)
REGS = [UC_ARM_REG_R0 + i for i in range(13)] + [UC_ARM_REG_SP, UC_ARM_REG_LR, UC_ARM_REG_PC]
EDGE = [0, 1, 2, 31, 32, 33, 0x7FFFFFFF, 0x80000000, 0xFFFFFFFF, 0x80000001]
bits = rnd.getrandbits

def arm():
    k = rnd.randrange(9); cc = 14 if rnd.random() < .7 else rnd.randrange(14); w = cc << 28
    rn, rd, rs, rm = (rnd.randrange(15) for _ in range(4))
    if k <= 2:  # data processing
        op = rnd.randrange(16); s = 1 if 8 <= op <= 11 else bits(1)
        if 8 <= op <= 11: rd = 0
        if op in (13, 15): rn = 0
        w |= op << 21 | s << 20 | rn << 16 | rd << 12
        if k == 0: return 'dp-imm', w | 1 << 25 | bits(12)
        if k == 1: return 'dp-shift', w | bits(5) << 7 | bits(2) << 5 | rm
        return 'dp-reg', w | rs << 8 | bits(2) << 5 | 0x10 | rm
    if k == 3:
        a = bits(1); 
        if rd == rn or rm in (rd, rn): return None
        if bits(1): return 'mull', w | 1 << 23 | bits(1) << 22 | a << 21 | bits(1) << 20 | rn << 16 | rd << 12 | rs << 8 | 0x90 | rm
        return 'mul', w | a << 21 | bits(1) << 20 | rn << 16 | (rd if a else 0) << 12 | rs << 8 | 0x90 | rm
    if k == 4:
        p, wb = bits(1), bits(1)
        if (not p or wb) and rn == rd: return None
        w |= 1 << 26 | p << 24 | bits(1) << 23 | bits(1) << 22 | wb << 21 | bits(1) << 20 | rn << 16 | rd << 12
        if bits(1): return 'ldr-imm', w | bits(12)
        if (not p or wb) and rn == rm: return None
        return 'ldr-reg', w | 1 << 25 | bits(3) << 7 | bits(2) << 5 | rm
    if k == 5:
        p, l = bits(1), bits(1); wb = bits(1) if p else 0; sh = rnd.randrange(1, 4) if l else 1
        if (not p or wb) and rn in (rd, rm): return None
        return 'ldrh', w | p << 24 | bits(1) << 23 | wb << 21 | l << 20 | rn << 16 | rd << 12 | sh << 5 | 0x90 | (rm if bits(1) else 1 << 22 | bits(4) << 8 | bits(4))
    if k == 6:
        lst, l, wb = bits(15), bits(1), bits(1)
        if not lst or (wb and lst >> rn & 1): return None
        return 'ldm', w | 1 << 27 | bits(2) << 23 | wb << 21 | l << 20 | rn << 16 | lst
    if k == 7:
        if len({rn, rd, rm}) < 3: return None
        return 'swp', w | 0x01000090 | bits(1) << 22 | rn << 16 | rd << 12 | rm
    return 'branch', w | 5 << 25 | bits(1) << 24 | (bits(9) - 256 & 0xFFFFFF)

def thumb():
    op = bits(16); t = op >> 11
    if op >> 10 == 0x11:
        if op >> 8 & 3 == 3 or (op & 0x87) == 0x87 or not op & 0xC0: return None
    if t == 22 and (op & 0xF00) and (op & 0x600) != 0x400: return None
    if t == 23 and (op & 0x600) != 0x400: return None
    if t in (22, 23) and (op & 0x400) and not op & 0x1FF: return None
    if t == 23 and op & 0x100: return None   # POP {pc}: covered by the native tests
    if t in (24, 25) and (not op & 0xFF or op >> (op >> 8 & 7) & 1): return None
    if t in (26, 27) and (op >> 8 & 15) >= 14: return None
    if t >= 29: return None                  # BL halves are fused in QEMU
    return 'thumb-%02d' % t, op

bad = collections.Counter(); done = collections.Counter(); shown = ranon = 0; refused = collections.Counter()
fill = bytes(bits(8) for _ in range(SIZE)); uc.mem_write(0, fill); ctypes.memmove(mem, fill, SIZE)
while sum(done.values()) < N:
    T = rnd.random() < .4; g = thumb() if T else arm()
    if not g: continue
    name, op = g; pc = 0x1000 + bits(9) * 4
    memop = name in ('ldr-imm', 'ldr-reg', 'ldrh', 'ldm', 'swp') or (T and 9 <= op >> 11 <= 25)
    regs = [rnd.choice(EDGE) if bits(2) == 0 else bits(32) for _ in range(15)]
    if memop:
        # Aligned only: QEMU performs true unaligned accesses, ARMv4 doesn't (see run_gba_tests).
        regs = [0x4000 + bits(12) * 4 for _ in range(15)]
        if name == 'ldr-imm' and not op & 1 << 22: op &= ~3
        if name == 'ldr-reg' and not op & 1 << 22: op &= ~0xFE0 # LSL #0, still aligned
        if name == 'ldrh' and op >> 5 & 3 != 2 and op & 1 << 22: op &= ~1
    cp = bits(4) << 28 | 0xC0 | (0x20 if T else 0) | 0x1F
    code = op.to_bytes(2 if T else 4, 'little')
    uc.mem_write(pc, code); ctypes.memmove(ctypes.addressof(mem) + pc, code, len(code))
    before = bytes(mem)
    for attempt in range(2):
        if attempt: uc.mem_write(0, before); ctypes.memmove(mem, before, SIZE)
        uc.reg_write(UC_ARM_REG_CPSR, cp)
        for r, v in zip(REGS[:15], regs): uc.reg_write(r, v)
        ref = None
        try:
            uc.ctl_remove_cache(0, SIZE); uc.emu_start(pc | T, 0xFFFFFFF0, count=1)
            want = [uc.reg_read(r) for r in REGS]; wc = uc.reg_read(UC_ARM_REG_CPSR); ref = bytes(uc.mem_read(0, SIZE))
        except UcError: continue
        if want[15] >= SIZE and name != 'branch': ref = None; continue # ran on, right out of memory
        arr = (ctypes.c_uint32 * 16)(*regs, pc); c = ctypes.c_uint32(cp); lib.run_one(arr, ctypes.byref(c)); got = list(arr)
        # Unicorn occasionally ignores count=1 and runs on. Follow it: the states must meet.
        for extra in range(2000):
            if want == list(arr) and wc == c.value and ref == bytes(mem): break
            if want[15] == got[15]: extra = 2000; break
            lib.run_one(arr, ctypes.byref(c))
        else: extra = 2000
        if extra < 2000: ranon += extra > 0; break
    else:
        if ref is None: refused[name] += 1
        else:
            bad[name] += 1
            if shown < 8: shown += 1; print(f'{name} {op:08x} pc={pc:x} cpsr {cp:08x} want {wc:08x} got {c.value:08x}', [(i, hex(want[i]), hex(got[i])) for i in range(16) if want[i] != got[i]])
        uc.mem_write(0, before); ctypes.memmove(mem, before, SIZE)
        continue
    done[name] += 1
print(sum(done.values()), f'matched ({ranon} after following a run-on),', len(done), 'kinds; mismatches:', dict(bad) or 'none', '; not run by reference:', dict(refused) or 'none')
sys.exit(bool(bad))
